# What happens inside, when cybrpk builds a package. See recipes.l66 for what is around it.
#
# It finds everything that was asked for, unpacks the source, goes through the steps, or
# works out the usual ones, and leaves nothing behind that leads to more than is needed.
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
    echo "Nothing here says how it is built, so 'BUILD' has to: there is no meson.build, CMakeLists.txt, configure, Makefile or .l66 file"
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
