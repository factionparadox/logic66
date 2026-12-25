# What happens inside, when cybrpk builds a package. See recipes.l66 for what is around it.
#
# It is run twice. With "look" it unpacks the source, changes it as the patches say, and puts
# down what the source has to say of its libraries, so that they can be fetched. With "build"
# it goes through the steps, or works out the usual ones, and leaves nothing behind that
# leads to more than is needed.
set -eo pipefail
shopt -s nullglob
shopt -u patsub_replacement 2> /dev/null || true      # an & in what takes the place of something is only that

# ---- Everything that was asked for ----

seen=" "
with() {
    case "$seen" in *" $1 "*) return;; esac
    seen="$seen$1 "
    [ ! -d "$1/bin" ] || PATH="$PATH${PATH:+:}$1/bin"
    [ ! -d "$1/include" ] || INCLUDES="$INCLUDES${INCLUDES:+:}$1/include"
    [ ! -d "$1/lib" ] || LIBRARY_PATH="$LIBRARY_PATH${LIBRARY_PATH:+:}$1/lib"
    local d f p
    for d in lib share; do [ ! -d "$1/$d/pkgconfig" ] || PKG_CONFIG_PATH="$PKG_CONFIG_PATH${PKG_CONFIG_PATH:+:}$1/$d/pkgconfig"; done
    [ ! -d "$1/share/aclocal" ] || ACLOCAL_PATH="$ACLOCAL_PATH${ACLOCAL_PATH:+:}$1/share/aclocal"
    CMAKE_PREFIX_PATH="$CMAKE_PREFIX_PATH${CMAKE_PREFIX_PATH:+:}$1"
    # Units of nixpkgs say in these which others have to be there along with them.
    for f in "$1"/nix-support/propagated-build-inputs "$1"/nix-support/propagated-native-build-inputs; do
        if [ -e "$f" ]; then for p in $(<"$f"); do with "$p"; done; fi
    done
}
PATH= INCLUDES= LIBRARY_PATH= PKG_CONFIG_PATH= ACLOCAL_PATH= CMAKE_PREFIX_PATH=
for i in $INPUTS; do with "$i"; done
for i in $TOOLS; do [ ! -d "$i/bin" ] || PATH="$PATH${PATH:+:}$i/bin"; done
export PATH LIBRARY_PATH PKG_CONFIG_PATH ACLOCAL_PATH CMAKE_PREFIX_PATH C_INCLUDE_PATH="$INCLUDES" CPLUS_INCLUDE_PATH="$INCLUDES"
export CC="${CC:-cc}" CXX="${CXX:-c++}"
has() { type -P "$1" > /dev/null; }
needs() { has "$1" || { echo "It is built with $1, which isn't here: add $2 to 'NEEDS'"; exit 1; }; }

# ---- As nixpkgs builds it ----

# For a package made from one of nixpkgs', /build/upstream has what its recipe says, under
# the names that it has there: some steps as text, and lists of options. The words those steps
# are written with come from nixpkgs too, and these do the same as far as is needed here.

out=$OUT; dev=$OUT; bin=$OUT; lib=$OUT; man=$OUT; doc=$OUT; prefix=$OUT; src=$SOURCE_1
# For nixpkgs, one that it knows by what it holds is a folder.
case " ${TREES:-} " in *" 1 "*) src=/build/trees/1;; esac
NIX_BUILD_TOP=/build outputs=out outputBin=out outputDev=out outputLib=out pname=$NAME version=$VERSION NIX_BUILD_CORES=$CORES
export out dev bin lib man doc prefix src NIX_BUILD_TOP pname version NIX_BUILD_CORES
theirs=
# Which program a unit is there for: the one with its name, or else the only one. This is asked in the
# middle of other things, where a failure by itself would be passed over, so it ends all of it.
program_of() {
    local name=${1##*/} all
    name=${name#*-}; name=${name%%-[0-9]*}
    # Some are called something else than what they are part of.
    case "$name" in
        nodejs*) name=node;; ripgrep) name=rg;; imagemagick) name=magick;; openjdk*|zulu*) name=java;; neovim*) name=nvim;; gnugrep) name=grep;; gnused) name=sed;;
        gnutar) name=tar;; gnumake) name=make;; findutils) name=find;; diffutils) name=diff;; python3*) name=python3;; openssh) name=ssh;; p7zip) name=7z;; _7zz) name=7zz;;
    esac
    if [ -x "$1/bin/$name" ]; then echo "$1/bin/$name"; return; fi
    all=("$1"/bin/*)
    [ ${#all[@]} -eq 1 ] || { echo "Which program of $name is meant can't be told" >&2; kill $$; }
    echo "${all[0]}"
}
# Put something at the end of a list such as PATH, unless it is there already.
add_path() { local -n list=$1; case ":$list:" in *":$2:"*) ;; *) list="$list${list:+:}$2";; esac; }

# ---- Python ----

# Libraries in Python are found along PYTHONPATH, in a folder with the version's name in it. python_here is told
# which Python it is, before anything else of a recipe is read, since that can ask where the folder is.
python= sitePackages= libPrefix= python_tools=() python_needs=() pythonPath=() makeWrapperArgs=() format=
python_here() {
    local d u
    [ -n "$1" ] && [ -z "$python" ] || return 0
    python=$1; d=("$1"/lib/python3.*); [ -d "${d[0]}" ] || { echo "$1 has no Python 3 in it"; return 1; }
    libPrefix=${d[0]##*/} sitePackages=lib/${d[0]##*/}/site-packages
    for u in $seen; do [ ! -d "$u/$sitePackages" ] || add_path PYTHONPATH "$u/$sitePackages"; done
    # The same each time that it is built: no hours of the day, and no order that is left to chance.
    export PYTHONPATH DETERMINISTIC_BUILD=1 PYTHONHASHSEED=0 PYTHONNOUSERSITE=1 SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-315532800}" LANG=C.UTF-8
}
# These units, and every one that they say has to be there with them, each once.
python_closure() {
    local all=("$@") known=" " i=0 u p
    while [ $i -lt ${#all[@]} ]; do
        u=${all[i]}; i=$((i + 1))
        case "$known" in *" $u "*) continue;; esac
        known="$known$u "; echo "$u"
        if [ -f "$u/nix-support/propagated-build-inputs" ]; then for p in $(<"$u/nix-support/propagated-build-inputs"); do all+=("$p"); done; fi
    done
}
python_path() {
    local u out_is=
    while IFS= read -r u; do [ ! -d "$u/$sitePackages" ] || add_path out_is "$u/$sitePackages"; done < <(python_closure "$@")
    echo "$out_is"
}
# A Python that has some libraries, in the folder of the program that is to use it: python_with NUMBER PYTHON LIBRARY ...
# Python itself knows such a place by the file pyvenv.cfg.
python_with() {
    local at=$OUT/lib/python-with-$1 from=$2 u f; shift 2
    mkdir -p "$at/bin" "$at/$sitePackages"
    ln -s "$from/bin/python3" "$at/bin/python3"; ln -s python3 "$at/bin/python"
    printf 'home = %s/bin\ninclude-system-site-packages = false\n' "$from" > "$at/pyvenv.cfg"
    while IFS= read -r u; do [ ! -d "$u/$sitePackages" ] || echo "import site; site.addsitedir('$u/$sitePackages')"; done < <(python_closure "$@") > "$at/$sitePackages/with.pth"
    # And their own programs beside it.
    for u in "$@"; do for f in "$u"/bin/*; do [ -e "$at/bin/${f##*/}" ] || ln -s "$f" "$at/bin/"; done; done
}

# ---- The usual places ----

# In $OUT/fhs, a system as other programs expect it: what is in each unit, by links in /usr. $1 is where glibc is.
fhs_make() {
    local root=$OUT/fhs u d i
    mkdir -p "$root"/{etc,usr/{bin,sbin,lib64,lib32,libexec,share/glib-2.0/schemas}}
    # This computer's fonts go here, if it has them in the usual place.
    mkdir -p "$root/usr/share/fonts"
    # The first that has something of a name is the one that is seen.
    for u in "${fhsUnits[@]}"; do
        [ -n "$u" ] || continue
        for d in bin sbin libexec share etc include; do
            [ -d "$u/$d" ] && [ ! -h "$u/$d" ] || continue
            case $d in etc) i=$root/etc;; *) i=$root/usr/$d;; esac
            link_all "$u/$d" "$i"
        done
        for d in lib lib64; do [ ! -d "$u/$d" ] || [ -h "$u/$d" ] || link_all "$u/$d" "$root/usr/lib64"; done
    done
    for d in bin sbin lib32 lib64 libexec; do ln -s "/usr/$d" "$root/$d"; done
    ln -s /usr/lib64 "$root/lib"; ln -s /usr/lib64 "$root/usr/lib"
    ln -sf /proc/mounts "$root/etc/mtab"
    rm -f "$root/etc/ld.so.cache" "$root/etc/ld.so.conf" "$root/etc/profile"
    printf '%s\n' /lib /lib/x86_64-linux-gnu /lib64 /usr/lib /usr/lib/x86_64-linux-gnu /usr/lib64 /run/opengl-driver/lib > "$root/etc/ld.so.conf"
    for d in "$root"/usr/share/gsettings-schemas/*; do
        for i in "$d"/glib-2.0/schemas/*.xml "$d"/glib-2.0/schemas/*.gschema.override; do ln -sf "$(readlink -f "$i")" "$root/usr/share/glib-2.0/schemas/"; done
    done
    rm -f "$root/usr/share/glib-2.0/schemas/gschemas.compiled"
    ! has glib-compile-schemas || glib-compile-schemas "$root/usr/share/glib-2.0/schemas" || true
}
# fhs_start NAME BWRAP LIBC RUN PROFILE BEFORE MORE: the program that shows such a system and starts RUN in it. What of this
# computer isn't in there is seen as it is, so that files are where they were.
fhs_start() {
    local name=$1 bwrap=$2 libc=$3 u ldconfig=
    for u in $INPUTS "$libc"; do for f in "$u"/bin/ldconfig "$u"/sbin/ldconfig; do [ ! -x "$f" ] || [ -n "$ldconfig" ] || ldconfig=$f; done; done
    mkdir -p "$OUT/bin"
    # Inside: the list of where libraries are is made first, since the loader doesn't look in /usr by itself.
    {
        echo "#!$SHELL"
        [ -z "$ldconfig" ] || echo "$ldconfig -f /etc/ld.so.conf -C /etc/ld.so.cache 2> /dev/null || true"
        cat <<'IN'
[ -z "${FHS_PRELOAD:-}" ] || export LD_PRELOAD=$FHS_PRELOAD
unset FHS_PRELOAD
export LOCALE_ARCHIVE="${LOCALE_ARCHIVE:-/usr/lib/locale/locale-archive}"
export PATH="/run/wrappers/bin:/usr/bin:/usr/sbin:$PATH"
export XDG_DATA_DIRS="${XDG_DATA_DIRS:+$XDG_DATA_DIRS:}/run/opengl-driver/share:/usr/local/share:/usr/share"
export GST_PLUGIN_SYSTEM_PATH_1_0="/usr/lib/gstreamer-1.0${GST_PLUGIN_SYSTEM_PATH_1_0:+:$GST_PLUGIN_SYSTEM_PATH_1_0}"
IN
        printf '%s\nexec %s "$@"\n' "$5" "$4"
    } > "$OUT/fhs/start"
    {
        printf '#!%s\nroot=%s libc=%s leads=%s\n%s\n' "$SHELL" "$OUT/fhs" "$libc" "$(command -v readlink)" "$6"
        cat <<'START'
see=() own=' /nix /dev /proc /etc '
for i in "$root"/*; do
    n=/${i##*/}
    if [ "$n" = /etc ] || [ "$n" = /start ]; then continue
    elif [ -L "$i" ]; then see+=(--symlink "$("$leads" "$i")" "$n")
    else see+=(--ro-bind "$i" "$n"); fi
    own="$own$n "
done
for i in "$root"/etc/*; do
    n=${i##*/}
    case "$n" in fonts|ssl) continue;; esac
    if [ -L "$i" ]; then see+=(--symlink "$("$leads" "$i")" "/etc/$n"); else see+=(--ro-bind "$i" "/etc/$n"); fi
