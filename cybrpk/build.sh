# What happens inside, when cybrpk builds a package. See recipes.l66 for what is around it.
#
# It is run twice. With "look" it unpacks the source, changes it as the patches say, and puts
# down what the source has to say of its libraries, so that they can be fetched. With "build"
# it goes through the steps, or works out the usual ones, and leaves nothing behind that
# leads to more than is needed.
set -eo pipefail
shopt -s nullglob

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

# ---- The source ----

# The first is what is built. It may be a folder, an archive, or a single file.
if [ "$1" = look ]; then
mkdir -p /build/source
cd /build/source
if [ -d "$SOURCE_1" ]; then
    cp -r "$SOURCE_1/." .
else
    case "$SOURCE_1" in
        *.zip) needs unzip UNZIP; unzip -q "$SOURCE_1";;
        *.tar|*.tar.*|*.tgz|*.tbz2|*.txz|*.tzst) tar -xf "$SOURCE_1" --no-same-owner;;
        *) cp "$SOURCE_1" .;;
    esac
    # Most archives hold one folder with everything in it.
    all=(*)
    if [ ${#all[@]} -eq 1 ] && [ -d "${all[0]}" ]; then cd "${all[0]}"; fi
fi
chmod -R u+w .
for p in $PATCHES; do
    echo "+ patch ${p##*/}"
    patch -p1 -i "$p"
done
# What is to be built can be in a folder of it.
cd "${FOLDER:-.}"
pwd > /build/where
# Lists of libraries, from the source or beside it. Some sources have them all in a folder called
# vendor, and for Rust say so in settings of their own, as that name is used for other things.
for i in /build/sources/*/Cargo.lock /build/sources/*/go.sum; do cp "$i" .; done
[ ! -f Cargo.lock ] || { [ -d vendor ] && cat .cargo/config* 2> /dev/null | grep -q vendor; } || cp Cargo.lock /build/Cargo.lock
[ ! -f go.sum ] || [ -f vendor/modules.txt ] || cp go.sum /build/go.sum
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
export CARGO_HOME="$HOME/.cargo" CARGO_NET_OFFLINE=true CARGO_BUILD_JOBS="$CORES"
# go looks for modules as it would on the network. It proves them by go.sum.
export GOPROXY=off
[ ! -f /build/modules/list ] || GOPROXY=file:///build/modules
export GOSUMDB=off GOTOOLCHAIN=local GOPATH="$HOME/go" GOCACHE=/build/tmp/go GOTELEMETRY=off GOFLAGS="${GOFLAGS:--trimpath}" CGO_ENABLED="${CGO_ENABLED:-0}"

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

steps=(/build/steps/*)
if [ ${#steps[@]} -gt 0 ]; then
    # All in the one shell, so that each goes on where the last left off.
    for step in "${steps[@]}"; do
        echo "+ $(<"$step")"
        . "$step"
    done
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
[ ! -d "$OUT/sbin" ] || [ -h "$OUT/sbin" ] || [ -e "$OUT/bin" ] || { mv "$OUT/sbin" "$OUT/bin"; ln -s bin "$OUT/sbin"; }
while IFS= read -r -d '' f; do
    head -c 4 "$f" > /build/tmp/first
    if [ "$(tr -d '\0' < /build/tmp/first)" = $'\177ELF' ]; then
        # What is only for finding faults names the compiler and everything it used. And a
        # program can have been told of more places for libraries than it has any use for.
        [ ! -w "$f" ] && chmod u+w "$f"
        ! has strip || strip -S -p "$f" 2> /dev/null || true
        ! has patchelf || patchelf --print-rpath "$f" > /dev/null 2>&1 && patchelf --shrink-rpath --allowed-rpath-prefixes /nix/store "$f" 2> /dev/null || true
    elif [ -x "$f" ] && [ "$(head -c 2 "$f" | tr -d '\0')" = "#!" ]; then
        # A script goes by where a program is on most systems. Say where it is in this one.
        IFS= read -r line < "$f" || true
        read -r program first rest <<< "${line#\#!}"
        if [ "${program##*/}" = env ] && [ -n "$first" ]; then name=$first; more=$rest; else name=${program##*/}; more="$first${rest:+ $rest}"; fi
        case "$program" in /nix/store/*) continue;; esac
        if place=$(type -P "$name"); then
            place=$(readlink -f "$(dirname "$place")")/$name
            { printf '#!%s\n' "$place${more:+ $more}"; tail -n +2 "$f"; } > /build/tmp/script
            cat /build/tmp/script > "$f"
        fi
    fi
done < <(find "$OUT" -type f -print0)
