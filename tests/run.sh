#!/bin/sh
# Run every test. Usage: tests/run.sh   (from anywhere; build l66 first)
#
#   good/    programs that must work and print exactly NAME.out
#   refuse/  programs that must stop with a refusal and print exactly NAME.out
#   bad/     programs the compiler must reject; the first line of each says
#            which line it must blame, and part of the reason
cd "$(dirname "$0")/.." || exit 2
l66=${L66:-$PWD/l66}
work=$(mktemp -d) || exit 2
trap 'rm -rf "$work" tests/good/tidy-[12].l66 examples/tidy-[12].l66' EXIT
ulimit -v 200000        # so that memory which isn't handed back is noticed
passed=0 failed=0

pass() { passed=$((passed + 1)); }
fail() { failed=$((failed + 1)); echo "False.  $1"; }

for f in tests/good/*.l66 examples/*.l66; do
    case $f in */tidy-?.l66) continue;; esac
    "$l66" run "$f" > "$work/out" 2> "$work/err" < /dev/null; code=$?
    want=${f%.l66}.out
    if [ $code -ne 0 ]; then fail "$f stopped with $code"; cat "$work/out" "$work/err"; continue; fi
    if cmp -s "$work/out" "$want"; then pass; else fail "$f"; diff "$want" "$work/out"; fi

    # Tidying must not change what a program does, and doing it twice must
    # change nothing more. The copies go beside the original, for 'USE'.
    t=${f%/*}/tidy-1.l66 u=${f%/*}/tidy-2.l66
    cp "$f" "$t"
    "$l66" tidy "$t" && cp "$t" "$u" &&
        "$l66" tidy "$u" && cmp -s "$t" "$u" &&
        "$l66" run "$t" 2> /dev/null < /dev/null | sed 's/tidy-1/'"$(basename "$f" .l66)"'/g' > "$work/out" && cmp -s "$work/out" "$want" &&
        pass || fail "$f after tidy"
done

for f in tests/refuse/*.l66; do
    "$l66" run "$f" > "$work/out" 2>&1; code=$?
    if [ $code -eq 1 ] && cmp -s "$work/out" "${f%.l66}.out"; then pass
    else fail "$f (stopped with $code)"; diff "${f%.l66}.out" "$work/out"; fi
done

for f in tests/bad/*.l66; do
    IFS= read -r first < "$f"
    first=${first#-- }; line=${first%%|*}; why=${first#*|}
    "$l66" check "$f" > "$work/out" 2>&1; code=$?
    if [ $code -eq 1 ] && grep -q "Line. *$line\$" "$work/out" && grep -qF -- "$why" "$work/out"
    then pass; else fail "$f (stopped with $code)"; cat "$work/out"; fi
done

echo "Passed. $passed  Failed. $failed"
[ $failed -eq 0 ]
