#!/bin/sh
# Test cybrpk against a cache made on the spot. Nothing is downloaded, and
# everything happens in a temporary folder.
#
# Needs python3, cc, curl, openssl, xz and zstd. bwrap is needed to run what
# was fetched; without it, that part is passed over.
cd "$(dirname "$0")/.." || exit 2
cybrpk=$PWD/cybrpk
work=$(mktemp -d) || exit 2
trap 'rm -rf "$work"' EXIT
passed=0 failed=0
pass() { passed=$((passed + 1)); }
fail() { failed=$((failed + 1)); echo "False.  $1"; cat "$work/out"; }

for need in python3 cc curl openssl xz zstd; do
    command -v $need > /dev/null || { echo "cybrpk's tests need $need"; exit 2; }
done
python3 tests/cache.py "$work/cache" || exit 2

export CYBRPK_ROOT="$work/root folder"          # a space, to be awkward
export CYBRPK_CACHE="file://$work/cache"
export CYBRPK_NAMES="file://$work/cache/store-paths.xz"
CYBRPK_KEY=$(cat "$work/cache/key"); export CYBRPK_KEY

# says NAME CODE TEXT command...: must end with CODE and say TEXT
says() {
    name=$1 code=$2 text=$3; shift 3
    "$@" > "$work/out" 2>&1; got=$?
    if [ $got -eq $code ] && grep -qF -- "$text" "$work/out"; then pass
    else fail "$name (ended with $got)"; fi
}

says "try before fetch" 1 "hello. Not fetched yet" "$cybrpk" try hello
says "fetch"            0 "3 n 3."                 "$cybrpk" fetch hello
says "fetch again"      0 "Download.  0 B"         "$cybrpk" fetch hello
says "exact version"    0 "Found.     two-2.0"     "$cybrpk" fetch two-2.0
says "several versions" 1 "two. More than one version" "$cybrpk" fetch two
says "unknown"          1 "nothing. Unknown"       "$cybrpk" fetch nothing
says "try outside"      1 "Not fetched yet"        "$cybrpk" try ../names
if command -v bwrap > /dev/null && bwrap --ro-bind / / true 2> /dev/null; then
    says "try"            0 "Hello, world."          "$cybrpk" try hello
    says "try with words" 0 "a  b, world."           "$cybrpk" try hello "a  b"
else
    echo "Passed over: running what was fetched (bwrap isn't usable here)"
fi

# Each of these is wrong in one way. All must be refused, for that reason,
# and leave nothing in the store.
ls "$CYBRPK_ROOT/nix/store" > "$work/before"
while IFS='|' read -r name why; do
    says "$name" 1 "$why" "$cybrpk" fetch "$name"
done <<'LIST'
forged|Signature. False
unsigned|Signature. False
resized|Signature. False
needy|Signature. False
hidden|Signature. False
repeated|References repeated
spoiled|Checksum. False
cut|Checksum. False
address|Unsafe address
swapped|The cache sent a different unit
missing|Not downloaded
climber|Archive. Unsafe name
slasher|Archive. Unsafe name
linker|Archive. Out of order
trailer|Archive. Damaged
hollow|Archive. Cut short
LIST
ls "$CYBRPK_ROOT/nix/store" > "$work/after"
cp "$work/after" "$work/out"
if cmp -s "$work/before" "$work/after" && [ ! -e "$CYBRPK_ROOT/work/evil" ]; then pass
else fail "something refused was stored"; fi

# The usual key must not believe this cache.
unset CYBRPK_KEY
says "another key" 1 "Signature. False" env CYBRPK_ROOT="$work/other" "$cybrpk" fetch hello

echo "cybrpk. Passed. $passed  Failed. $failed"
[ $failed -eq 0 ]