done
# Of this computer's settings, those that programs can't do without. They are the same as outside.
if [ -e /.host-etc ]; then see+=(--ro-bind /.host-etc /.host-etc); elif [ -d /etc ]; then see+=(--ro-bind /etc /.host-etc); fi
for n in static nix shells bashrc zshenv zshrc zprofile passwd group shadow hosts resolv.conf nsswitch.conf profiles login.defs localtime zoneinfo machine-id os-release pam.d fonts alsa asound.conf ssl/certs ca-certificates pki dconf egl; do
    [ -e "/etc/$n" ] && [ ! -e "$root/etc/$n" ] && [ ! -L "$root/etc/$n" ] || case "$n" in fonts|ssl/*) [ -e "/etc/$n" ];; *) false;; esac || continue
    see+=(--symlink "/.host-etc/$n" "/etc/$n")
done
for i in /*; do case "$own" in *" $i "*) ;; *) [ ! -d "$i" ] || [ "$i" = /.host-etc ] || see+=(--bind "$i" "$i");; esac; done
# Letters to write with, if this computer has them where most do.
[ ! -d /usr/share/fonts ] || see+=(--ro-bind /usr/share/fonts /usr/share/fonts)
# The way to windows of X11, and to no others that may be there.
if [ -d /tmp ]; then
    see+=(--tmpfs /tmp/.X11-unix)
    case "${DISPLAY:-}" in *:*) n=${DISPLAY#*:}; n=/tmp/.X11-unix/X${n%%.*}; see+=(--ro-bind-try "$n" "$n");; esac
fi
# The loader looks for that list in a folder of its own.
look=()
if [ -d "$libc/etc" ]; then
    look=(--tmpfs "$libc/etc" --symlink /etc/ld.so.conf "$libc/etc/ld.so.conf" --symlink /etc/ld.so.cache "$libc/etc/ld.so.cache")
    [ ! -e "$libc/etc/rpc" ] || look+=(--ro-bind "$libc/etc/rpc" "$libc/etc/rpc")
    look+=(--remount-ro "$libc/etc")
fi
[ -z "${LD_PRELOAD:-}" ] || export FHS_PRELOAD=$LD_PRELOAD; unset LD_PRELOAD
START
        printf 'exec %s/bin/bwrap --dev-bind /dev /dev --proc /proc --bind /nix /nix "${look[@]}" --tmpfs /etc "${see[@]}" %s "$root/start" "$@"\n' "$bwrap" "$7"
    } > "$OUT/bin/$name"
    chmod +x "$OUT/fhs/start" "$OUT/bin/$name"
}
# appimage_open FILE TO: what is in one of those. The last part of the file is a whole folder, after the program that
# would show it. There are two sorts, and the file says which it is.
appimage_open() {
    local sort at
    sort=$(LC_ALL=C od -An -tx1 -j8 -N3 "$1" | tr -d ' \n')
    case "$sort" in
        414901) needs bsdtar LIBARCHIVE; mkdir -p "$2"; bsdtar -x -C "$2" -f "$1";;
        414902)
            needs unsquashfs SQUASHFS_TOOLS
            # Where the program ends is where its table of parts does.
            # at_is FILE PLACE SIZE: a number in it, of so many bytes, the smallest first.
            at_is() { local n=0 b by=1; for b in $(LC_ALL=C od -An -tu1 -j"$2" -N"$3" "$1"); do n=$((n + b * by)); by=$((by * 256)); done; echo $n; }
            at=$(($(at_is "$1" 40 8) + $(at_is "$1" 58 2) * $(at_is "$1" 60 2)))
            [ ! -d "$2" ] || rmdir "$2"
            unsquashfs -q -no-progress -no-xattrs -d "$2" -o "$at" "$1"
            chmod -R go-w,u+w "$2";;
        *) echo "${1##*/} isn't an AppImage"; return 1;;
    esac
}

# ---- Java ----

# Before Maven fetches: it doesn't go by what others do for a network that is reached through another computer, or for
# certificates of its own, so it is told here.
maven_network() {
    local at i n=0
    MAVEN_EXTRA_ARGS=-B
    at=${https_proxy:-${HTTPS_PROXY:-${http_proxy:-${HTTP_PROXY:-}}}}
    if [ -n "$at" ]; then
        at=${at#*://}; at=${at%%/*}; at=${at##*@}
        printf '<settings><proxies><proxy><id>s</id><active>true</active><protocol>https</protocol><host>%s</host><port>%s</port></proxy><proxy><id>p</id><active>true</active><protocol>http</protocol><host>%s</host><port>%s</port></proxy></proxies></settings>\n' \
            "${at%:*}" "${at##*:}" "${at%:*}" "${at##*:}" > /build/tmp/settings.xml
        MAVEN_EXTRA_ARGS="$MAVEN_EXTRA_ARGS -s=/build/tmp/settings.xml"
    fi
    # Java has certificates in it already. Only this computer's own, if it has been given any, have to be added.
    [ -s /build/certificates ] || return 0
    mkdir -p /build/tmp/certificates
    while IFS= read -r i; do case "$i" in *BEGIN\ CERT*) n=$((n + 1));; esac; [ $n -eq 0 ] || echo "$i" >> "/build/tmp/certificates/$n"; done < /build/certificates
    for i in /build/tmp/certificates/*; do "$JAVA_HOME/bin/keytool" -importcert -noprompt -alias "${i##*/}" -file "$i" -keystore /build/tmp/trusted -storepass changeit > /dev/null 2>&1 || true; done
    MAVEN_EXTRA_ARGS="$MAVEN_EXTRA_ARGS -Djavax.net.ssl.trustStore=/build/tmp/trusted -Djavax.net.ssl.trustStorePassword=changeit"
}

# ---- .NET ----

# nixpkgs' steps for it, in the same words where that matters to what comes of them.

