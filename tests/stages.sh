#!/bin/sh
# Hold the two compilers against each other: l66-1, in C, and l66, in LOGIC 66.
# Usage: tests/stages.sh   (from anywhere; build both first)
#
# Both must make the very same assembly, and C, from every program here, and say the
# same of every mistake. Then l66 makes itself, and what it makes makes itself again:
# all three have to be alike.
cd "$(dirname "$0")/.." || exit 2
work=$(mktemp -d) || exit 2
trap 'rm -rf "$work"' EXIT
passed=0 failed=0

pass() { passed=$((passed + 1)); }
fail() { failed=$((failed + 1)); echo "False.  $1"; }

# l66-1 stays as it is, and knows no word that came later. These use some, or are told of them, and so they are
# only for l66. The compiler's own files can never be among them.
newer="$( { grep -lE "^[^-]*'(ASSIMILATE|SETTING|MEMORY|PROCESSOR|HIDES|OFFLINE|PACKAGE|ENABLE|DISABLE|GIVES|WHERE|ANY)'|^[^-]*'WITH' \(|^[^-]*WRITTEN_OUT|^[^-]*[^\\]\\\\\(" -r tests modules apps cybrpk --include='*.l66'
    ls tests/bad/inside-*.l66 tests/bad/each-*.l66 tests/bad/inner-*.l66 tests/bad/any-*.l66 tests/good/formats.l66 tests/good/inside.l66 tests/good/calling-inner.l66; } | sed 's|^|./|') ./modules/bluetooth.l66 ./tests/bad/service_more.l66"

# And so are those that bring in one of these, however far away.
more=yes
while [ -n "$more" ]; do
    more=
    for f in $(find . -name '*.l66' ! -name 'tidy-?.l66' ! -path './compiler/*'); do
        case " $(echo $newer) " in *" $f "*) continue;; esac
        for used in $(sed -n "s/^'USE' \"\([^\"]*\)\";.*/\1/p" "$f"); do
            case $used in mondas/*) used=modules/${used#mondas/};; *) used=$(realpath -m --relative-to=. "${f%/*}/$used");; esac
            case " $(echo $newer) " in *" ./$used "*) newer="$newer $f"; more=yes; break;; esac
        done
    done
done

for f in $(find . -name '*.l66' ! -name 'tidy-?.l66' | sort); do
    if printf '%s\n' $newer | grep -qx "$f"; then
        ./l66-1 check "$f" > /dev/null 2>&1 && fail "$f isn't newer" || pass
        continue
    fi
    for order in show options; do
        ./l66-1 $order "$f" > "$work/1" 2>&1; one=$?
        ./l66 $order "$f" > "$work/2" 2>&1; two=$?
        if [ $one -eq $two ] && cmp -s "$work/1" "$work/2"; then pass
        else fail "$order $f (stopped with $one and $two)"; diff "$work/1" "$work/2" | head -${LINES_SHOWN:-6}; fi
    done
done

./l66 build compiler/l66.l66 "$work/l66-3" && "$work/l66-3" build compiler/l66.l66 "$work/l66-4" \
    && cmp "$work/l66-3" l66 && cmp "$work/l66-3" "$work/l66-4" && pass || fail "l66 making itself"

echo "Passed. $passed  Failed. $failed"
[ $failed -eq 0 ]