# What goes before every one: which .NET. Several are put together, with the first to run them.
dotnet_here() {
    export DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1 DOTNET_NOLOGO=1 DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_SKIP_WORKLOAD_INTEGRITY_CHECK=1 DOTNET_GENERATE_ASPNET_CERTIFICATE=false
    export MSBUILDALWAYSOVERWRITEREADONLYFILES=1 MSBUILDTERMINALLOGGER=false MSBUILDDISABLENODEREUSE=1 DOTNET_CLI_USE_MSBUILD_SERVER=false
    dotnetRuntime=${dotnet_runtime[0]:-}
    [ ${#dotnet_runtime[@]} -lt 2 ] || { dotnetRuntime=$OUT/lib/dotnet-together; }
    if [ ${#dotnet_sdk[@]} -gt 1 ]; then dotnet_together /build/dotnet "${dotnet_sdk[@]}"; export PATH=/build/dotnet/bin:$PATH DOTNET_ROOT=/build/dotnet/share/dotnet
    else export PATH=$dotnet_sdk/bin:$PATH DOTNET_ROOT=$dotnet_sdk/share/dotnet; fi
    export LD_LIBRARY_PATH=$dotnet_icu/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
}
# In $1, everything of the others: folders of versions beside each other, and links to each.
dotnet_together() {
    local to=$1/share/dotnet from d f n; shift
    mkdir -p "$to" "$to/../../bin"
    cp -L "$1/share/dotnet/dotnet" "$to/dotnet"; ln -s ../share/dotnet/dotnet "$to/../../bin/dotnet"
    for from; do
        for d in "$from"/share/dotnet/{host,metadata,packs,sdk,sdk-manifests,shared,templates}/*; do
            n=${d#"$from/share/dotnet/"}
            case "$n" in
                host/*|packs/*|shared/*) mkdir -p "$to/$n"; for f in "$d"/*; do [ -e "$to/$n/${f##*/}" ] || ln -s "$f" "$to/$n/"; done;;
                *) mkdir -p "$to/${n%/*}"; [ -e "$to/$n" ] || ln -s "$d" "$to/$n";;
            esac
        done
    done
}
# Its libraries. Each is a zip: whole in one folder, for dotnet to see what there is, and unpacked in another, which it looks
# in first. Programs among them are told where they are now, as they came ready made.
nuget_lay() {
    local name version sum at f loader= paths= i wants=()
    export NUGET_PACKAGES=/build/tmp/nuget/packages/ NUGET_FALLBACK_PACKAGES=/build/tmp/nuget/fallback/
    nugetSource=/build/tmp/nuget/source
    mkdir -p "$NUGET_PACKAGES" "$NUGET_FALLBACK_PACKAGES" "$nugetSource"
    loader=$(patchelf --print-interpreter "$(readlink -f "$SHELL")")
    for i in $INPUTS; do
        for f in libstdc++.so.6 libz.so libcurl.so libicuuc.so libunwind.so libuuid.so libssl.so liblttng-ust.so; do [ ! -e "$i/lib/$f" ] || { case ":$paths:" in *":$i/lib:"*) ;; *) paths=$paths${paths:+:}$i/lib;; esac; case $f in libz.so|libicuuc.so|libssl.so) wants+=(--add-needed "$f");; esac; [ $f != libicuuc.so ] || wants+=(--add-needed libicui18n.so); }; done
    done
    while read -r name version sum; do
        at=$NUGET_FALLBACK_PACKAGES$name/$version; mkdir -p "$at"
        cp /build/nuget/"$sum" "$nugetSource/$name.$version.nupkg"
        unzip -nqd "$at" "/build/nuget/$sum" || [ $? -eq 1 ]
        chmod -R u+rwX "$at"
        f=("$at"/*.nuspec); [ "${f[0]##*/}" = "$(tr A-Z a-z <<< "${f[0]##*/}")" ] || { mv "${f[0]}" "$at/.x"; mv "$at/.x" "$at/$(tr A-Z a-z <<< "${f[0]##*/}")"; }
        rm -f "$at/.signature.p7s"
        for f in "$at"/tools "$at"/runtimes/*/native; do [ ! -d "$f" ] || chmod -R +x "$f"; done
        # Three that nixpkgs changes: one asks the network for things, and one leaves something out of a finished program.
        case "$name $version" in
            avalonia.buildservices\ *) find "$at" -mindepth 1 -maxdepth 1 ! -name '*.nuspec' -exec rm -r {} +;;
            "avalonia "11.1.0*|"avalonia "11.1.[123]|"avalonia 11.1.2-rc1"|"avalonia 11.2.0-beta1")
                sed -i 's/BeforeTargets="CopyFilesToOutputDirectory;BuiltProjectOutputGroup"/BeforeTargets="CopyFilesToOutputDirectory;BuiltProjectOutputGroup;ComputeResolvedFilesToPublishList"/' "$at"/{build,buildTransitive}/AvaloniaBuildTasks.targets;;
        esac
        echo '{ "contentHash": "" }' > "$at/.nupkg.metadata"
        while IFS= read -r -d '' f; do
            LC_ALL=C IFS= read -r -N 4 i < "$f" 2> /dev/null || true
            [ "$i" = $'\177ELF' ] && i=$(patchelf --print-interpreter "$f" 2> /dev/null) && [ -n "$i" ] || continue
            patchelf --set-interpreter "$loader" "$f"
            patchelf "${wants[@]}" "$f"
            patchelf --add-rpath "$paths" "$f"
        done < <(find "$at" -type f -print0)
    done < /build/nuget/list
}
# And it is told to look there and nowhere else, whatever the project says.
nuget_config() {
    local f s parts='config bindingRedirects packageRestore solution auditSources apikeys disabledPackageSources activePackageSource fallbackPackageFolders packageSourceMapping packageManagement'
    runHook preConfigureNuGet
    [ ! -f .config/dotnet-tools.json ] && [ ! -f dotnet-tools.json ] || linkNugetPackages=1
    if [ -f paket.dependencies ]; then
        sed -i "s:source .*:source $nugetSource:" paket.dependencies; sed -i "s:remote\:.*:remote\: $nugetSource:" paket.lock
        linkNuGetPackagesAndSources=1
    fi
    if [ -n "${linkNuGetPackagesAndSources:-}" ]; then link_all "$NUGET_FALLBACK_PACKAGES" "$NUGET_PACKAGES"; for f in "$nugetSource"/*; do ln -s "$f" "$NUGET_PACKAGES"; done
    elif [ -n "${linkNugetPackages:-}" ]; then for f in "$NUGET_FALLBACK_PACKAGES"*/*; do s=${f%/*}; mkdir -p "$NUGET_PACKAGES${s##*/}"; ln -s "$f" "$NUGET_PACKAGES${s##*/}/"; done; fi
    while IFS= read -r -d '' f; do printf '<?xml version="1.0" encoding="utf-8"?>\n<configuration />\n' > "$f"; done < <(find . -iname nuget.config -type f -print0)
    f=$(find . -maxdepth 1 -iname nuget.config -print -quit)
    { printf '<?xml version="1.0" encoding="utf-8"?>\n<configuration>\n  <packageSources><clear /><add key="here" value="%s" /></packageSources>\n' "$nugetSource"
      for s in $parts; do printf '  <%s><clear /></%s>\n' "$s" "$s"; done
      echo '</configuration>'; } > "${f:-nuget.config}"
    runHook postConfigureNuGet
}
# dotnet_each WHAT ...: that, for each project that is named, or for whatever is here.
dotnet_each() {
    local how=$1 p; shift
    if [ ${#dotnetProjectFiles[@]} -eq 0 ]; then "$how" "" "$@"; else for p in "${dotnetProjectFiles[@]}"; do "$how" "$p" "$@"; done; fi
}
# A whole solution can't be asked for one sort of machine.
dotnet_rid() { dotnet sln ${1:+"$1"} list > /dev/null 2>&1 || echo "--runtime linux-x64"; }
dotnet_restore_one() {
    dotnet restore ${1:+"$1"} -p:ContinuousIntegrationBuild=true -p:Deterministic=true -p:NuGetAudit=false --runtime linux-x64 ${dotnet_alone:+--disable-parallel} "-p:SelfContained=$self" "${dotnetFlags[@]}" "${dotnetRestoreFlags[@]}"
}
dotnet_configure() {
    dotnetProjectFiles=("${projectFile[@]}"); self=false; [ -z "${selfContainedBuild:-}" ] || self=true
    [ ! -f .config/dotnet-tools.json ] && [ ! -f dotnet-tools.json ] || dotnet tool restore
    dotnet_each dotnet_restore_one
}
dotnet_build_one() {
    dotnet build ${1:+"$1"} -maxcpucount:"$cpus" -p:BuildInParallel="$together" -p:ContinuousIntegrationBuild=true -p:Deterministic=true -p:OverwriteReadOnlyFiles=true --configuration "$dotnetBuildType" --no-restore \
        $(dotnet_rid "$1") "${dotnetFlags[@]}" "${dotnetBuildFlags[@]}" "-p:SelfContained=$self" ${dotnet_no_host:-"-p:UseAppHost=true"} "-p:InformationalVersion=$version" ${versionForDotnet:+"-p:Version=$versionForDotnet"}
}
dotnet_publish_one() {
    dotnet publish ${1:+"$1"} -maxcpucount:"$cpus" -p:ContinuousIntegrationBuild=true -p:Deterministic=true -p:OverwriteReadOnlyFiles=true --output "$dotnetInstallPath" --configuration "$dotnetBuildType" --no-restore --no-build \
        $(dotnet_rid "$1") "${dotnetFlags[@]}" "${dotnetInstallFlags[@]}" $([ $self = true ] && echo --self-contained || echo "--no-self-contained -p:PublishTrimmed=false") ${dotnet_no_host:-"-p:UseAppHost=true"}
}
# What its recipe can have said of it, by the names that nixpkgs' steps have.
dotnet_names() {
    local n numbers=()
    version=${version:-$VERSION} dotnetBuildType=${buildType:-Release} dotnetInstallPath=${installPath:-$OUT/lib/$pname} cpus=$CORES together=true
    [ -z "${dotnet_alone:-}" ] || cpus=1 together=false
    [ -z "${dotnet_no_host:-}" ] || dotnet_no_host=-p:Unused=1
    # What is asked of dotnet is words with spaces between them, however it was said, unless its recipe keeps them apart.
    if [ -z "${__structuredAttrs:-}" ]; then
        for n in projectFile executables dotnetFlags dotnetRestoreFlags dotnetBuildFlags dotnetInstallFlags; do
            if declare -p "$n" > /dev/null 2>&1; then local -n said_is=$n; read -r -d '' -a said_is <<< "${said_is[*]}" || true; unset -n said_is; fi
        done
    fi
    # A version there is four numbers and nothing else, none of them larger than 16 bits.
    for n in $(sed -E 's/[.-]/ /g; s/([0-9])([^0-9 ])/\1 \2/g; s/([^0-9 ])([0-9])/\1 \2/g' <<< "$version"); do [[ ! "$n" =~ ^[0-9]+$ ]] || [ ${#n} -gt 5 ] || [ $((10#$n)) -ge 65535 ] || numbers+=("$((10#$n))"); done
    versionForDotnet=
    if [ ${#numbers[@]} -gt 0 ]; then numbers+=(0 0 0); versionForDotnet=$(IFS=.; echo "${numbers[*]:0:4}"); fi
}
# wrapDotnetProgram PROGRAM TO: started by a script that says where .NET is.
wrapDotnetProgram() {
    local flags=() f libs=
    for f in "${runtimeDeps[@]}" "${dotnet_more[@]}"; do libs=$libs${libs:+:}$f/lib; done
    [ -z "$libs" ] || flags+=(--suffix LD_LIBRARY_PATH : "$libs")
    if [ -z "${selfContainedBuild:-}" ] && [ -n "$dotnetRuntime" ]; then
        if [ -n "${useDotnetFromEnv:-}" ]; then flags+=(--run 'if command -v dotnet > /dev/null 2>&1; then DOTNET_ROOT=$(command -v dotnet); while [ -h "$DOTNET_ROOT" ]; do DOTNET_ROOT=$(readlink -f "$DOTNET_ROOT"); done; export DOTNET_ROOT=${DOTNET_ROOT%/*}; fi' --set-default DOTNET_ROOT "$dotnetRuntime/share/dotnet" --suffix PATH : "$dotnetRuntime/bin")
        else flags+=(--set DOTNET_ROOT "$dotnetRuntime/share/dotnet" --prefix PATH : "$dotnetRuntime/bin"); fi
    fi
    makeWrapper "$1" "$2" "${flags[@]}" "${gappsWrapperArgs[@]}" "${makeWrapperArgs[@]}" --prefix LD_LIBRARY_PATH : "$dotnet_icu/lib"
}
dotnet_put() {
    local f
    [ ${#dotnet_runtime[@]} -lt 2 ] || dotnet_together "$dotnetRuntime" "${dotnet_runtime[@]}"
    if declare -p executables > /dev/null 2>&1; then
        for f in "${executables[@]}"; do
            [ -x "$dotnetInstallPath/$f" ] || { echo "Its program $f isn't in $dotnetInstallPath"; exit 1; }
            wrapDotnetProgram "$dotnetInstallPath/$f" "$OUT/bin/${f##*/}"
        done
    elif [ -d "$dotnetInstallPath" ]; then while IFS= read -r -d '' f; do wrapDotnetProgram "$f" "$OUT/bin/${f##*/}"; done < <(find "$dotnetInstallPath" ! -name '*.dll' -executable -type f -print0); fi
}

# The name of a file in the store without the letters before it, for steps that ask for that.
stripHash() { local n=${1%/}; n=${n##*/}; [[ ! "$n" =~ ^[a-z0-9]{32}- ]] || n=${n:33}; printf '%s\n' "$n"; }
[ ! -f /build/upstream ] || { theirs=1; mkdir -p /build/hook/nix-support; : > /build/hook/nix-support/setup-hook; . /build/upstream; [ -z "${src_part:-}" ] || src=$src/$src_part; [ -z "${src_made:-}" ] || { src=$src_made; [ -d "$src" ] || SOURCE_1=$src; }; }
# Steps read several sources as one line of words, so that is what they are given.
all_srcs=("${srcs[@]}")
[ ${#all_srcs[@]} -eq 0 ] || [ -n "${__structuredAttrs:-}" ] || { unset srcs; srcs="${all_srcs[*]}"; }

# A file of nixpkgs in which each @name@ is filled in: where it goes, the file, and then names and
# what takes their places.
fill_in() {
    local to=$1; shift
    mkdir -p "${to%/*}"; cat "$1" > "$to"; shift
    while [ $# -gt 0 ]; do substituteInPlace "$to" --replace-fail "@$1@" "$2"; shift 2; done
}

# Some of nixpkgs' tools do their part before or after a step, whoever wrote that.
runHook() {
    hooked "$@"
    case "$1" in
        postBuild) relax_python;;
        preInstall) [ -z "${installFonts:-}" ] || [ -n "${dontInstallFonts:-}" ] || install_fonts;;
        postInstall) [ -z "${copyDesktopItems:-}" ] || [ -n "${dontCopyDesktopItems:-}" ] || copy_entries;;
    esac
}
# Every font in the source, each sort in its folder. Those that are only for pages on the web are left.
installFont() { find . -iname "*.$1" -exec install -m644 -D -t "$2" {} +; }
install_fonts() {
    local k
    for k in ttf ttc; do installFont $k "$OUT/share/fonts/truetype"; done
    for k in otf otc; do installFont $k "$OUT/share/fonts/opentype"; done
    for k in pfa pfb pfm afm; do installFont $k "$OUT/share/fonts/type1"; done
    for k in bdf pcf otb pcf.gz; do installFont $k "$OUT/share/fonts/misc"; done
    for k in psf psfu; do installFont $k "$OUT/share/consolefonts"; done
}
# What the program is called in a list of programs, and how it is started: write_entry NUMBER FILE TEXT
write_entry() { mkdir -p "/build/desktop/$1/share/applications"; printf '%s' "$3" > "/build/desktop/$1/share/applications/$2"; }
copy_entries() {
    local d f
    for d in "${desktopItems[@]}"; do
        if [ -f "$d" ]; then install -D -m 444 -t "$OUT/share/applications" "$d"; continue; fi
        for f in "$d"/share/applications/*.desktop; do install -D -m 444 -t "$OUT/share/applications" "$f"; done
    done
}
# In nixpkgs, a file that a recipe has beside it is in the store, and a program can go on using it from there. Here
# those are gone once it is built, so whatever still leads to one takes that along.
keep_lent() {
    local again=1 f p to was lent='/build/(sources|trees|filled|desktop)/[0-9]+'
    while [ -n "$again" ]; do
        again=
        # grep ends with 1 when there are none, which is well. With anything else, nothing was looked at.
        grep -rIohE "$lent" "$OUT" > /build/lent || [ $? = 1 ]
        find "$OUT" -type l -exec readlink {} \; > /build/links
        grep -oE "^$lent" /build/links >> /build/lent || [ $? = 1 ]
        while IFS= read -r p; do
            to=$OUT/share/lent/${p#/build/}; to=${to%/*}-${to##*/}
            [ -e "$to" ] || { mkdir -p "$OUT/share/lent"; cp -r "$p" "$to"; chmod -R u+w "$to"; again=1; }
        done < /build/lent
    done
    [ -d "$OUT/share/lent" ] || return 0
    grep -rIlE "$lent" "$OUT" > /build/lent || [ $? = 1 ]
    while IFS= read -r f; do
        was=$(stat -c %a "$f"); chmod u+w "$f"
        sed -i -E "s^/build/(sources|trees|filled|desktop)/([0-9]+)^$OUT/share/lent/\\1-\\2^g" "$f"; chmod "$was" "$f"
    done < /build/lent
    find "$OUT" -type l > /build/links
    while IFS= read -r f; do
        p=$(readlink "$f")
        case "$p" in /build/sources/*|/build/trees/*|/build/filled/*|/build/desktop/*)
            ln -sfn "$(sed -E "s^/build/([a-z]+)/([0-9]+)^$OUT/share/lent/\\1-\\2^" <<< "$p")" "$f";;
        esac
    done < /build/links
}
hooked() { local step=$1; if declare -F "$step" > /dev/null; then "$step"; elif [ -n "${!step:-}" ]; then echo "+ $step"; eval "${!step}"; fi; }
nixLog() { :; }; nixInfoLog() { :; }; nixWarnLog() { :; }; nixErrorLog() { echo "$*" >&2; }
echoCmd() { :; }; stripDebugFlags=; moveToOutput() { :; }; addToSearchPath() { :; }; concatTo() { :; }
# ---- Programs with windows ----

# A program made with GTK or Qt looks for much of itself while it runs: its settings, its
# pictures, and parts that others made. On most systems all that is in one place. In
# nixpkgs it isn't, so such a program is started by a script that says where each is. What units have to say of
# that is asked of every one that this is built with.
after_install=() before_fixup=() fixup=() gappsWrapperArgs=() has_glib=
look_in_units() {
    local u d n
    for u in $seen; do
        case "$u" in */*-glib-[0-9]*) has_glib=1;; esac
        for d in "$u"/share/gsettings-schemas/*; do [ ! -d "$d/glib-2.0/schemas" ] || add_path GSETTINGS_SCHEMAS_PATH "$d"; done
        [ ! -d "$u/lib/girepository-1.0" ] || add_path GI_TYPELIB_PATH "$u/lib/girepository-1.0"
        [ ! -d "$u/lib/gstreamer-1.0" ] || add_path GST_PLUGIN_SYSTEM_PATH_1_0 "$u/lib/gstreamer-1.0"
        [ ! -d "$u/lib/grilo-0.3" ] || add_path GRL_PLUGIN_PATH "$u/lib/grilo-0.3"
        # What other languages are told of a library, and words in forms that gettext knows.
        for d in gir-1.0 vala; do [ ! -d "$u/share/$d" ] || add_path XDG_DATA_DIRS "$u/share"; done
        [ ! -d "$u/share/gettext" ] || add_path GETTEXTDATADIRS "$u/share"
        for d in "$u/xml" "$u/share/xml"; do [ ! -d "$d" ] || while IFS= read -r n; do XML_CATALOG_FILES="${XML_CATALOG_FILES:-}${XML_CATALOG_FILES:+ }$n"; done < <(find "$d/" -name catalog.xml); done
        [ ! -d "$u/lib/perl5/site_perl" ] || add_path PERL5LIB "$u/lib/perl5/site_perl"
        # Pictures that it can read: of several lists, the longest.
        d=$u/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache
        if [ -f "$d" ] && { [ -z "${GDK_PIXBUF_MODULE_FILE:-}" ] || [ "$(wc -l < "$d")" -gt "$(wc -l < "$GDK_PIXBUF_MODULE_FILE")" ]; }; then export GDK_PIXBUF_MODULE_FILE=$d; fi
        d=("$u"/lib/gio/modules/*); [ ${#d[@]} -eq 0 ] || gappsWrapperArgs+=(--prefix GIO_EXTRA_MODULES : "$u/lib/gio/modules")
        for d in "$u"/lib/qt-*; do
            [ ! -d "$d/plugins" ] || qtWrapperArgs+=(--prefix QT_PLUGIN_PATH : "$d/plugins")
            [ ! -d "$d/qml" ] || qtWrapperArgs+=(--prefix "$(qml_name "$d")" : "$d/qml")
        done
        case "$u" in */*-qtbase-[0-9]*) for d in "$u"/lib/qt-*; do qt_prefix=lib/${d##*/}; done; [ ! -x "$u/bin/qmake" ] || export QMAKE="$u/bin/qmake"; add_path QT_ADDITIONAL_PACKAGES_PREFIX_PATH "$u";; */*-qt[a-z0-9]*) add_path QT_ADDITIONAL_PACKAGES_PREFIX_PATH "$u";; esac
        # Its own ways to build, for qmake.
        [ ! -d "$u/mkspecs" ] || { add_path QMAKEPATH "$u"; QMAKEMODULES="${QMAKEMODULES:-}${QMAKEMODULES:+:}/mkspecs"; }
        # And for Rust, clang.
        if [ -n "${bindgen:-}" ]; then
            [ ! -e "$u/lib/libclang.so" ] || export LIBCLANG_PATH="$u/lib"
            case "$u" in */*-clang-wrapper-*) BINDGEN_EXTRA_CLANG_ARGS=$(cat "$u"/nix-support/cc-cflags "$u"/nix-support/libc-cflags "$u"/nix-support/libcxx-cxxflags 2> /dev/null | tr '\n' ' '); export BINDGEN_EXTRA_CLANG_ARGS;; esac
        fi
    done
    for d in GSETTINGS_SCHEMAS_PATH GI_TYPELIB_PATH GST_PLUGIN_SYSTEM_PATH_1_0 GRL_PLUGIN_PATH XDG_DATA_DIRS GETTEXTDATADIRS PERL5LIB XML_CATALOG_FILES QT_ADDITIONAL_PACKAGES_PREFIX_PATH QMAKEPATH QMAKEMODULES; do [ -z "${!d:-}" ] || export "${d?}"; done
    [ -z "$has_glib${gapps:-}" ] || after_install+=(keep_schemas)
    case "${made_by:-}" in
        buildPython*) [ -n "${dontWrapPythonPrograms:-}" ] || wrap_python=1; after_install+=(note_python);;
    esac
    [ -z "${gapps:-}" ] || { before_fixup+=(gappsWrapperArgsHook); [ -n "${dontWrapGApps:-}" ] || fixup+=(wrap_gapps); }
    [ -z "${qt:-}" ] || { before_fixup+=(qt_own_paths); [ -n "${dontWrapQtApps:-}" ] || fixup+=(wrap_qt); }
}
qml_name() { case "${1##*/}" in qt-5*) echo NIXPKGS_QT5_QML_IMPORT_PATH;; *) echo NIXPKGS_QT6_QML_IMPORT_PATH;; esac; }
# The settings that a program has are described in a folder with its own name, so that two of them
# can be in one system.
keep_schemas() {
    local to=$OUT/share/gsettings-schemas/$NAME-$VERSION
    if [ -d "$OUT/share/glib-2.0/schemas" ]; then mkdir -p "$to/glib-2.0"; mv "$OUT/share/glib-2.0/schemas" "$to/glib-2.0/"; fi
    [ ! -d "$to" ] || add_path GSETTINGS_SCHEMAS_PATH "$to"
    [ ! -d "$OUT/lib/girepository-1.0" ] || add_path GI_TYPELIB_PATH "$OUT/lib/girepository-1.0"
    rm -f "$OUT"/share/icons/*/icon-theme.cache
}
gappsWrapperArgsHook() {
    local v d
    [ -z "${GDK_PIXBUF_MODULE_FILE:-}" ] || gappsWrapperArgs+=(--set GDK_PIXBUF_MODULE_FILE "$GDK_PIXBUF_MODULE_FILE")
    if [ -n "${GSETTINGS_SCHEMAS_PATH:-}" ] || [ -d "$OUT/share" ]; then gappsWrapperArgs+=(--set-default XDG_DATA_DIRS /usr/local/share/:/usr/share/); fi
    [ -z "${GSETTINGS_SCHEMAS_PATH:-}" ] || gappsWrapperArgs+=(--prefix XDG_DATA_DIRS : "$GSETTINGS_SCHEMAS_PATH")
    [ ! -d "$OUT/share" ] || gappsWrapperArgs+=(--prefix XDG_DATA_DIRS : "$OUT/share")
    d=("$OUT"/lib/gio/modules/*); [ ${#d[@]} -eq 0 ] || gappsWrapperArgs+=(--prefix GIO_EXTRA_MODULES : "$OUT/lib/gio/modules")
    for v in ${wrapPrefixVariables:-} GST_PLUGIN_SYSTEM_PATH_1_0 GI_TYPELIB_PATH GRL_PLUGIN_PATH; do [ -z "${!v:-}" ] || gappsWrapperArgs+=(--prefix "$v" : "${!v}"); done
}
wrapGApp() { local p=$1; shift; wrapProgram "$p" "${gappsWrapperArgs[@]}" "$@"; }
wrap_gapps() {
    local d f to
    for d in "$OUT/bin" "$OUT/libexec"; do
        [ -d "$d" ] || continue
        while IFS= read -r -d '' f; do [ ! -x "$f" ] || { echo "Wrapping $f"; wrapGApp "$f"; }; done < <(find "$d" -type f -print0)
        # A link to one of those leads to its script already.
        while IFS= read -r -d '' f; do [ -f "$f" ] && [ -x "$f" ] || continue; to=$(realpath "$f"); case "$to" in "$OUT/bin/"*|"$OUT/libexec/"*) ;; *) wrapGApp "$f";; esac; done < <(find "$d" -type l -print0)
    done
}
qt_own_paths() {
    local d
    [ ! -d "$OUT/share" ] || qtWrapperArgs+=(--prefix XDG_DATA_DIRS : "$OUT/share")
    [ ! -d "$OUT/etc/xdg" ] || qtWrapperArgs+=(--prefix XDG_CONFIG_DIRS : "$OUT/etc/xdg")
    for d in "$OUT"/lib/qt-*; do
        [ ! -d "$d/plugins" ] || qtWrapperArgs+=(--prefix QT_PLUGIN_PATH : "$d/plugins")
        [ ! -d "$d/qml" ] || qtWrapperArgs+=(--prefix "$(qml_name "$d")" : "$d/qml")
    done
}
makeQtWrapper() { local from=$1 to=$2; shift 2; makeWrapper "$from" "$to" "${qtWrapperArgs[@]}" "$@"; }
wrapQtApp() { local p=$1; shift; wrapProgram "$p" "${qtWrapperArgs[@]}" "$@"; }
is_program() { [ "$(head -c 4 "$1" | tr -d '\0')" = $'\177ELF' ]; }; isELF() { is_program "$1"; }
wrap_qt() {
    local d f to
    for d in "$OUT/bin" "$OUT/libexec"; do
        [ -d "$d" ] || continue
        while IFS= read -r -d '' f; do
            [ -f "$f" ] && [ -x "$f" ] && is_program "$f" || continue
            echo "Wrapping $f"
            if [ -h "$f" ]; then to=$(readlink -e "$f"); rm "$f"; makeQtWrapper "$to" "$f"; else wrapQtApp "$f"; fi
        done < <(find "$d" ! -type d -print0)
    done
}
[ -z "$theirs" ] || look_in_units

# ---- Programs in Python ----

# What the program goes on needing: what its recipe says so of, and whatever else it is built with that is
# neither a tool nor said. The last comes from nixpkgs' finished unit, for a recipe that can't be read to the end.
python_run() {
    local u t own
    for u in "${python_needs[@]}" "${pythonPath[@]}"; do [ -z "$u" ] || echo "$u"; done
    for u in $INPUTS; do
        [ -d "$u/$sitePackages" ] && [ "$u" != "$python" ] || continue
        own=1; for t in "${python_tools[@]}"; do [ "$t" != "$u" ] || own=; done
        [ -z "$own" ] || echo "$u"
    done
}
# Where the libraries and programs of these are, in program_PYTHONPATH and program_PATH.
buildPythonPath() {
    local u
    program_PYTHONPATH= program_PATH=$python/bin
    while IFS= read -r u; do
        [ "$u" != "$python" ] || continue
        [ ! -d "$u/$sitePackages" ] || add_path program_PYTHONPATH "$u/$sitePackages"
        [ ! -d "$u/bin" ] || add_path program_PATH "$u/bin"
    done < <(python_closure $1)
}
# Have a script look in those places first. That is written before its first line that does
# anything, but after what has to be at the top of a file.
patchPythonScript() {
    PYTHONPATH= "$python/bin/python3" - "$1" "$(readlink -f "$1")" "$program_PYTHONPATH" <<'PY'
import ast, sys
name, called, places = sys.argv[1:]
with open(name, encoding="utf-8") as f: words = f.read()
line = len(words.splitlines()) + 1
for i, thing in enumerate(ast.parse(words).body):
    if i == 0 and isinstance(thing, ast.Expr) and isinstance(thing.value, ast.Constant) and isinstance(thing.value.value, str): continue
    if isinstance(thing, ast.ImportFrom) and thing.module == "__future__": continue
    line = min([thing.lineno] + [d.lineno for d in getattr(thing, "decorator_list", [])])
    break
lines = words.splitlines(keepends=True)
lines.insert(line - 1, "import sys;import site;import functools;sys.argv[0] = %r;functools.reduce(lambda k, p: site.addsitedir(p, k), %r, site._init_pathinfo());\n"
             % (called, [p for p in places.split(":") if p]))
with open(name, "w", encoding="utf-8") as f: f.write("".join(lines))
PY
}
wrapPythonProgramsIn() {
    local f first
    buildPythonPath "$2"
    [ -d "$1" ] || return 0
    while IFS= read -r -d '' f; do
        [ -x "$f" ] && [ "$(head -c 2 "$f" | tr -d '\0')" = "#!" ] || continue
        IFS= read -r first < "$f" || true
        [[ "$first" =~ ^'#!'.*/env\ +(-S\ +)?python ]] && { sed -i "1 s^.*^#!$python/bin/python3^" "$f"; first="#!$python/bin/python3"; }
        [[ "$first" == */python* || "$first" == */.python* ]] || continue
        echo "Wrapping $f"
        patchPythonScript "$f"
        if [ -n "${permitUserSite:-}" ]; then wrapProgram "$f" --prefix PATH : "$program_PATH" "${makeWrapperArgs[@]}"
        else wrapProgram "$f" --prefix PATH : "$program_PATH" --set PYTHONNOUSERSITE true "${makeWrapperArgs[@]}"
        fi
    done < <(find "$1" -type f -print0)
}
wrapPythonPrograms() { wrapPythonProgramsIn "$OUT/bin" "$OUT $(python_run | tr '\n' ' ')"; }
# A program says which versions of each library it can do with. nixpkgs has one of each, and a recipe can say that it
# does with that. This is done to the finished archive, as nixpkgs does it.
relax_python() {
    local w dep m
    [ -d dist ] || return 0
    [ ${#pythonRelaxDeps[@]} -gt 0 ] || [ ${#pythonRemoveDeps[@]} -gt 0 ] || return 0
    ( cd dist || exit 1
      for w in *.whl; do
        python3 -m wheel unpack --dest /build/tmp/wheel "$w"; mv "$w" /build/tmp/
        for m in /build/tmp/wheel/*/*.dist-info/METADATA; do
            if [ "${pythonRelaxDeps[*]}" = 1 ]; then sed -i -E 's/(Requires-Dist: [a-zA-Z0-9_.-]+\s*(\[[^]]+\])?)[^;]*(;.*)?/\1\3/' "$m"
            else for dep in ${pythonRelaxDeps[*]}; do sed -i -E "s/(Requires-Dist: $dep\s*(\[[^]]+\])?)[^;]*(;.*)?/\1\3/i" "$m"; done
            fi
            if [ "${pythonRemoveDeps[*]}" = 1 ]; then sed -i '/Requires-Dist:.*/d' "$m"
            else for dep in ${pythonRemoveDeps[*]}; do sed -i "/Requires-Dist: $dep/d" "$m"; done
            fi
        done
        python3 -m wheel pack /build/tmp/wheel/*
        mv /build/tmp/wheel "/build/tmp/wheel-of-${w%.whl}"
      done )
}
# Some look for their version in what git knows, and there is no git here: tell each kind of those what it is.
tell_python() {
    local w
    export SETUPTOOLS_SCM_PRETEND_VERSION="${SETUPTOOLS_SCM_PRETEND_VERSION:-$version}" PDM_BUILD_SCM_VERSION="${PDM_BUILD_SCM_VERSION:-$version}" \
        POETRY_DYNAMIC_VERSIONING_BYPASS="${POETRY_DYNAMIC_VERSIONING_BYPASS:-$version}" UV_DYNAMIC_VERSIONING_BYPASS="${UV_DYNAMIC_VERSIONING_BYPASS:-$version}" CYTHON_FORCE_REGEN=1
    # And git would say which files belong to it as well: here that is all of them.
    for w in "${python_tools[@]}"; do case "$w" in */*-setuptools-scm-[0-9]*)
        { echo 'global-include **'; [ ! -f MANIFEST.in ] || cat MANIFEST.in; } > /build/tmp/manifest; cat /build/tmp/manifest > MANIFEST.in;;
    esac; done
}
build_python() {
    tell_python
    case "$format" in
        pyproject) [ -n "${dontUsePypaBuild:-}" ] || python3 -m build --no-isolation --outdir dist/ --wheel "${pypaBuildFlags[@]}";;
        setuptools)
            [ -z "${dontUseSetuptoolsBuild:-}" ] || return 0
            printf 'import setuptools, tokenize\n__file__ = "setup.py"\nexec(compile(getattr(tokenize, "open", open)(__file__).read().replace("\\r\\n", "\\n"), __file__, "exec"))\n' > nix_run_setup
            python3 nix_run_setup "${setupPyGlobalFlags[@]}" ${setupPyBuildFlags[@]:+build_ext "${setupPyBuildFlags[@]}"} bdist_wheel;;
        wheel) mkdir -p dist; cp "$SOURCE_1" dist/;;
    esac
}
install_python() {
    local w
    [ -z "${dontUsePypaInstall:-}" ] || return 0
    for w in dist/*.whl; do "$python/bin/python3" -m installer --prefix "$OUT" "$w"; done
    [ -d "$OUT/$sitePackages" ] || { echo "Nothing went in $sitePackages"; return 1; }
    export PYTHONPATH="$OUT/$sitePackages:$PYTHONPATH"
}
# What it says that it needs has to be there, in a version that will do. This looks at
# what the program itself will find, and not at what it was built with.
check_python() {
    local at w d
    # Its own tests would be in the way of everybody else's.
    mkdir -p /build/tmp/tests
    for d in tests test; do [ ! -d "$OUT/$sitePackages/$d" ] || mv "$OUT/$sitePackages/$d" /build/tmp/tests/; done
    buildPythonPath "$OUT $(python_run | tr '\n' ' ')"; at=$program_PYTHONPATH
    if [ -z "${dontCheckRuntimeDeps:-}" ] && [ "$format" != other ] && [ "$format" != setuptools ]; then
        for w in "${python_tools[@]}"; do case "$w" in */*-packaging-[0-9]*) break;; esac; done
        PYTHONPATH=$at "$python/bin/python3" - "$OUT/$sitePackages" "$w/$sitePackages" <<'PY'
import sys
from importlib import metadata
sys.path.append(sys.argv[2])
from packaging.requirements import Requirement
wrong = []
for it in metadata.distributions(path=[sys.argv[1]]):
    for said in it.requires or []:
        need = Requirement(said)
        if need.marker and not need.marker.evaluate({"extra": ""}): continue
        try: has = metadata.version(need.name)
        except metadata.PackageNotFoundError: wrong.append("%s isn't there" % need.name); continue
        if not need.specifier.contains(has, prereleases=True): wrong.append("%s is %s, and it wants %s" % (need.name, has, need.specifier))
for w in wrong: print("Its libraries: " + w)
sys.exit(bool(wrong))
PY
    fi
    [ -n "${dontUsePythonImportsCheck:-}" ] || for w in ${pythonImportsCheck[*]}; do
        echo "+ import $w"; ( cd "$OUT" && PYTHONPATH=$at PYTHONDONTWRITEBYTECODE=1 "$python/bin/python3" -c "import $w" )
    done
}
# Others that are built with it have to know what goes along with it.
note_python() { local all; all=$(python_run | tr '\n' ' '); mkdir -p "$OUT/nix-support"; echo "$all$python" > "$OUT/nix-support/propagated-build-inputs"; }

. /build/words.sh
substitute() { local from=$1 to=$2; shift 2; [ "$from" = "$to" ] || cp --no-preserve=mode "$from" "$to"; substituteInPlace "$to" "$@"; }
substituteAll() {
    local v words=()
    for v in $(compgen -v | grep -E '^[a-z]'); do words+=(--subst-var "$v"); done
    substitute "$1" "$2" "${words[@]}"
}
substituteAllInPlace() { substituteAll "$1" "$1"; }
installBin() { install -Dm755 -t "$OUT/bin" "$@"; }
installManPage() {
    local name= f n
    while [ $# -gt 0 ]; do
        case "$1" in --name) name=$2; shift 2; continue;; --) shift; continue;; esac
        f=$1 n=${name:-${1##*/}} name=
        case "${n%.gz}" in *.[0-9]*) ;; *) echo "installManPage: $n doesn't say which section"; return 1;; esac
        local section=${n%.gz}; section=${section##*.}
        mkdir -p "$OUT/share/man/man${section:0:1}"; cat "$f" > "$OUT/share/man/man${section:0:1}/$n"
        shift
    done
}
installShellCompletion() {
    local shell= name= cmd= n
    while [ $# -gt 0 ]; do
        case "$1" in
            --cmd) cmd=$2; shift 2; continue;; --name) name=$2; shift 2; continue;;
            --bash|--zsh|--fish|--nushell) shell=${1#--}; shift; continue;; --) shift; continue;;
        esac
        local kind=$shell
        if [ -z "$kind" ]; then case "$1" in *.bash) kind=bash;; *.fish) kind=fish;; *.zsh|*/_*|_*) kind=zsh;; *) echo "installShellCompletion: $1 is for no known shell"; return 1;; esac; fi
        n=$name
        if [ -z "$n" ] && [ -n "$cmd" ]; then case $kind in zsh) n=_$cmd;; fish) n=$cmd.fish;; nushell) n=$cmd.nu;; *) n=$cmd.bash;; esac; fi
        n=${n:-${1##*/}} name=
        case $kind in
            bash) n=$OUT/share/bash-completion/completions/$n;; fish) n=$OUT/share/fish/vendor_completions.d/$n;; nushell) n=$OUT/share/nushell/vendor/autoload/$n;;
            zsh) case "$n" in _*) ;; *) n=_${n%.zsh};; esac; n=$OUT/share/zsh/site-functions/$n;;
        esac
        mkdir -p "${n%/*}"; cat "$1" > "$n"
        shift
    done
}
# A script that starts a program with something around it.
makeWrapper() {
    local program=$1 to=$2 words= after= name='"$0"' v; shift 2
    [ -x "$program" ] || { echo "makeWrapper: $program isn't there to run"; return 1; }
    mkdir -p "${to%/*}"
    {
        echo "#!$SHELL"
        while [ $# -gt 0 ]; do
            case "$1" in
                --set) printf 'export %s=%q\n' "$2" "$3"; shift 3;;
                --set-default) printf 'export %s="${%s-%s}"\n' "$2" "$2" "$(printf %s "$3" | sed 's/[\\"$`]/\\&/g')"; shift 3;;
                --unset) echo "unset $2"; shift 2;;
                --prefix) printf 'export %s=%q"${%s:+%q$%s}"\n' "$2" "$4" "$2" "$3" "$2"; shift 4;;
                --suffix) printf 'export %s="${%s:+$%s%s}"%q\n' "$2" "$2" "$2" "$3" "$4"; shift 4;;
                --prefix-each|--suffix-each) echo "makeWrapper: $1 isn't known" >&2; return 1;;
                --run) echo "$2"; shift 2;;
                --chdir) printf 'cd %q\n' "$2"; shift 2;;
                --add-flags) words="$words $2"; shift 2;;
                --append-flags) after="$after $2"; shift 2;;
                --add-flag) words="$words $(printf %q "$2")"; shift 2;;
                --append-flag) after="$after $(printf %q "$2")"; shift 2;;
                --argv0) name=$(printf %q "$2"); shift 2;;
                --inherit-argv0|--resolve-argv0) shift;;
                *) echo "makeWrapper: $1 isn't known" >&2; return 1;;
            esac
        done
        echo "exec -a $name $program$words \"\$@\"$after"
    } > "$to.new" && mv "$to.new" "$to" && chmod +x "$to"
}
makeBinaryWrapper() { makeWrapper "$@"; }; makeShellWrapper() { makeWrapper "$@"; }
wrapProgram() { local p=$1 hidden=${1%/*}/.${1##*/}-wrapped; shift; while [ -e "$hidden" ]; do hidden=${hidden}_; done; mv "$p" "$hidden"; makeWrapper "$hidden" "$p" "$@"; }
wrapProgramShell() { wrapProgram "$@"; }; wrapProgramBinary() { wrapProgram "$@"; }
patchShebangs() {
    local f
    while [ $# -gt 0 ]; do case "$1" in --*) shift;; *) while IFS= read -r -d '' f; do [ ! -x "$f" ] || fix_script "$f"; done < <(find "$1" -type f -print0); shift;; esac; done
}
# A script goes by where a program is on most systems. Say where it is in this one.
fix_script() {
    local line program first rest name more place
    LC_ALL=C IFS= read -r -N 2 line < "$1" 2> /dev/null || true
    [ "$line" = "#!" ] || return 0
    IFS= read -r line < "$1" || true
    read -r program first rest <<< "${line#\#!}"
    if [ "${program##*/}" = env ] && [ -n "$first" ]; then name=$first; more=$rest; else name=${program##*/}; more="$first${rest:+ $rest}"; fi
    case "$program" in /nix/store/*) return 0;; esac
    if place=$(type -P "$name"); then
        place=$(readlink -f "$(dirname "$place")")/$name
        { printf '#!%s\n' "$place${more:+ $more}"; tail -n +2 "$1"; } > /build/tmp/script
        cat /build/tmp/script > "$1"
    fi
}

# Everything in a folder of one unit, as links in a folder of this one. What is there already stays.
link_all() {
    local d f to new
    if [ ! -d "$1" ]; then mkdir -p "${2%/*}"; ln -s "$1" "$2"; return; fi
    while IFS= read -r -d '' d; do
        to=$2/${d#"$1"}; new=()
        mkdir -p "$to"
        for f in "$d"/* "$d"/.[!.]*; do
            [ -d "$f" ] && [ ! -h "$f" ] || [ -e "$to/${f##*/}" ] || [ -h "$to/${f##*/}" ] || new+=("$f")
        done
        [ ${#new[@]} -eq 0 ] || ln -s "${new[@]}" "$to/"
    done < <(find -H "$1" -type d -print0)
}

# ---- Programs that come ready made ----

# What is to be told where its loader and its libraries are, and what else there is to say about that. cybrpk
# reads it from these files: see finished.l66.
finish_places=()
autoPatchelf() {
    local flat= i; while [ $# -gt 0 ]; do case "$1" in --) shift; break;; --no-recurse) flat=1; shift;; *) break;; esac; done
    # One of these was once a yes for all of them.
    [ "${autoPatchelfIgnoreMissingDeps[*]}" != 1 ] || autoPatchelfIgnoreMissingDeps=("*")
    mkdir -p /build/finish
    printf '%s\n' "$SHELL" > /build/finish/shell
    printf '%s\n' "$@" > /build/finish/paths
    printf '%s\n' "$flat" > /build/finish/flat
    { for i in $INPUTS; do printf '%s\n' "$i/lib"; done; printf '%s\n' "${finish_places[@]}"; } > /build/finish/libs
    for i in ${runtimeDependencies[@]}; do printf '%s\n' "$i/lib"; done > /build/finish/runtime
    printf '%s\n' ${appendRunpaths[@]} > /build/finish/append
    printf '%s\n' "${autoPatchelfIgnoreMissingDeps[@]}" > /build/finish/ignore
    printf '%s\n' ${patchelfFlags[@]} > /build/finish/flags
    /cybrpk finish
}
addAutoPatchelfSearchPath() {
    local flat=() d; while [ $# -gt 0 ]; do case "$1" in --) shift; break;; --no-recurse) flat=(-maxdepth 1); shift;; *) break;; esac; done
    while IFS= read -r d; do finish_places+=("$d"); done < <(find "$@" "${flat[@]}" ! -type d \( -name '*.so' -o -name '*.so.*' \) | sed 's,/[^/]*$,,' | sort -u)
}

# ---- Programs in JavaScript ----

# nixpkgs has a step of its own for each part of this, and these do as those do. All the libraries are in
# /build/npm or /build/yarn by the time that they are asked for: see javascript.l66.
offlineCache=/build/yarn yarnOfflineCache=/build/yarn npmDeps=/build/npm
npm_lock() { local d=${npmRoot:-.}; if [ -f "$d/npm-shrinkwrap.json" ]; then echo "$d/npm-shrinkwrap.json"; else echo "$d/package-lock.json"; fi; }
# Something out of the package.json here, that an expression gives of it, called p. One line for each.
node_says() { node -e 'const p = JSON.parse(require("fs").readFileSync(process.argv[1], "utf8")); for (const l of [].concat(eval(process.argv[2]) ?? [])) console.log(l)' "$2" "$1"; }

npm_libraries() {
    [ ! -f /build/package-lock.fitted ] || cp /build/package-lock.fitted "$(npm_lock)"
    [ -z "${npmRoot:-}" ] || pushd "$npmRoot" > /dev/null
    local node; node=$(readlink -f "$(type -P node)"); node=${node%/bin/*}
    export NIX_NODEJS_BUILDNPMPACKAGE=1 npm_config_nodedir=$node npm_config_arch=x64 npm_config_platform=linux
    # The folder with what is needed to make libraries from C can be a unit of its own.
    local i; for i in $INPUTS; do [ ! -f "$i/include/node/node.h" ] || npm_config_nodedir=$i; done
    export npm_config_cache=/build/npm npm_config_offline=true npm_config_progress=false npm_config_update_notifier=false
    # One from git that has to be built itself is built by npm, which nixpkgs has changed to ask for these two.
    mkdir -p /build/stdenv; printf '#!%s\n' "$SHELL" > /build/stdenv/fitted; chmod +x /build/stdenv/fitted
    { declare -f patchShebangs; declare -f fix_script; } > /build/stdenv/setup
    export prefetchNpmDeps=/build/stdenv/fitted stdenv=/build/stdenv
    echo "+ npm ci"
    npm ci --ignore-scripts "${npmInstallFlags[@]}" "${npmFlags[@]}"
    [ ! -d node_modules ] || patchShebangs node_modules
    npm rebuild "${npmRebuildFlags[@]}" "${npmFlags[@]}"
    [ ! -d node_modules ] || patchShebangs node_modules
    [ -z "${npmRoot:-}" ] || popd > /dev/null
}
npm_run() {
    echo "+ npm run ${npmBuildScript:-build}"
    npm run ${npmWorkspace:+"--workspace=$npmWorkspace"} "${npmBuildScript:-build}" "${npmBuildFlags[@]}" "${npmFlags[@]}"
}
# The files that it would give out as a package, and the libraries that it needs to run.
npm_put() {
    local put f here=${npmWorkspace:-.}
    put=$OUT/lib/node_modules/$(node_says p.name package.json)
    npm_config_cache=$HOME/.npm npm pack --json --dry-run --loglevel=warn --no-foreground-scripts ${npmWorkspace:+"--workspace=$npmWorkspace"} "${npmPackFlags[@]}" "${npmFlags[@]}" > /build/tmp/pack
    while IFS= read -r f; do
        mkdir -p "$put/$(dirname "$f")"
        cp "$here/$f" "$put/$(dirname "$f")"
    done < <(node_says 'Object.values(p)[0].files.map(f => f.path).filter(f => !f.startsWith("node_modules/"))' /build/tmp/pack)
    node_things "$here/package.json"
    if [ ! -d "$put/node_modules" ]; then
        [ -n "${dontNpmPrune:-}" ] || npm prune --omit=dev --no-save ${npmWorkspace:+"--workspace=$npmWorkspace"} "${npmPruneFlags[@]:-${npmInstallFlags[@]}}" "${npmFlags[@]}"
        rmdir node_modules/* node_modules/.[!.]* 2> /dev/null || true      # only those with nothing in them
        mkdir -p "$put"; cp -r node_modules "$put/node_modules"
    fi
}
# What a package.json says can be run, and its pages of the manual.
node_things() {
    local file=${1:-./package.json} put name at
    put=$OUT/lib/node_modules/$(node_says p.name package.json)
    while read -r name at; do
        mkdir -p "$OUT/bin"
        makeWrapper "$(type -P node)" "$OUT/bin/$name" --add-flags "$put/$at" "${makeWrapperArgs[@]}"
    done < <(node_says 'typeof p.bin === "string" ? p.name + " " + p.bin : Object.entries(p.bin ?? {}).map(([k, v]) => k + " " + v)' "$file")
    while IFS= read -r at; do installManPage "$put/$at"; done < <(node_says p.man "$file")
}
nodejsInstallExecutables() { node_things "$@"; }
nodejsInstallManuals() { :; }

yarn_flags=(--ignore-engines --ignore-platform --ignore-scripts --no-progress --non-interactive --offline)
# In a yarn.lock, where a library is becomes what its file is called, since that is all yarn looks at here.
fixup-yarn-lock() { cp /build/yarn.fitted "${@: -1}"; }
yarn_libraries() {
    yarn config --offline set yarn-offline-mirror /build/yarn
    fixup-yarn-lock yarn.lock
    echo "+ yarn install"
    yarn install --frozen-lockfile --force --production=false "${yarn_flags[@]}"
    [ ! -d node_modules ] || patchShebangs node_modules
}
yarn_put() {
    local put
    put=$OUT/lib/node_modules/$(node_says p.name package.json)
    mkdir -p "$put"
    # It can't press one that has libraries inside it, and those come after this anyway.
    cp package.json /build/tmp/package.json
    node -e 'const fs = require("fs"), p = JSON.parse(fs.readFileSync("package.json", "utf8")); delete p.bundleDependencies; delete p.bundledDependencies; fs.writeFileSync("package.json", JSON.stringify(p, null, 2))'
    yarn pack --filename /build/tmp/pack.tgz "${yarn_flags[@]}"
    tar -xzf /build/tmp/pack.tgz -C "$put" --strip-components 1 package/
    cp /build/tmp/package.json package.json
    node_things ./package.json
    if [ ! -d "$put/node_modules" ]; then
        [ -n "${yarnKeepDevDeps:-}" ] || yarn install --frozen-lockfile --force --production=true "${yarn_flags[@]}"
        rmdir node_modules/* node_modules/.[!.]* 2> /dev/null || true      # only those with nothing in them
        cp -r node_modules "$put/node_modules"
    fi
}

# pnpm keeps every file of every library once, by its checksum. nixpkgs presses all of that into one file, and has a
# checksum of that. So it takes the same pnpm, and the same order and times, to come to the same.
pnpm_version() { ( cd "$HOME" && pnpm --version ); }
# Whether its first number is at least this.
pnpm_from() { local v; v=$(pnpm_version); [ "${v%%.*}" -ge "$1" ]; }
pnpm_fetch() {
    local store virtual f flags=()
    export SSL_CERT_FILE
    if pnpm_from 11; then
        export pnpm_config_pm_on_fail=ignore pnpm_config_side_effects_cache=false pnpm_config_update_notifier=false pnpm_config_force_ignores_platform=true
    else ( cd "$HOME"; pnpm config set manage-package-manager-versions false; pnpm config set side-effects-cache false; pnpm config set update-notifier false )
    fi
    store=/build/tmp/pnpm-store; mkdir -p "$store" "$OUT"
    pnpm config set reporter append-only
    pnpm config set store-dir "$store"
    hooked prePnpmInstall
    if [ "$pnpm_making" -ge 5 ]; then
        virtual=/build/tmp/pnpm-virtual; mkdir -p "$virtual"
        if pnpm_from 11; then export pnpm_config_virtual_store_dir=$virtual pnpm_config_global_virtual_store_dir=$virtual
        else export npm_config_virtual_store_dir=$virtual npm_config_global_virtual_store_dir=$virtual
        fi
    fi
    for f in "${pnpmWorkspaces[@]}"; do flags+=("--filter=$f"); done
    # With --force it takes those that are for other computers too.
    pnpm install "${flags[@]}" "${pnpmInstallFlags[@]}" --force --ignore-scripts --frozen-lockfile
    echo "$pnpm_making" > "$OUT/.fetcher-version"

    # When something was looked at last is different each time, and so is where it was used.
    for f in v3 v10 v11; do
        [ ! -d "$store/$f/tmp" ] || mv "$store/$f/tmp" "/build/tmp/left-$f-tmp"
        [ ! -d "$store/$f/projects" ] || mv "$store/$f/projects" "/build/tmp/left-$f-projects"
    done
    while IFS= read -r -d '' f; do
        jq --sort-keys 'del(.. | .checkedAt?)' "$f" > /build/tmp/json; cat /build/tmp/json > "$f"
    done < <(find "$store" -name '*.json' -print0)
    if [ -f "$store/v11/index.db" ]; then
        pnpm-fixup-state-db "$store/v11" > /dev/null
        if [ "$pnpm_making" -ge 4 ]; then
            sqlite3 "$store/v11/index.db" .dump > "$store/v11/index.db.sql"
            mv "$store/v11/index.db" /build/tmp/index.db
            # A newer one writes this with a small letter.
            sed -i "s/,x'/,X'/g" "$store/v11/index.db.sql"
        fi
    fi
    find "$store" -type f -name '*-exec' -exec chmod 555 {} +
    find "$store" -type f -not -name '*-exec' -exec chmod 444 {} +
    find "$store" -type d -exec chmod 555 {} +
    ( cd "$store" && tar --sort=name --mtime="@$SOURCE_DATE_EPOCH" --owner=0 --group=0 --numeric-owner --pax-option=exthdr.name=%d/PaxHeaders/%f,delete=atime,delete=ctime --zstd -cf "$OUT/pnpm-store.tar.zst" . )
    find "$store" -type d -exec chmod 755 {} +
}
pnpm_libraries() {
    local f store=/build/pnpm
    [ -z "${pnpmRoot:-}" ] || pushd "$pnpmRoot" > /dev/null
    if pnpm_from 11; then export pnpm_config_pm_on_fail=ignore pnpm_config_trust_lockfile=true
    else ( cd "$HOME"; pnpm config set manage-package-manager-versions false )
    fi
    export STORE_PATH=$store npm_config_arch=x64 pnpm_config_arch=x64 npm_config_platform=linux pnpm_config_platform=linux
    mkdir -p "$store"; tar --zstd -xf "$pnpmDeps/pnpm-store.tar.zst" -C "$store"; chmod -R +w "$store"
    if [ -f "$store/v11/index.db.sql" ]; then sqlite3 "$store/v11/index.db" < "$store/v11/index.db.sql"; mv "$store/v11/index.db.sql" /build/tmp/; fi
    pnpm config set reporter append-only
    pnpm config set store-dir "$store"
    pnpm config set package-import-method clone-or-copy
    for f in "${pnpmWorkspaces[@]}"; do pnpmInstallFlags+=("--filter=$f"); done
    hooked prePnpmInstall
    echo "+ pnpm install"
    pnpm install --offline --ignore-scripts "${pnpmInstallFlags[@]}" --frozen-lockfile
    for f in node_modules/* node_modules/.[!.]*; do patchShebangs "$f"; done
    [ -z "${pnpmRoot:-}" ] || popd > /dev/null
}
pnpm_run() {
    local f flags=()
    [ -z "${pnpmRoot:-}" ] || pushd "$pnpmRoot" > /dev/null
    for f in "${pnpmWorkspaces[@]}"; do flags+=("--filter=$f"); done
    echo "+ pnpm run ${pnpmBuildScript:-build}"
    pnpm "${pnpmFlags[@]}" run "${flags[@]}" "${pnpmBuildScript:-build}" "${pnpmBuildFlags[@]}"
    [ -z "${pnpmRoot:-}" ] || popd > /dev/null
}
# What pnpm notes of when and where it did something, which would be different each time.
pnpm_forget() { [ -n "${dontPnpmStripInstallState:-}" ] || find "$OUT" \( -name .modules.yaml -o -name .pnpm-workspace-state-v1.json \) -delete; }
pnpmBuildHook() { pnpm_run; }
pnpmConfigHook() { pnpm_libraries; }

# ---- The source ----

# The first is what is built. It may be a folder, an archive, or a single file.
if [ "$1" = look ]; then
# What else has to be there unpacked, without the one folder that most archives hold.
for i in $TREES; do
    mkdir -p "/build/trees/.$i"
    ( cd "/build/trees/.$i"
      f=(/build/sources/"$i"/*); case "${f[0]}" in *.zip) needs unzip UNZIP; unzip -q "${f[0]}";; *) tar -xf "${f[0]}" --no-same-owner;; esac
      all=(*)
      if [ ${#all[@]} -eq 1 ] && [ -d "${all[0]}" ]; then mv "${all[0]}" "/build/trees/$i"; else mv "/build/trees/.$i" "/build/trees/$i"; fi )
done
! declare -F fill_all > /dev/null || fill_all
! declare -F write_entries > /dev/null || write_entries
mkdir -p /build/source
cd /build/source
if [ -n "${buildCommand:-}" ]; then dontUnpack=1 dontPatch=1; fi    # that is all there is to it
before=
[ -z "$theirs" ] || [ -n "${dontUnpack:-}" ] || { runHook preUnpack; before=$(echo */); }
if [ -n "${dontUnpack:-}" ]; then :
elif [ -n "${unpackPhase:-}" ]; then echo "+ unpackPhase"; eval "$unpackPhase"
elif [ ${#all_srcs[@]} -gt 1 ]; then
    # Several, each beside the others: which one is built is said by sourceRoot.
    for i in "${!all_srcs[@]}"; do
        f=${all_srcs[i]}
        if [ -d "$f" ]; then mkdir -p "${srcs_names[i]}"; cp -r "$f/." "${srcs_names[i]}"
        elif [ -n "${unpackCmd:-}" ]; then curSrc=$f; eval "$unpackCmd"
        else case "$f" in *.zip) needs unzip UNZIP; unzip -q "$f";; *.tar|*.tar.*|*.tgz|*.tbz2|*.txz|*.tzst) tar -xf "$f" --no-same-owner;; *) cp "$f" .;; esac
        fi
    done
elif [ -n "${src_made:-}" ] && [ -d "$src_made" ]; then
    # What another program of the same recipe came to. nixpkgs has it as a folder by that one's name.
    mkdir source; cp -r "$src_made/." source; chmod -R u+w source; cd source
elif [ -d "$SOURCE_1" ]; then
    cp -r "$SOURCE_1/." .
else
    if [ -n "${unpackCmd:-}" ]; then curSrc=$SOURCE_1; eval "$unpackCmd"
    else case "$SOURCE_1" in
        *.zip) needs unzip UNZIP; unzip -q "$SOURCE_1";;
        *.tar|*.tar.*|*.tgz|*.tbz2|*.txz|*.tzst|*.crate) tar -xf "$SOURCE_1" --no-same-owner;;
        *) cp "$SOURCE_1" .;;
    esac; fi
    # Most archives hold one folder with everything in it. nixpkgs looks for that among whatever else there is, unless
    # it knows the source by what it holds.
    all=(*)
    if [ -n "$theirs" ] && [ -z "${src_name:-}" ] && [ ${#all[@]} -gt 1 ]; then
        flags=()
        for p in */; do case " $before " in *" $p "*) ;; *) [ ! -d "$p" ] || flags+=("${p%/}");; esac; done
        [ ${#flags[@]} -ne 1 ] || all=("${flags[@]}")
    fi
    if [ ${#all[@]} -eq 1 ] && [ -d "${all[0]}" ]; then
        # nixpkgs has a name of its own for that, if it knows the source by what it holds.
        if [ -n "${src_name:-}" ] && [ "$src_name" != "${all[0]}" ]; then mv "${all[0]}" "$src_name"; cd "$src_name"; else cd "${all[0]}"; fi
    fi
fi
chmod -R u+w .
# Of some, only a folder in it is the source, and nothing around that is there.
if [ -n "${src_part:-}" ]; then
    mkdir /build/part
    cp -r "$src_part" /build/part/
    cd "/build/part/${src_part##*/}"
fi
# The time that things are said to have been made at: that of the newest file in the source, unless nixpkgs knows it
# by what it holds, which says nothing of times.
if [ -n "$theirs" ]; then
    export SOURCE_DATE_EPOCH=315532800
    if [ -z "${src_name:-}" ] && [ -z "${dontUnpack:-}" ]; then
        f=$(find . -type f -not -newer /build/build.sh -exec stat -c %Y {} + | sort -n | tail -n 1)
        [ "${f:-0}" -le "$SOURCE_DATE_EPOCH" ] || SOURCE_DATE_EPOCH=$f
    fi
fi
# Its first folder is the source itself, by whatever name.
if [ -n "${unpackPhase:-}" ] || [ ${#all_srcs[@]} -gt 1 ]; then runHook setSourceRoot; runHook postUnpack; cd "${sourceRoot:-.}"
elif [ -n "${setSourceRoot:-}" ]; then cd /build/source; runHook setSourceRoot; runHook postUnpack; cd "$sourceRoot"
elif [ -n "${postUnpack:-}" ]; then
    # That is run beside the source, by its name.
    top=$PWD; [ "$top" != /build/source ] || { mkdir -p /build/unpacked; ln -s /build/source /build/unpacked/source; top=/build/unpacked/source; }
    sourceRoot=${top##*/}${sourceRoot:+/${sourceRoot#*/}}
    cd "${top%/*}"; runHook postUnpack; cd "$sourceRoot"
elif [[ "${sourceRoot:-}" == */* ]]; then cd "${sourceRoot#*/}"
elif [ -n "${sourceRoot:-}" ] && [ "$PWD" = /build/source ] && [ -d "$sourceRoot" ]; then cd "$sourceRoot"
fi
if [ -n "${dontPatch:-}" ]; then PATCHES=
elif [ -n "${patchPhase:-}" ]; then echo "+ patchPhase"; eval "$patchPhase"; prePatch= postPatch=
else
    [ -z "$theirs" ] || runHook prePatch
    for p in "${patches[@]}"; do
        echo "+ patch ${p##*/}"
        case "$p" in *.gz) gzip -dc "$p";; *.xz) xz -dc "$p";; *.bz2) bzip2 -dc "$p";; *) cat "$p";; esac > /build/tmp/patch
        if [ ${#patchFlags[@]} -gt 0 ]; then patch ${patchFlags[@]} -i /build/tmp/patch; else patch -p1 -i /build/tmp/patch; fi
    done
fi
for p in $PATCHES; do
    echo "+ patch ${p##*/}"
    patch -p1 -i "$p"
done
[ -z "$theirs" ] || [ -n "${dontPatch:-}" ] || runHook postPatch
pwd > /build/top
# nixpkgs does all of it in one shell, so what the steps up to here have said to those after them goes along.
[ -z "$theirs" ] || { export -p | sed 's/^declare -x/declare -gx/' > /build/said; dirs -l -p > /build/folders; }
# What is only fetched, and proved by all that comes of it, is made of nothing else.
[ -z "${whole:-}" ] || { pwd > /build/where; exit 0; }
# What is to be built can be in a folder of it.
cd "${FOLDER:-${cargoRoot:-${modRoot:-.}}}"
pwd > /build/where
# Lists of libraries, from the source or beside it. Some sources have them all in a folder called
# vendor, and for Rust say so in settings of their own, as that name is used for other things.
for i in /build/sources/*/Cargo.lock /build/sources/*/go.sum; do cp "$i" .; done
# Some have one that isn't right, and nixpkgs has them all fetched anew.
[ -z "${deleteVendor:-}" ] || [ ! -d vendor ] || mv vendor /build/vendor-as-it-was
[ ! -f Cargo.lock ] || { [ -d vendor ] && cat .cargo/config* 2> /dev/null | grep -q vendor; } || cp Cargo.lock /build/Cargo.lock
[ ! -f go.sum ] || [ -f vendor/modules.txt ] || cp go.sum /build/go.sum
# And the same for JavaScript, whose lists are only looked at if the recipe has a checksum of all that they name.
cd "$(</build/top)"
[ -z "${npm_sum:-}" ] || cp "$(npm_lock)" /build/package-lock.json
[ -z "${yarn_sum:-}" ] || cp "${yarn_lock:-yarn.lock}" /build/yarn.lock
# For .NET, what comes with it. Two sorts of that are very large, and only a program that says so somewhere has a use for them.
if [ "${made_by:-}" = buildDotnetModule ]; then
    aot=.; fast=.
    if grep -rqi aot . || grep -qi aot /build/upstream; then aot=; fi
    if grep -rqi readytorun . || grep -v ^nuget /build/upstream | grep -qi readytorun; then fast=; fi
    for i in ${nuget_packs:-}; do case "$i" in *.ILCompiler\|*|*.NativeAOT.*) [ -n "$aot" ] || echo "$i";; *.Crossgen2.*) [ -n "$fast" ] || echo "$i";; *) echo "$i";; esac; done > /build/nuget-wanted
fi
exit
fi
cd "$(</build/where)"

# ---- Libraries that were fetched ----

# cargo looks for each crate in a folder, with a file that says what its checksum was.
if [ -f /build/crates/list ]; then
    mkdir -p /build/vendor "$HOME/.cargo"
    while read -r name sum; do
        tar --no-same-owner -xzf "/build/crates/$name.crate" -C /build/vendor
        printf '{"files":{},"package":"%s"}' "$sum" > "/build/vendor/$name/.cargo-checksum.json"
    done < /build/crates/list
    printf '[source.crates-io]\nreplace-with = "fetched"\n[source.fetched]\ndirectory = "/build/vendor"\n' > "$HOME/.cargo/config.toml"
fi
export CARGO_HOME="$HOME/.cargo" CARGO_BUILD_JOBS="$CORES"
# And for projects in git, which are in /build/projects, cargo is let take them out of there by itself. Each holds only one
# commit and not what came before, which git takes no notice of only if it is told to.
if [ -f /build/gitconfig ]; then
    export GIT_CONFIG_GLOBAL=/build/gitconfig GIT_CONFIG_NOSYSTEM=1
    mkdir -p /build/git
    cat > /build/git/git <<'GIT'
#!/bin/sh
for i; do shift; set -- "$@" "$i"; [ "$i" != fetch ] || set -- "$@" --update-shallow; done
exec "$GIT_AT/bin/git" "$@"
GIT
    chmod +x /build/git/git
    PATH=/build/git:$PATH CARGO_NET_GIT_FETCH_WITH_CLI=true cargo fetch --locked
fi
export CARGO_NET_OFFLINE=true
# go looks for modules as it would on the network. It proves them by go.sum.
export GOPROXY=off
[ ! -f /build/modules/list ] || GOPROXY=file:///build/modules
export GOSUMDB=off GOTOOLCHAIN=local GOPATH=/build/go GOCACHE=/build/tmp/go GOTELEMETRY=off GOFLAGS="${GOFLAGS:--trimpath}" CGO_ENABLED="${CGO_ENABLED:-0}"

# ---- Building ----

# Programs in LOGIC 66: each file that has a 'PROGRAM' in it.
build_l66() {
    needs l66 L66
    local f n
    mkdir -p "$OUT/bin"
    for f in *.l66; do
        grep -qE "^[[:space:]]*'?PROGRAM'?[[:space:]]" "$f" || continue
        n=${f%.l66}
        # The only one is called what the package is.
        [ "$(grep -lE "^[[:space:]]*'?PROGRAM'?[[:space:]]" *.l66 | wc -l)" -ne 1 ] || n=$NAME
        l66 build "$f" "$OUT/bin/$n"
    done
}

# The usual ways to build, and then to put in place.
build_usual() {
    if [ -f build.ninja ] && [ -z "${dontUseNinjaBuild:-}" ]; then ninja -j "$CORES" "${ninjaFlags[@]}"
    elif [ -f "${makefile:-Makefile}" ] || [ -f makefile ] || [ -f GNUmakefile ]; then make ${makefile:+-f "$makefile"} -j "$CORES" SHELL="$SHELL" "${makeFlags[@]}" "${buildFlags[@]}"
    fi
}
install_usual() {
    if [ -f build.ninja ] && [ -z "${dontUseNinjaInstall:-}" ]; then ninja "${ninjaFlags[@]}" "${installTargets[@]:-install}"
    elif [ -f "${makefile:-Makefile}" ] || [ -f makefile ] || [ -f GNUmakefile ]; then make ${makefile:+-f "$makefile"} SHELL="$SHELL" "${makeFlags[@]}" "${installFlags[@]}" "${installTargets[@]:-install}"
    fi
}

# What nixpkgs' own way of building does, in its order.
build_theirs() {
    local flags=() tags_are= f p build=
    . /build/said
    cd "$(</build/top)"
    # Where it is, and before that the folders that it is to go back to, the farthest first.
    mapfile -t flags < /build/folders
    cd "${flags[-1]}"; for ((p = ${#flags[@]} - 2; p >= 0; p--)); do pushd "${flags[p]}" > /dev/null; done
    flags=()
    export NIX_CFLAGS_COMPILE NIX_LDFLAGS
    # Whatever is fetched with a network has to be able to tell who it is speaking to.
    for f in $INPUTS; do [ ! -f "$f/etc/ssl/certs/ca-bundle.crt" ] || export SSL_CERT_FILE=$f/etc/ssl/certs/ca-bundle.crt NIX_SSL_CERT_FILE=$f/etc/ssl/certs/ca-bundle.crt GIT_SSL_CAINFO=$f/etc/ssl/certs/ca-bundle.crt NODE_EXTRA_CA_CERTS=$f/etc/ssl/certs/ca-bundle.crt; done
    if [ "$made_by" = fetchPnpmDeps ]; then pnpm_fetch; return; fi
    if [ -n "${buildCommand:-}" ]; then echo "+ buildCommand"; cd /build/source; eval "$buildCommand"; return; fi
    if [ -n "${autoreconfPhase:-}" ]; then echo "+ autoreconfPhase"; eval "$autoreconfPhase"
    elif [ -n "${autoreconf:-}" ]; then
        runHook preAutoreconf
        if [ ${#autoreconfFlags[@]} -gt 0 ]; then autoreconf ${autoreconfFlags[@]}; else autoreconf -fi; fi
        runHook postAutoreconf
    fi
    # These are in $OUT, but the steps that fill that may want to make it themselves.
    ! declare -F make_pythons > /dev/null || { make_pythons; pythons=1; }
    releaseDir=$(</build/where)/target/release tmpDir=$releaseDir
    export releaseDir
    [ -z "${npm_config:-}" ] || npm_libraries
    if [ "$made_by" = buildDotnetModule ]; then dotnet_names; dotnet_here; nuget_lay; [ -n "${dontConfigureNuget:-}" ] || nuget_config; fi
    runHook preConfigure
    if [ -n "${configurePhase:-}" ]; then echo "+ configurePhase"; eval "$configurePhase"
    elif [ -n "${dontConfigure:-}" ]; then :
    elif [ "$made_by" = buildDotnetModule ]; then [ -n "${dontDotnetConfigure:-}" ] || dotnet_configure
    elif [ "$made_by" != mkDerivation ] && [ "$made_by" = "${made_by#buildPython}" ]; then :
    elif [ -n "${qmake:-}" ] && [ -z "${dontUseQmakeConfigure:-}" ]; then
        qmake PREFIX="$OUT" NIX_OUTPUT_OUT="$OUT" NIX_OUTPUT_DEV="$OUT" NIX_OUTPUT_BIN="$OUT" NIX_OUTPUT_QML="$OUT/${qt_prefix:-lib/qt-6}/qml" NIX_OUTPUT_PLUGIN="$OUT/${qt_prefix:-lib/qt-6}/plugins" \
            CONFIG+=release CONFIG+=nostrip "${qmakeFlags[@]}"
    elif [ -z "${dontUseCmakeConfigure:-}" ] && has cmake && { [ -n "${cmakeDir:-}" ] || [ -f CMakeLists.txt ]; }; then
        # From inside the folder that it is built in, which is what nixpkgs says other places from.
        if [ -n "${dontUseCmakeBuildDir:-}" ]; then f=.; else mkdir -p "${cmakeBuildDir:-build}"; cd "${cmakeBuildDir:-build}"; f=..; fi
        cmake "${cmakeDir:-$f}" $(! has ninja || echo -GNinja) -DCMAKE_BUILD_TYPE="${cmakeBuildType:-Release}" -DCMAKE_INSTALL_PREFIX="$OUT" -DCMAKE_INSTALL_LIBDIR=lib \
            -DCMAKE_INSTALL_RPATH_USE_LINK_PATH=ON -DBUILD_TESTING=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5 "${cmakeFlags[@]}"
    elif [ -z "${dontUseMesonConfigure:-}" ] && has meson && [ -f meson.build ]; then
        meson setup build --prefix="$OUT" --libdir=lib --buildtype="${mesonBuildType:-release}" --wrap-mode=nodownload -Dauto_features="${mesonAutoFeatures:-enabled}" "${mesonFlags[@]}"
        cd build
    elif [ -n "${configureScript:-}" ] || [ -x configure ] || [ -f configure ]; then
        f=${configureScript:-./configure}
        if [ -f "$f" ]; then chmod +x "$f"; fix_script "$f"; fi
        # Some want it said in another way, such as "-prefix " and then where.
        if [ -n "${dontAddPrefix:-}" ]; then $f "${configureFlags[@]}"; else $f ${prefixKey:---prefix=}$OUT "${configureFlags[@]}"; fi
    fi
    runHook postConfigure
    [ -z "${yarn_config:-}" ] || [ -n "${dontYarnInstallDeps:-}" ] || yarn_libraries
    [ -z "${pnpm_config:-}" ] || [ -n "${dontPnpmConfigure:-}" ] || pnpm_libraries
    if [ -n "${buildPhase:-}" ]; then echo "+ buildPhase"; eval "$buildPhase"
    elif [ -n "${dontBuild:-}" ]; then runHook preBuild; runHook postBuild
    else
        runHook preBuild
        case "$made_by" in
            buildRustPackage)
                if [ -n "${dontCargoBuild:-}" ]; then build_usual; else
                [ -z "${buildAndTestSubdir:-}" ] || cd "$buildAndTestSubdir"
                flags=(); for f in "${buildFeatures[@]}" "${cargoBuildFeatures[@]}"; do flags+=("--features=$f"); done
                [ -z "${buildNoDefaultFeatures:-}" ] || flags+=(--no-default-features)
                cargo build --release --frozen "${flags[@]}" "${cargoBuildFlags[@]}"
                [ -z "${buildAndTestSubdir:-}" ] || cd "$(</build/top)"
                fi;;
            buildGoModule)
                cd "$(</build/where)"
                for f in "${tags[@]}"; do tags_are="$tags_are${tags_are:+,}$f"; done
                mkdir -p /build/go/bin
                # Every program in it, unless it says which. Those that are only for whoever works on it are left out.
                if [ ${#subPackages[@]} -eq 0 ]; then
                    go list ${tags_are:+-tags "$tags_are"} -f '{{if eq .Name "main"}}{{.Dir}}{{end}}' ./... > /build/tmp/programs
                    p='(/_|examples|Godeps|testdata'; for f in ${excludedPackages[*]}; do p="$p|$f"; done; p="$p)"
                    while IFS= read -r f; do
                        f=.${f#"$PWD"}
                        [ "$f" = . ] || [[ ! $f =~ $p ]] || continue
                        subPackages+=("$f")
                    done < <(grep . /build/tmp/programs)
                fi
                for f in "${subPackages[@]}"; do
                    case "$f" in .|./*|*.*/*) ;; *) f=./$f;; esac
                    go build ${tags_are:+-tags "$tags_are"} -ldflags="-buildid= ${ldflags[*]}" -o /build/go/bin/ "$f"
                done
                cd "$(</build/top)";;
            buildPython*) if [ "$format" != other ]; then build_python; else build_usual; fi;;
            buildDotnetModule) [ -n "${dontDotnetBuild:-}" ] || dotnet_each dotnet_build_one;;
            *)
                if [ -n "${npm_build:-}" ] && [ -z "${dontNpmBuild:-}" ]; then npm_run
                elif [ -n "${pnpm_build:-}" ] && [ -z "${dontPnpmBuild:-}" ]; then pnpm_run
                elif [ -n "${yarn_build:-}" ] && [ -z "${dontYarnBuild:-}" ]; then yarn --offline "${yarnBuildScript:-build}" "${yarnBuildFlags[@]}"
                elif [ "$made_by" != buildNpmPackage ]; then build_usual
                fi;;
        esac
        runHook postBuild
    fi
    [ -z "${pythons:-}" ] || mv "$OUT" /build/pythons
    if [ -n "${installPhase:-}" ]; then echo "+ installPhase"; eval "$installPhase"
    elif [ -n "${dontInstall:-}" ]; then :
    else
        runHook preInstall
        case "$made_by" in
            buildRustPackage) if [ -n "${dontCargoInstall:-}" ]; then install_usual; else
                p=$(</build/where)/target/release
                for f in "$p"/*; do
                    [ -f "$f" ] && [ -x "$f" ] || continue
                    case "$f" in *.so) install -Dm755 -t "$OUT/lib" "$f";; *) installBin "$f";; esac
                done; fi;;
            buildGoModule) mkdir -p "$OUT/bin"; cp -r /build/go/bin/* "$OUT/bin/";;
            buildPython*) if [ "$format" != other ]; then install_python; else install_usual; fi;;
            buildDotnetModule) [ -n "${dontDotnetInstall:-}${dontPublish:-}" ] || dotnet_each dotnet_publish_one;;
            *)
                if [ -n "${npm_install:-}" ] && [ -z "${dontNpmInstall:-}" ]; then npm_put
                elif [ -n "${yarn_install:-}" ] && [ -z "${dontYarnInstall:-}" ]; then yarn_put
                elif [ "$made_by" != buildNpmPackage ]; then install_usual
                fi;;
        esac
        runHook postInstall
    fi
    [ -z "${pythons:-}" ] || { mkdir -p "$OUT/lib"; mv /build/pythons/lib/* "$OUT/lib/"; }
    for f in "${after_install[@]}"; do "$f"; done
    for f in "${before_fixup[@]}"; do "$f"; done
    if [ "$made_by" = buildDotnetModule ]; then dontStrip=1; [ -n "${dontFixup:-}${dontDotnetFixup:-}" ] || dotnet_put; fi
    if [ -n "${fixupPhase:-}" ]; then echo "+ fixupPhase"; eval "$fixupPhase"
    else
        runHook preFixup
        for f in "${fixup[@]}"; do "$f"; done
        # Last, so that what is around it already goes along.
        [ -z "${wrap_python:-}" ] || wrapPythonPrograms
        runHook postFixup
    fi
    [ -z "${pnpm_config:-}" ] || [ -n "${dontPnpmConfigure:-}" ] || pnpm_forget
}

steps=(/build/steps/*)
if [ ${#steps[@]} -gt 0 ]; then
    # All in the one shell, so that each goes on where the last left off.
    for step in "${steps[@]}"; do
        echo "+ $(<"$step")"
        . "$step"
    done
elif [ -n "$theirs" ]; then
    build_theirs
    [ ! -e "$OUT" ] || keep_lent
    case "$made_by" in buildPython*) check_python;; esac
elif [ -f meson.build ]; then
    needs meson MESON; needs ninja NINJA
    meson setup /build/out --prefix="$OUT" --libdir=lib --buildtype=release --wrap-mode=nodownload
    ninja -C /build/out -j "$CORES"
    ninja -C /build/out install
elif [ -f CMakeLists.txt ]; then
    needs cmake CMAKE
    cmake -B /build/out -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$OUT" -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_RPATH_USE_LINK_PATH=ON
    cmake --build /build/out -j "$CORES"
    cmake --install /build/out
elif [ -f Cargo.toml ]; then
    needs cargo RUST; needs rustc RUST
    [ -f Cargo.lock ] || { echo "It has no Cargo.lock to say which libraries it is made of. One can be given as another 'SOURCE'"; exit 1; }
    cargo build --release --frozen
    # Every program that came of it, and every library that others can use.
    for f in target/release/*; do
        [ -f "$f" ] && [ -x "$f" ] || continue
        case "$f" in *.so) mkdir -p "$OUT/lib"; cp "$f" "$OUT/lib/";; *) mkdir -p "$OUT/bin"; cp "$f" "$OUT/bin/";; esac
    done
elif [ -f go.mod ]; then
    needs go GO
    mkdir -p "$OUT/bin"
    # What is meant to be run is at the top, or in cmd.
    what=./...
    if grep -qsE '^package main$' ./*.go; then what=.; elif [ -d cmd ]; then what=./cmd/...; fi
    go build -ldflags="-s -w -buildid=" -o "$OUT/bin/" $what
elif [ -f configure ]; then
    # Nearly every one of these begins with /bin/sh, which is here.
    sh ./configure --prefix="$OUT"
    make -j "$CORES"
    make install
elif [ -f Makefile ] || [ -f makefile ] || [ -f GNUmakefile ]; then
    make -j "$CORES" PREFIX="$OUT" prefix="$OUT"
    make install PREFIX="$OUT" prefix="$OUT"
elif l=(*.l66); [ ${#l[@]} -gt 0 ]; then
    build_l66
else
    echo "Nothing here says how it is built, so 'BUILD' has to: there is no meson.build, CMakeLists.txt, Cargo.toml, go.mod, configure, Makefile or .l66 file"
    exit 1
fi

# ---- Putting it in order ----

cd /build
[ -z "${dontFixup:-}" ] || exit 0
[ ! -d "$OUT/sbin" ] || [ -h "$OUT/sbin" ] || [ -e "$OUT/bin" ] || { mv "$OUT/sbin" "$OUT/bin"; ln -s bin "$OUT/sbin"; }
while IFS= read -r -d '' f; do
    # There can be tens of thousands of them, so nothing is started to look at one.
    LC_ALL=C IFS= read -r -N 4 p < "$f" 2> /dev/null || true
    if [ "$p" = $'\177ELF' ]; then
        # What is only for finding faults names the compiler and everything it used. And a
        # program can have been told of more places for libraries than it has any use for.
        [ ! -w "$f" ] && chmod u+w "$f"
        ! has strip || [ -n "${dontStrip:-}" ] || strip -S -p "$f" 2> /dev/null || true
        if has patchelf && [ -z "${dontPatchELF:-}" ] && patchelf --print-rpath "$f" > /dev/null 2>&1; then patchelf --shrink-rpath --allowed-rpath-prefixes /nix/store "$f" 2> /dev/null || true; fi
    elif [ -x "$f" ] && [ -z "${dontPatchShebangs:-}" ]; then fix_script "$f"
    fi
done < <(find "$OUT" -type f -print0)
# Last of all, since each of those before could undo it.
[ -z "${finish:-}" ] || [ -n "${dontAutoPatchelf:-}" ] || autoPatchelf "$OUT"
