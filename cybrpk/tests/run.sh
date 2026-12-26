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

says "try before fetch" 1 "hello. Not in the system, and not fetched" "$cybrpk" try hello
says "fetch"            0 "3 n 3."                 "$cybrpk" fetch hello
says "fetch again"      0 "Download.  0 B"         "$cybrpk" fetch hello
says "exact version"    0 "Found.     two-2.0"     "$cybrpk" fetch two-2.0
says "several versions" 0 "Newest.    two-2.0, of 2"  "$cybrpk" fetch two
says "not a module"     0 "Found.     bus-1.16.4"  "$cybrpk" fetch bus
says "not a standard"   0 "Found.     procs-4.0.7" "$cybrpk" fetch procs
says "programs' part"   0 "Found.     zones-1-bin" "$cybrpk" fetch zones
"$cybrpk" fetch zones=out > /dev/null
says "plain part"       0 "noon"                   cat "$CYBRPK_ROOT/nix/store/$(cat "$CYBRPK_ROOT/units/zones=out")/share/zone"
says "no such part"     1 "zones-1. Has no part called doc" "$cybrpk" fetch zones=doc
says "too heavy"        0 "twice the baggage: 1 of 3" "$cybrpk" fetch fox
says "the usual one"    0 "echo usual"             cat "$CYBRPK_ROOT/nix/store/$(cat "$CYBRPK_ROOT/units/fox")/bin/fox"
says "by what it has"   0 "2 of 3 called playerctl-2.4, without playerctl" "$cybrpk" fetch playerctl
says "the one meant"    0 "echo meant"             cat "$CYBRPK_ROOT/nix/store/$(cat "$CYBRPK_ROOT/units/playerctl")/bin/playerctl"
says "unknown"          1 "nothing. Unknown"       "$cybrpk" fetch nothing
says "try outside"      1 "and not fetched"        "$cybrpk" try ../names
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

# ---- Systems ----

if command -v bwrap > /dev/null && bwrap --unshare-all --ro-bind / / true 2> /dev/null; then
export CYBRPK_SYSTEM="$work/my machine/system.l66"
root=$CYBRPK_ROOT lock="$work/my machine/system.lock"
# A fresh root, so that everything has to be fetched.
CYBRPK_ROOT="$work/systems"; export CYBRPK_ROOT; root=$CYBRPK_ROOT

# describe LINE...: write the system file, with these as the system
describe() { { echo "'SYSTEM' TEST;"; printf '%s\n' "$@"; echo "'END'"; } > "$CYBRPK_SYSTEM"; }
# holds WHAT FILE TEXT, lacks WHAT NAME
holds() { if grep -qF -- "$3" "$2" 2> /dev/null; then pass; else echo "$2" > "$work/out"; fail "$1"; fi; }
lacks() { if [ -e "$2" ] || [ -h "$2" ]; then echo "$2" > "$work/out"; fail "$1"; else pass; fi; }
# press KEYS command...: run it on a terminal of its own, and press KEYS once it
# asks. AHEAD is typed before that, while it is still busy.
cat > "$work/press" <<'PRESS'
#!/usr/bin/env python3
import os, pty, sys
pid, screen = pty.fork()
if pid == 0:
    os.execvp(sys.argv[2], sys.argv[2:])
seen, pressed = b"", False
os.write(screen, os.environ.get("AHEAD", "").encode())
while True:
    try:
        more = os.read(screen, 4096)
    except OSError:
        break
    if not more:
        break
    seen += more
    if b"Y..N" in seen and not pressed:
        os.write(screen, sys.argv[1].encode())
        pressed = True
print(seen.decode().replace("\r", ""))
sys.exit(os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]))
PRESS
chmod +x "$work/press"
press() { "$work/press" "$@"; }

says "no file"          1 "cybrpk begin makes one"      "$cybrpk" switch
says "begin"            0 "Made."                       "$cybrpk" begin
says "begin twice"      1 "Already there"               "$cybrpk" begin
says "begun file"       0 "figlet"                      ../l66 run "$CYBRPK_SYSTEM"
says "nothing to go by" 1 "No system yet"               "$cybrpk" clear yes
says "no systems"       0 "None yet"                    "$cybrpk" systems
says "nowhere to go"    1 "No earlier system"           "$cybrpk" back

describe "'CONTAINS' HELLO, LATER;" "PRINT(\"a note\");"
says "nobody to ask"    1 "Keyboard. Not there"         "$cybrpk" switch < /dev/null
says "press n"          0 "Nothing was changed"         press n "$cybrpk" switch
says "press Escape"     0 "Nothing was changed"         press "$(printf '\033')" "$cybrpk" switch
says "y before asking"  0 "Nothing was changed"         env AHEAD=yyy "$work/press" n "$cybrpk" switch
lacks "n makes no system" "$root/current"
lacks "n makes no lock"   "$lock"
says "press y"          0 "System 1 in use"             env AHEAD="fastfetch
n" "$work/press" "
fxy" "$cybrpk" switch
holds "the lock"        "$lock"                         "-later-1"
says "try system"       0 "Hello, world."               "$cybrpk" try hello
says "nothing to do"    0 "system 1 already matches"    "$cybrpk" switch
says "it is marked"     0 "2 units, in use"             "$cybrpk" systems

describe "'LET' MORE := [\"clash\", \"hello\"];" "'CONTAINS' HELLO, LATER;" "'IF' COUNT(MORE) = 2 'THEN' 'CONTAINS' MORE;"
says "add"              0 "Add.       clash-1"          "$cybrpk" switch yes
says "still two"        0 "3 units, in use"             "$cybrpk" systems
if [ "$(readlink "$root/current/bin/hi")" = "$(readlink "$root/systems/1/bin/hi")" ]; then pass; else fail "the first asked for wins"; fi
says "back"             0 "System 1 in use"             "$cybrpk" back
says "no further back"  1 "No earlier system"           "$cybrpk" back
says "to a number"      0 "System 2 in use"             "$cybrpk" back 2
says "unknown number"   1 "System 9. Unknown"           "$cybrpk" back 9
says "not a number"     1 "System ../1. Unknown"        "$cybrpk" back ../1

# Clearing: what any system needs stays, and what was only fetched goes.
"$cybrpk" fetch two > /dev/null; mkdir "$root/nix/store/$(cat "$root/units/two" | sed s/two/half/)"
# What a system has is looked over, and what is wrong with it is mended from the cache.
says "all there"        0 "Everything is there, and can be" "$cybrpk" check
unit=$(sed -n 's/^hello //p' "$root/current/units"); its="$root/nix/store/$unit"
cp -r "$its" "$work/as-it-was"; one=$(ls "$its/bin" | head -1); chmod -R u+w "$its"
rm "$its/bin/$one"; ln -s nowhere "$its/bin/$one"
says "a dead link"      0 "Fault.     $one, in "        "$cybrpk" check
if diff -r "$its" "$work/as-it-was" > /dev/null; then pass; else fail "mended"; fi
rm -r "${its:?}"
says "a lost unit"      0 "Isn't in the store"          "$cybrpk" switch yes
if diff -r "$its" "$work/as-it-was" > /dev/null; then pass; else fail "fetched again"; fi
# A lock from before it looked inside, with the wrong one of those in it. This has a root
# of its own, so as not to be in the way of what comes after.
wrong=$(cat "$work/cache/mistaken")
mkdir "$work/mistaken"
in_other() { env CYBRPK_ROOT="$work/mistaken/root" CYBRPK_SYSTEM="$work/mistaken/system.l66" "$@"; }
printf "'SYSTEM' TEST;\n'CONTAINS' PLAYERCTL;\n'END'\n" > "$work/mistaken/system.l66"
in_other "$cybrpk" fetch "$wrong" > /dev/null; echo "playerctl $wrong" > "$work/mistaken/system.lock"
says "a mistaken lock"  0 "Mistaken.  playerctl-2.4, which has no playerctl" in_other "$cybrpk" switch yes
holds "put right"       "$work/mistaken/root$(readlink "$work/mistaken/root/current/bin/playerctl")" "echo meant"
says "and only once"    0 "Nothing to change"           in_other "$cybrpk" switch
says "clear, press n"   0 "Nothing was removed"         press n "$cybrpk" clear
says "clear"            0 "2 units removed"             press y "$cybrpk" clear
says "clear again"      0 "Nothing to remove"           "$cybrpk" clear
lacks "its record"      "$root/units/two"
says "still whole"      0 "Hello, world."               "$cybrpk" try hello
says "back still works" 0 "System 1 in use"             "$cybrpk" back
says "clear old"        0 "1 units removed"             "$cybrpk" clear old yes
says "one system left"  0 "1.         2 units, in use"  "$cybrpk" systems
lacks "the other"       "$root/systems/2"
says "still runs"       0 "Hello, world."               "$cybrpk" try hello
says "and again"        0 "System 2 in use"             "$cybrpk" switch yes

# Settings files: given, changed, taken away, and brought back.
describe "'CONTAINS' HELLO, LATER;" "'PROGRAM' HELLO; 'FILE' \"deep/a.ini\" := \"one\\\\\\ttwo\\n\"; 'FILE' \"b\" := \"\"; 'END'"
says "add files"        0 "Add.       file hello/deep/a.ini" "$cybrpk" switch yes
printf 'one\\\ttwo\n' > "$work/want"
if cmp -s "$work/want" "$root/current/config/hello/deep/a.ini"; then pass; else fail "a file is exactly as written"; fi
says "files match"      0 "already matches"             "$cybrpk" switch
describe "'CONTAINS' HELLO, LATER;" "'PROGRAM' HELLO; 'FILE' \"deep/a.ini\" := \"new\"; 'END'"
says "change a file"    0 "Change.    file hello/deep/a.ini" "$cybrpk" switch yes
says "back to a file"   0 "Add.       file hello/b"     "$cybrpk" back
"$cybrpk" switch yes > /dev/null
describe "'CONTAINS' HELLO, LATER;"
says "remove a file"    0 "Remove.    file hello/deep/a.ini" "$cybrpk" switch yes
describe "'PROGRAM' A; 'FILE' \"x\" := \"1\";" "'FILE' \"x\" := \"1\";" "'FILE' \"x\" := \"2\"; 'END'"
says "files at odds"    1 "line 4. a/x is given differently in system.l66, line 2" "$cybrpk" switch yes
describe "'PROGRAM' A; 'FILE' \"x\" := \"1\";" "'FILE' \"x/y\" := \"1\"; 'END'"
says "file and folder"  1 "a/x/y can't go with a/x"     "$cybrpk" switch yes
for name in ../x /x x//y . "" 'x\ny'; do
    describe "'PROGRAM' A; 'FILE' \"$name\" := \"1\"; 'END'"
    says "file called '$name'" 1 "Not a file's name"    "$cybrpk" switch yes
done
describe "'PROGRAM' \"..\"; 'FILE' \"x\" := \"1\"; 'END'"
says "program called .." 1 "Not a file's name"          "$cybrpk" switch yes

# Modules, including the ones that come with Mondas.
{ echo "'USE' \"mondas/readout.l66\";"; echo "'SYSTEM' TEST; READOUT.PARTS := [\"os\"]; 'END'"; } > "$CYBRPK_SYSTEM"
says "options"          0 "Whether to have it at all."  "$cybrpk" options
says "module left off"  0 "Units.     0"                "$cybrpk" switch yes
if [ -e "$root/current/config/fastfetch" ]; then echo > "$work/out"; fail "a module that is off gives nothing"; else pass; fi
{ echo "'MODULE' GREET;"; echo "'OPTION' ENABLE := 'FALSE'; 'OPTION' TO_WHOM := \"nobody\";"
  echo "'IF' ENABLE 'THEN' 'BEGIN' 'CONTAINS' HELLO; 'PROGRAM' HELLO; 'FILE' \"a.ini\" := TO_WHOM; 'END' 'END'"; echo "'END'"; } > "$work/my machine/greet.l66"
{ echo "'USE' \"greet.l66\";"; echo "'SYSTEM' TEST; GREET.ENABLE := 'TRUE';"; echo "GREET.TO_WHOM := \"the user\"; 'END'"; } > "$CYBRPK_SYSTEM"
says "module"           0 "Add.       hello-2.12.2"     "$cybrpk" switch yes
holds "its settings"    "$root/current/config/hello/a.ini" "the user"
echo "GREET.TO_WHOM := \"x\"; 'END'" | cat "$CYBRPK_SYSTEM" - | sed "s/the user\"; 'END'/the user\";/" > "$work/two" && cp "$work/two" "$CYBRPK_SYSTEM"
says "set twice"        1 "GREET.TO_WHOM is given differently in system.l66, line 3" "$cybrpk" switch yes

# ---- Services ----

describe "'CONTAINS' SPLIT;" "'SERVICE' GREETER; 'FROM' HELLO; 'RUN' \"hello\", \"a b\"; 'END'"
says "programs in a part" 0 "Add.       split-1.0-bin"  "$cybrpk" switch yes
says "a service"        0 "/bin/hello	a b"              cat "$root/current/services"
if [ -h "$root/current/bin/hello" ]; then echo > "$work/out"; fail "a service's unit keeps to itself"; else pass; fi
says "unit is marked"   0 "hello-2.12.2 service"        cat "$lock"
describe "'CONTAINS' SPLIT, HELLO;" "'SERVICE' GREETER; 'FROM' HELLO; 'RUN' \"hello\", \"a c\"; 'END'"
says "service changed"  0 "Change.    service greeter"  "$cybrpk" switch yes
if [ -h "$root/current/bin/hello" ]; then pass; else echo > "$work/out"; fail "a unit for both is for people too"; fi
describe "'CONTAINS' HELLO;" "'SERVICE' GREETER; 'RUN' \"nothing\"; 'END'"
says "no such program"  1 "line 3. greeter has no program" "$cybrpk" switch yes
describe "'SERVICE' A; 'RUN' \"/bin/x\"; 'END'" "'SERVICE' A; 'RUN' \"/bin/y\"; 'END'"
says "services at odds" 1 "a is given differently in"   "$cybrpk" switch yes
describe "'SERVICE' \"../x\"; 'RUN' \"/bin/x\"; 'END'"
says "service's name"   1 "Not a service's name"        "$cybrpk" switch yes
describe "'PROGRAM' A; 'FILE' \"run\" := \"#!/bin/sh\"; 'FILE' \"no\" := \"x\"; 'END'"
"$cybrpk" switch yes > /dev/null
if [ -x "$root/current/config/a/run" ] && [ ! -x "$root/current/config/a/no" ]; then pass; else echo > "$work/out"; fail "a script can be run"; fi

# Services that their own units describe, which enclose then starts.
describe "'ASSIMILATE' \"tended.service\" 'FROM' TENDED;"
says "assimilated"      0 "Add.       service tended"   "$cybrpk" switch yes
cp "$work/out" "$work/said"
says "what isn't done"  0 "Passed over. tended: RestrictNamespaces=user net, PrivateUsers=yes" cat "$work/said"
sed 's|/nix/store/[a-z0-9]*-|STORE-|g' "$root/current/enclosed/tended" > "$work/tended"
if diff tests/tended.txt "$work/tended" > "$work/out"; then pass; else fail "what enclose is told"; fi
says "how it is run"    0 "how tended	MAKES	/run/ready/tended	STOPS		AGAIN	on-failure	PAUSE	6050	PATIENCE	2000	SIGNAL	2	SPARES	" cat "$root/current/facts"
says "through enclose"  0 "-mondas-keepers-1/bin/enclose	tended	/nix/store/" cat "$root/current/services"
says "somewhere to speak" 0 "/bin/scribe"               cat "$root/current/services"
says "and waits for it" 0 "while tended	READY:scribe"   cat "$root/current/facts"
says "someone it runs as" 0 "person	tended	200	200	/var/lib/tended" cat "$root/current/people"
says "and their groups" 0 "group	tenders	201	tended"  cat "$root/current/people"
says "numbers are kept" 0 "person:tended 200"           cat "$lock"
says "the bus's rules"  0 "<busconfig/>"                cat "$root$(readlink "$root/current/dbus/system.d/talks.conf")"
says "nothing to assimilate" 0 "already matches"        "$cybrpk" switch
echo 0 > "$root/current/asked/as"
says "or it is done anew" 0 "how service files are assimilated" "$cybrpk" switch yes
describe "'SERVICE' MINE; 'FROM' TENDED; 'ASSIMILATE' \"tended.service\"; 'MEMORY' 64; 'SETTING' \"User\" := \"zed\"; 'SETTING' \"Environment\" := \"X='y z'\"; 'WITH' \"W=50% \\\"so\\\"\"; 'WHILE' 'READY' TICK; 'END'" \
    "'SERVICE' TICK; 'RUN' \"/bin/x\", \"\$A b\"; 'AS' \"kit\"; 'PROCESSOR' 5; 'OFFLINE'; 'EVERY' 2 'HOURS'; 'END' 'ASSIMILATE' \"each@one-two.service\" 'FROM' TENDED; 'ASSIMILATE' \"once.service\" 'FROM' TENDED;"
says "added to"         0 "Remove.    service tended"   "$cybrpk" switch yes
holds "the last counts" "$root/current/enclosed/mine"   "most	memory.max	67108864"
holds "someone else"    "$root/current/enclosed/mine"   "user	zed"
holds "more around it"  "$root/current/enclosed/mine"   "env	X=y z"
holds "just as written" "$root/current/enclosed/mine"   'env	W=50% "so"'
says "a new number"     0 "person:zed 202"              cat "$lock"
says "and the old ones" 0 "person:tended 200"           cat "$lock"
holds "any service can be held in" "$root/current/enclosed/tick" "most	cpu.max	5000 100000"
holds "its words aren't touched" "$root/current/enclosed/tick" "start	:	/bin/x	\$A b"
holds "as a person"     "$root/current/enclosed/tick"   "user	kit"
holds "it is done with" "$root/current/facts"           "how tick	AS	kit	EVERY	7200	AGAIN	always"
says "both conditions"  0 "while mine	READY:tick READY:scribe AND" cat "$root/current/facts"
holds "one of many"     "$root/current/enclosed/each-one-two" "/bin/tended	one-two	one-two	each@one-two.service	each"
says "waits for the other" 0 "while each-one-two	READY:mine READY:scribe AND" cat "$root/current/facts"
holds "all it does"     "$root/current/enclosed/once"   "/bin/tended	b"
says "and then is done" 0 "how once	ONCE		AGAIN	no	STAYS	" cat "$root/current/facts"
says "back to what was asked" 0 "Add.       service tended" "$cybrpk" back
refuses() { name=$1 why=$2; shift 2; describe "$@"; says "$name" 1 "$why" "$cybrpk" switch yes; }
refuses "no such file"   "has no other.service; it has each@.service, gone.service, odd.service, once.service" "'ASSIMILATE' \"other.service\" 'FROM' TENDED;"
refuses "the bus is missing" "talks needs the system's bus" "'ASSIMILATE' \"talks.service\" 'FROM' TENDED;"
refuses "too much asked" "rooted.service needs RootDirectory, which Mondas can't do" "'ASSIMILATE' \"rooted.service\" 'FROM' TENDED;"
refuses "its program is gone" "which isn't there"       "'ASSIMILATE' \"gone.service\" 'FROM' TENDED;"
refuses "an odd one"    "Not a type of service: odd"    "'ASSIMILATE' \"odd.service\" 'FROM' TENDED;"
refuses "which one"     "needs a name after the @"      "'ASSIMILATE' \"each@.service\" 'FROM' TENDED;"
refuses "asked for and not done" "Mondas can't do PrivateUsers" "'SERVICE' A; 'RUN' \"/bin/x\"; 'SETTING' \"PrivateUsers\" := \"yes\"; 'END'"
refuses "not a setting at all" "Mondas can't do Memorymax" "'SERVICE' A; 'RUN' \"/bin/x\"; 'SETTING' \"Memorymax\" := \"5\"; 'END'"
refuses "a bad amount"  "Not an amount: lots"           "'SERVICE' A; 'RUN' \"/bin/x\"; 'SETTING' \"MemoryMax\" := \"lots\"; 'END'"

# Packages, built here from their source.
if grep -q -e "-bash-5.3" "$CYBRPK_ROOT/names" && grep -q busybox "$CYBRPK_ROOT/names"; then
export CYBRPK_TOOLS="bash busybox"
at="$work/my machine"
mkdir -p "$at/tool/.git" "$work/pack/thing-1"; echo 'echo "I am $0, $1"' > "$at/tool/tool.sh"; echo one > "$at/tool/.git/x"
echo "inside" > "$work/pack/thing-1/file"; tar -C "$work/pack" -cf "$work/thing.tar" thing-1
sum=$(sha256sum < "$work/thing.tar" | cut -c1-64)
tool="'PACKAGE' TOOL; 'VERSION' \"1.2\"; 'SOURCE' \"tool\"; 'BUILD' \"mkdir -p \$OUT/bin; { echo '#!/usr/bin/env bash'; cat tool.sh; } > \$OUT/bin/tool\", \"chmod +x \$OUT/bin/tool\"; 'END'"
describe "'CONTAINS' TOOL; $tool"
says "a package"        0 "Build.     tool-1.2"         "$cybrpk" switch yes
says "it runs"          0 "bin/tool, me"                "$cybrpk" try tool me
says "its script knows bash" 0 "#!/nix/store/"          head -1 "$root/current/bin/../../../$(readlink "$root/current/bin/tool" | cut -c2-)"
says "built once"       0 "already matches"             "$cybrpk" switch
says "locked"           0 "for:bash "                   cat "$lock"
echo two > "$at/tool/.git/x"
says "git's own files don't count" 0 "already matches"  "$cybrpk" switch
echo "# more" >> "$at/tool/tool.sh"
says "but the source does" 0 "Change.    tool-1.2, made anew" "$cybrpk" switch yes
thing() { echo "'PACKAGE' THING; 'VERSION' \"1\"; 'SOURCE' \"file://$work/thing.tar\" $1; 'NEEDS' TOOL, PARTED; 'WITH' \"COLOUR=blue\"; 'BUILD' \"cp file \$OUT\", \"$2\"; 'END'"; }
describe "'CONTAINS' THING; $(thing "" "true") $tool"
says "no checksum"      1 "'CHECKSUM' \"sha256:$sum\"" "$cybrpk" switch yes
describe "'CONTAINS' THING; $(thing "'CHECKSUM' \"sha256:$(echo x | sha256sum | cut -c1-64)\"" "true") $tool"
says "another checksum" 1 "Checksum. False. It is sha256:$sum" "$cybrpk" switch yes
describe "'CONTAINS' THING; $(thing "'CHECKSUM' \"sha256:$sum\"" "tool \$COLOUR > \$OUT/said; echo \$LIBRARY_PATH \$C_INCLUDE_PATH > \$OUT/paths; ls / > \$OUT/root; ls /nix/store > \$OUT/store; ls /sys/class/net \$HOME > \$OUT/net 2>&1 || true") $tool"
says "one that needs another" 0 "Built.     thing-1"    "$cybrpk" switch yes
unit=$(echo "$root"/nix/store/*-thing-1)
holds "unpacked"        "$unit/file"                    "inside"
holds "it had the other" "$unit/said"                   "bin/tool, blue"
holds "and both parts of a library" "$unit/paths"       "-parted-3/lib /nix/store/"
says "nothing of this computer" 0 "bin build dev etc nix proc tmp" sh -c 'echo $(cat "$0")' "$unit/root"
if grep -q hello "$unit/store"; then cp "$unit/store" "$work/out"; fail "nor of the store"; else pass; fi
says "it needs what it names" 0 "needs "                sh -c 'cat "$0"/made/*-thing-1' "$root"
"$cybrpk" clear yes > /dev/null
says "that is kept"     0 "bin/tool, x"                 sh -c 'for t in "$0"/nix/store/*-tool-1.2; do bash "$t/bin/tool" x; done' "$root"
if ls "$root/nix/store" | grep -q -e -busybox-; then ls "$root/nix/store" > "$work/out"; fail "what it was built with goes"; else pass; fi
says "and isn't missed" 0 "already matches"             "$cybrpk" switch
describe "'CONTAINS' THING, BUSYBOX; $(thing "'CHECKSUM' \"sha256:$sum\"" "echo again > \$OUT/again") $tool"
says "wanted in two ways" 0 "Built.     thing-1"        "$cybrpk" switch yes
describe "'CONTAINS' HELLO; $(thing "'CHECKSUM' \"sha256:$sum\"" "echo so; exit 3") $tool"
says "not asked for"    0 "Units.     1"                "$cybrpk" switch yes
says "one by itself"    1 "it ended with 3. All of what it said is in" "$cybrpk" build thing
says "what it said"     0 "+ echo so; exit 3"           cat "$root/logs/thing"
refuses "round and round" "in a circle: one, two"       "'CONTAINS' ONE; 'PACKAGE' ONE; 'VERSION' \"1\"; 'SOURCE' \"tool\"; 'NEEDS' TWO; 'END' 'PACKAGE' TWO; 'VERSION' \"1\"; 'SOURCE' \"tool\"; 'NEEDS' ONE; 'END'"
refuses "a bad version" "Not a version: new"            "'PACKAGE' ONE; 'VERSION' \"new\"; 'SOURCE' \"tool\"; 'END'"
refuses "a bad checksum" "Not a SHA-256 checksum: md5"  "'PACKAGE' ONE; 'VERSION' \"1\"; 'SOURCE' \"https://x/y\" 'CHECKSUM' \"md5\"; 'END'"
refuses "no source"     "nowhere. Not found"            "'CONTAINS' ONE; 'PACKAGE' ONE; 'VERSION' \"1\"; 'SOURCE' \"nowhere\"; 'END'"
refuses "nothing to go by" "wasn't built: it ended with 1" "'CONTAINS' ONE; 'PACKAGE' ONE; 'VERSION' \"1\"; 'SOURCE' \"tool\"; 'END'"
refuses "nothing made"  "nothing was put in \$OUT"      "'CONTAINS' ONE; 'PACKAGE' ONE; 'VERSION' \"1\"; 'SOURCE' \"tool\"; 'BUILD' \"true\"; 'END'"
refuses "needs what isn't" "nowhere. Unknown"           "'CONTAINS' ONE; 'PACKAGE' ONE; 'VERSION' \"1\"; 'SOURCE' \"tool\"; 'NEEDS' NOWHERE; 'END'"
refuses "two of a name" "one is a package already"      "'PACKAGE' ONE; 'VERSION' \"1\"; 'SOURCE' \"tool\"; 'END'" "'PACKAGE' ONE; 'VERSION' \"2\"; 'SOURCE' \"tool\"; 'END'"
# One that is changed, and is made of whatever another needs.
mkdir -p "$work/pack/b"; printf -- '--- a/file\n+++ b/file\n@@ -1 +1 @@\n-inside\n+changed\n' > "$at/fix.patch"
printf -- '--- a/file\n+++ b/file\n@@ -1 +1 @@\n-something else\n+changed\n' > "$at/wrong.patch"
like() { echo "'PACKAGE' THING; 'VERSION' \"2\"; 'SOURCE' \"file://$work/thing.tar\" 'CHECKSUM' \"sha256:$sum\"; 'PATCH' \"$1.patch\"; 'LIKE' $2; 'BUILD' \"cp file \$OUT; echo \$LIBRARY_PATH \$C_INCLUDE_PATH > \$OUT/paths\"; 'END'"; }
describe "'CONTAINS' THING; $(like fix PARTER)"
says "a patch"          0 "Built.     thing-2"          "$cybrpk" switch yes
unit=$(echo "$root"/nix/store/*-thing-2)
holds "it was changed"  "$unit/file"                    "changed"
holds "with what the other needs" "$unit/paths"         "-parted-3/lib /nix/store/"
holds "and the part to build with" "$unit/paths"        "-parted-3-dev/include"
if grep -q parter "$unit/paths"; then cp "$unit/paths" "$work/out"; fail "but not the other"; else pass; fi
says "that is locked"   0 "for:parted-3=dev "           cat "$lock"
says "and settled"      0 "already matches"             "$cybrpk" switch
sed -i 's/+changed/+changed again/' "$at/fix.patch"
says "another patch"    0 "Change.    thing-2, made anew" "$cybrpk" switch yes
describe "'CONTAINS' THING; $(like wrong PARTER)"
says "one that doesn't fit" 1 "it ended with 1"         "$cybrpk" switch yes
describe "'CONTAINS' THING; $(like fix NOWHERE)"
says "like nothing"     1 "nowhere. Unknown"            "$cybrpk" switch yes
describe "'CONTAINS' THING; 'PACKAGE' THING; 'VERSION' \"3\"; 'SOURCE' \"tool\"; 'BUILD' \"cp -r \" + PLACE_OF(\"parted-3-dev\") + \"/include \$OUT; echo mine > \$OUT/mine\"; 'END'"
says "a finished unit, altered" 0 "Built.     thing-3" "$cybrpk" switch yes
holds "it is a copy"    "$(echo "$root"/nix/store/*-thing-3)/mine" "mine"
# One made from another: what isn't said is as it was there.
base="'PACKAGE' BASE; 'VERSION' \"1\"; 'SOURCE' \"file://$work/thing.tar\" 'CHECKSUM' \"sha256:$sum\"; 'NEEDS' TOOL; 'WITH' \"COLOUR=blue\", \"SIZE=9\"; 'BUILD' \"cp file \$OUT; tool \$COLOUR\$SIZE > \$OUT/said\"; 'END' $tool"
sed -i 's/+changed again/+changed/' "$at/fix.patch"
describe "'CONTAINS' NEWER; $base 'PACKAGE' MIDDLE 'FROM' BASE; 'PATCH' \"fix.patch\"; 'END' 'PACKAGE' NEWER 'FROM' MIDDLE; 'VERSION' \"2\"; 'WITH' \"COLOUR=red\"; 'END'"
says "one from another"  0 "Built.     newer-2"        "$cybrpk" switch yes
unit=$(echo "$root"/nix/store/*-newer-2)
holds "with its steps"  "$unit/said"                    "bin/tool, red9"
holds "and its patches" "$unit/file"                    "changed"
describe "'CONTAINS' NEWER; $base 'PACKAGE' NEWER 'FROM' BASE; 'BUILD' \"echo mine > \$OUT/mine\"; 'END'"
says "other steps"      0 "Built.     newer-1"          "$cybrpk" switch yes
describe "'CONTAINS' NEWER; 'PACKAGE' BASE; 'VERSION' \"1.5\"; 'SOURCE' \"https://x/base-1.5.tar\" 'CHECKSUM' \"sha256:$sum\"; 'END' 'PACKAGE' NEWER 'FROM' BASE; 'VERSION' \"1.6\"; 'END'"
says "the old source"   1 "it still has the source of 1.5" "$cybrpk" switch yes
describe "'CONTAINS' NEWER; 'PACKAGE' BASE; 'VERSION' \"1.5\"; 'SOURCE' \"/1.5/base-1.5.2.tar\"; 'END' 'PACKAGE' NEWER 'FROM' BASE; 'VERSION' \"1.6\"; 'END'"
says "another version's" 1 "Not found"                 "$cybrpk" switch yes
describe "'CONTAINS' NEWER; 'PACKAGE' NEWER 'FROM' OTHER; 'END' 'PACKAGE' OTHER 'FROM' NEWER; 'END'"
says "from each other"  1 "in a circle: newer, other, newer" "$cybrpk" switch yes
# One made from a program that nixpkgs has. This is a small nixpkgs, with recipes in its language.
says "it reads that language" 0 "the same" sh -c '"$0" run tests/reading.l66 > "$1" && cmp "$1" tests/reading.txt && echo the same' "${L66:-../l66}" "$work/read"
commit=0123456789abcdef0123456789abcdef01234567; echo $commit > "$work/cache/git-revision"
theirs=$work/nixpkgs/$commit/pkgs; CYBRPK_RECIPES="file://$work/nixpkgs"; export CYBRPK_RECIPES
mkdir -p "$theirs/by-name/bo/borrowed" "$theirs/by-name/od/odd" "$theirs/top-level" "$theirs/tools/older" "$work/tree/tree-1/a b/deep" "$work/tree/tree-1/a.c" "$work/tree/tree-1/empty"
( cd "$work/tree/tree-1" && echo inside > file && printf '#!/bin/sh\necho ran\n' > run && chmod 755 run && chmod 644 file && ln -s ../file "a b/link" && printf 12345678 > "a b/deep/eight" && : > a.c/none
  chmod 644 "a b/deep/eight" a.c/none; cd .. && tar -cf ../tree.tar tree-1 )
cat > "$theirs/by-name/bo/borrowed/package.nix" <<S
{ lib, stdenv, fetchzip, parted, installShellFiles, makeWrapper, nowhere, runtimeShell }:
stdenv.mkDerivation (finalAttrs: {
  pname = "borrowed";
  version = "3.1";
  src = fetchzip {
    url = "file://$work/tree.tar";
    # What nix itself makes of it.
    hash = "sha256-fa/99w43gaeNK4XTTHJvE8dCkg0fHYsAyZ6NzTDCK+s=";
  };
  patches = [ ./theirs.patch ];
  postPatch = ''
    substituteInPlace run --replace-fail "ran" "ran & \${finalAttrs.version}, 'quoted'"
  '';
  nativeBuildInputs = [ installShellFiles makeWrapper ];
  buildInputs = [ parted nowhere ];
  dontConfigure = true;
  dontBuild = true;
  installPhase = ''
    runHook preInstall
    installBin run
    echo ".TH" > page; installManPage --name borrowed.1 page
    installShellCompletion --cmd borrowed --bash <(echo complete)
    makeWrapper \$out/bin/run \$out/bin/wrapped --set COLOUR "blue ink" --add-flags "--one"
    cp file \${./extra.txt} \$out
    echo "\$LIBRARY_PATH" > \$out/paths
    runHook postInstall
  '';
  env.KIND_OF = "a setting";
  postInstall = "echo \${runtimeShell} \$KIND_OF > \$out/after";
})
S
printf -- '--- a/file\n+++ b/file\n@@ -1 +1,2 @@\n inside\n+theirs\n' > "$theirs/by-name/bo/borrowed/theirs.patch"
echo extra > "$theirs/by-name/bo/borrowed/extra.txt"
printf -- '--- a/file\n+++ b/file\n@@ -1,2 +1,3 @@\n inside\n theirs\n+ours\n' > "$at/ours.patch"
echo '{ stdenv, fetchurl, dieHook, python3Packages }: stdenv.mkDerivation { pname = "odd"; version = "1"; src = fetchurl { url = "https://x/y"; hash = "sha256-fa/99w43gaeNK4XTTHJvE8dCkg0fHYsAyZ6NzTDCK+s="; }; nativeBuildInputs = [ dieHook ]; buildPhase = "${python3Packages.x.version}"; }' > "$theirs/by-name/od/odd/package.nix"
printf 'self: {\n  setter_any = setter;\n  older = callPackage ../tools/older { };\n}\n' > "$theirs/top-level/all-packages.nix"
sed "s/borrowed/older/; s/fa.99w/fb\/99w/; s/\[ .\/theirs.patch \]/[ ]/; s/\\\${.\/extra.txt}//" "$theirs/by-name/bo/borrowed/package.nix" > "$theirs/tools/older/default.nix"
describe "'CONTAINS' BORROWED; 'PACKAGE' BORROWED 'FROM' BORROWED; 'PATCH' \"ours.patch\"; 'END'"
says "from nixpkgs"     0 "Built.     borrowed-3.1"     "$cybrpk" switch yes
unit=$(echo "$root"/nix/store/*-borrowed-3.1)
says "both patches"     0 "inside theirs ours"          sh -c 'echo $(cat "$0")' "$unit/file"
says "changed as it says" 0 "ran & 3.1, 'quoted'"       cat "$unit/bin/run"
holds "a manual"        "$unit/share/man/man1/borrowed.1" ".TH"
holds "words to finish" "$unit/share/bash-completion/completions/borrowed.bash" "complete"
holds "a wrapper"       "$unit/bin/wrapped"             "export COLOUR=blue\\ ink"
holds "that runs it"    "$unit/bin/wrapped"             "/bin/run --one \"\$@\""
holds "a file of theirs" "$unit/extra.txt"              "extra"
holds "a library it names" "$unit/paths"                "-parted-3/lib"
holds "after that"      "$unit/after"                   "/bin/bash a setting"
says "its commit is locked" 0 "from:nixpkgs $commit"    cat "$lock"
says "and its recipe"   0 "from:pkgs/by-name/bo/borrowed/package.nix " cat "$lock"
says "it stays so"      0 "already matches"             "$cybrpk" switch
echo fedcba9876543210fedcba9876543210fedcba98 > "$work/cache/git-revision"
says "until it is told" 0 "already matches"             "$cybrpk" switch
echo $commit > "$work/cache/git-revision"
describe "'CONTAINS' TWO;"
says "one that isn't in the file" 0 "Built.     borrowed-3.1" "$cybrpk" build borrowed
says "nor anywhere"     1 "cybrpk build. missing isn't a 'PACKAGE' here, and nixpkgs has no recipe" "$cybrpk" build missing
describe "'CONTAINS' BORROWED; 'PACKAGE' BORROWED 'FROM' BORROWED; 'PATCH' \"ours.patch\"; 'END'"
echo "# changed" >> "$theirs/by-name/bo/borrowed/package.nix"; "$cybrpk" clear yes > /dev/null; rm "$root"/sources/*
says "one that has changed" 1 "Checksum. False. The lock has" "$cybrpk" switch
describe "'CONTAINS' OLDER; 'PACKAGE' OLDER 'FROM' OLDER; 'END'"
says "another tree"     1 "What it holds isn't what nixpkgs had" "$cybrpk" switch yes
describe "'CONTAINS' MINE; 'PACKAGE' MINE 'FROM' OLDER; 'SOURCE' \"tool\"; 'BUILD' \"cp tool.sh \$OUT/mine\"; 'END'"
says "only its version" 0 "Built.     mine-3.1"         "$cybrpk" switch yes
describe "'CONTAINS' ODD; 'PACKAGE' ODD 'FROM' ODD; 'END'"
says "what can't be followed" 1 "buildPhase depends on version of python3Packages.x; it is built with dieHook" "$cybrpk" switch yes
# One with a window, with patches from elsewhere, one that names are filled in in, and another source.
mkdir -p "$theirs/by-name/wi/windowed"; cp "$work/tree.tar" "$work/again.tar"
printf 'From: someone\nSubject: a change\n\n---\n run | 2 +-\n\ndiff --git a/a.c/new b/a.c/new\nnew file mode 100644\n--- /dev/null\n+++ b/a.c/new\n@@ -0,0 +1 @@\n+new\ndiff --git a/run b/run\nindex 12..34 100755\n--- a/run\n+++ b/run\n@@ -1,2 +1,3 @@ whatever git says here\n #!/bin/sh\n echo ran\n+echo fetched\ndiff --git a/file b/file\n--- a/file\n+++ b/file\n@@ -1 +1,2 @@\n inside\n+left out\n-- \n2.50\n' > "$work/far.patch"
# What nixpkgs keeps of that, by hand: only the changes, in order, and not those to file.
far=$(printf -- '--- a/run\n+++ b/run\n@@ -1,2 +1,3 @@\n #!/bin/sh\n echo ran\n+echo fetched\n--- /dev/null\n+++ b/a.c/new\n@@ -0,0 +1 @@\n+new\n' | sha256sum | cut -c1-64)
cat > "$theirs/by-name/wi/windowed/package.nix" <<S
{ stdenv, lib, fetchzip, fetchpatch, replaceVars, wrapGAppsHook3, copyDesktopItems, makeDesktopItem, installFonts, setter_any }:
let extra = fetchzip { url = "file://$work/again.tar"; hash = "sha256-fa/99w43gaeNK4XTTHJvE8dCkg0fHYsAyZ6NzTDCK+s="; };
in stdenv.mkDerivation (finalAttrs: {
  pname = "windowed"; version = "4";
  src = fetchzip { url = "file://$work/tree.tar"; hash = "sha256-fa/99w43gaeNK4XTTHJvE8dCkg0fHYsAyZ6NzTDCK+s="; };
  patches = [
    (fetchpatch { url = "file://$work/far.patch"; hash = "sha256:$far"; excludes = [ "file" ]; })
    (replaceVars ./filled.patch { setter = setter_any; nothing = null; })
  ];
  nativeBuildInputs = [ wrapGAppsHook3 copyDesktopItems installFonts ];
  buildInputs = [ setter_any ];
  desktopItems = [ (makeDesktopItem {
    name = "windowed"; desktopName = "Windowed"; exec = "windowed %U"; icon = ./filled.patch; terminal = false;
    categories = [ "Utility" "Game" ]; actions.new = { name = "New one"; exec = "windowed --new"; };
  }) ];
  postPatch = "mkdir faces; echo x > faces/A.ttf; pushd faces; export SAID_BEFORE='two words'";
  postUnpack = "echo \$sourceRoot > /build/tmp/root";
  buildPhase = "true";
  installPhase = ''
    mkdir -p \$out/bin \$out/share/glib-2.0/schemas
    popd; echo "\$SAID_BEFORE" > \$out/said
    runHook preInstall
    cp run \$out/bin/windowed; cp file \$src/run \$out; cp /build/tmp/root \$out/root
    cat "\${extra}/a b/deep/eight" > \$out/eight
    echo mine > \$out/share/glib-2.0/schemas/mine.xml
    runHook postInstall
  '';
  preFixup = "gappsWrapperArgs+=(--set COLOUR blue)";
})
S
printf -- '--- a/file\n+++ b/file\n@@ -1 +1,2 @@\n inside\n+@setter@ @nothing@\n' > "$theirs/by-name/wi/windowed/filled.patch"
describe "'CONTAINS' WINDOWED; 'PACKAGE' WINDOWED 'FROM' WINDOWED; 'END'"
says "with a window"    0 "Built.     windowed-4"       "$cybrpk" switch yes
unit=$(echo "$root"/nix/store/*-windowed-4)
holds "a patch from elsewhere" "$unit/bin/.windowed-wrapped" "echo fetched"
if grep -q "left out" "$unit/file"; then cp "$unit/file" "$work/out"; fail "without what isn't wanted"; else pass; fi
holds "a name filled in" "$unit/file"                   "-setter-2 @nothing@"
holds "its source as it was" "$unit/run"                "echo ran"
holds "another source"  "$unit/eight"                   "12345678"
holds "beside its source" "$unit/root"                  "source"
holds "its settings"    "$unit/share/gsettings-schemas/windowed-4/glib-2.0/schemas/mine.xml" "mine"
holds "are found"       "$unit/bin/windowed"            "-windowed-4/share/gsettings-schemas/windowed-4"
says "what it is called" 0 "[Desktop Entry] Actions=new Categories=Utility;Game Exec=windowed %U Icon=/nix/store/" sh -c 'echo $(cat "$0")' "$unit/share/applications/windowed.desktop"
says "in nixpkgs' order" 0 "Name=Windowed Terminal=false Type=Application Version=1.5 [Desktop Action new] Exec=windowed --new Name=New one" sh -c 'echo $(cat "$0")' "$unit/share/applications/windowed.desktop"
holds "with a file of theirs" "$unit/share/applications/windowed.desktop" "/share/lent/sources-"
says "which is there"   0 "@setter@"                    sh -c 'cat "$0"/share/lent/sources-*/filled.patch' "$unit"
says "its fonts"        0 "A.ttf"                       ls "$unit/share/fonts/truetype"
holds "what was said before" "$unit/said"               "two words"
holds "and those of others" "$unit/bin/windowed"        "-setter-2/share/gsettings-schemas/setter-2"
holds "a way to keep them" "$unit/bin/windowed"         "-setter-2/lib/gio/modules"
holds "what it says itself" "$unit/bin/windowed"        "export COLOUR=blue"
describe "'CONTAINS' WINDOWED; 'PACKAGE' WINDOWED 'FROM' WINDOWED; 'BUILD' \"cp \$SOURCE_1 \$OUT\"; 'END'"
says "steps of its own" 0 "Passed over. nixpkgs' own patches for windowed" "$cybrpk" switch yes
# A program in Python. It says that it wants another version of one library, and that it can do without another.
mkdir -p "$theirs/by-name/sn/snake" "$work/tree/snake-3" "$theirs/development/python-modules/coil"
printf '[project]\nname = "snake"\nversion = "3"\ndependencies = [ "teller==1", "absent" ]\n' > "$work/tree/snake-3/pyproject.toml"
printf 'import os, sys, teller\ndef main(): print(teller.tell(), sys.argv[0], sys.argv[1:], os.environ.get("COLOUR"))\n' > "$work/tree/snake-3/snake.py"
printf '#!/usr/bin/env python3\n"""What it does,\nin two lines"""\nfrom __future__ import annotations\nimport teller\nprint("other", teller.tell())\n' > "$work/tree/snake-3/other"
tar -C "$work/tree" -cf "$work/snake.tar" snake-3; snake_sum=$(sha256sum < "$work/snake.tar" | cut -c1-64)
cat > "$theirs/by-name/sn/snake/package.nix" <<S
{ lib, python3Packages, python3, fetchurl }:
python3Packages.buildPythonApplication {
  pname = "snake"; version = "3"; pyproject = true;
  src = fetchurl { url = "file://$work/snake.tar"; sha256 = "$snake_sum"; };
  dependencies = [ python3Packages.teller ];
  pythonRelaxDeps = [ "teller" ];
  pythonRemoveDeps = [ "absent" ];
  makeWrapperArgs = [ "--set" "COLOUR" "green" ];
  pythonImportsCheck = [ "snake" ];
  postInstall = "install -Dm755 other \$out/bin/other; echo \${python3.withPackages (ps: [ ps.teller ])}/bin/python3 > \$out/with; echo \${python3.sitePackages} > \$out/where";
}
S
describe "'CONTAINS' SNAKE; 'PACKAGE' SNAKE 'FROM' SNAKE; 'END'"
says "a program in Python" 0 "Built.     snake-3"       "$cybrpk" switch yes
says "it runs"          0 "-snake-3/bin/snake ['one'] green" "$cybrpk" try snake one
says "and its other one" 0 "other teller found"         "$cybrpk" try other
unit=$(echo "$root"/nix/store/*-snake-3)
says "a Python with libraries" 0 "teller found"         "$cybrpk" shell -- sh -c "\$(cat /nix/store/*-snake-3/with) -c 'import teller; print(teller.tell())'"
holds "where they are"  "$unit/where"                   "/site-packages"
# One of the libraries that is a program as well: its recipe is with those, and asks for things by their own names.
printf '{ buildPythonPackage, fetchurl, teller, pythonOlder }:\nbuildPythonPackage {\n  pname = "snake"; version = "3"; pyproject = !(pythonOlder "3.10");\n  src = fetchurl { url = "file://%s/snake.tar"; sha256 = "%s"; };\n  dependencies = [ teller ];\n}\n' "$work" "$snake_sum" > "$theirs/development/python-modules/coil/default.nix"
printf 'self: super: with self; {\n  coil = callPackage ../development/python-modules/coil { };\n  teller = callPackage ../development/python-modules/teller { };\n}\n' > "$theirs/top-level/python-packages.nix"
echo '{ python3Packages }: with python3Packages; toPythonApplication coil' > "$theirs/by-name/sn/snake/package.nix"
rm -f "$lock"; describe "'CONTAINS' TWO;"
says "one of the libraries" 1 "Its libraries: absent isn't there" "$cybrpk" build snake
says "and all that is wrong" 0 "Its libraries: teller is 2, and it wants ==1" cat "$root/logs/snake"
# Sources that take more than a download: from git, with another project inside, and changed after that. What
# nixpkgs would say of each is worked out here by the archive that cache.py makes, and not by cybrpk.
sum_of() { python3 - "$1" "$cache_py" <<'PY'
import base64, hashlib, os, re, struct, sys
words = open(sys.argv[2]).read()
exec(words[words.index("def word("):words.index("def store_name(")])
def look(p):
    if os.path.islink(p): return ("link", os.readlink(p))
    if os.path.isdir(p): return {n: look(p + "/" + n) for n in os.listdir(p) if n != ".git"}
    return ("file", open(p, "rb").read(), bool(os.stat(p).st_mode & 0o100))
print("sha256-" + base64.b64encode(hashlib.sha256(word("nix-archive-1") + nar(look(sys.argv[1]))).digest()).decode())
PY
}
cache_py=tests/cache.py
mkdir -p "$work/git/inner" "$work/git/outer" "$theirs/by-name/tw/twined" "$work/flat"
quietly() { git -c user.name=x -c user.email=x@x -c protocol.file.allow=always -c init.defaultBranch=main "$@" > /dev/null 2>&1; }
if command -v git > /dev/null; then
    ( cd "$work/git/inner" && echo inner > inside && quietly init && quietly add . && quietly commit -m one
      cd ../outer && printf 'made of @WHAT@\n' > outside && quietly init && quietly submodule add "file://$work/git/inner" part && quietly add . && quietly commit -m one && quietly tag v1 )
    whole=$(sum_of "$work/git/outer")
    cp -r "$work/git/outer" "$work/git/changed"; echo "made of 100% & more" > "$work/git/changed/outside"; git -C "$work/git/outer" rev-parse HEAD > "$work/git/changed/COMMIT"; altered=$(sum_of "$work/git/changed")
    echo loose > "$work/flat/loose"; echo more > "$work/flat/more"; tar -C "$work/flat" -cf "$work/flat.tar" loose more
    cat > "$theirs/by-name/tw/twined/package.nix" <<S
{ stdenv, fetchgit, fetchzip }:
let changed = fetchgit {
      url = "file://$work/git/outer"; rev = "$(git -C "$work/git/outer" rev-parse HEAD)"; leaveDotGit = true; hash = "$altered";
      postFetch = ''
        cd \$out
        git rev-parse HEAD > COMMIT
        substituteInPlace outside --replace-fail "@WHAT@" "100% & more"
        find . -name .git -print0 | xargs -0 rm -rf
      '';
    };
    flat = fetchzip { url = "file://$work/flat.tar"; stripRoot = false; hash = "$(sum_of "$work/flat")"; };
in stdenv.mkDerivation {
  pname = "twined"; version = "1";
  src = fetchgit { url = "file://$work/git/outer"; tag = "v1"; hash = "$whole"; };
  installPhase = "mkdir \$out; cat outside part/inside > \$out/both; cat \${changed}/COMMIT \${changed}/outside > \$out/changed; cat \${flat}/loose > \$out/loose";
}
S
    describe "'CONTAINS' TWINED; 'PACKAGE' TWINED 'FROM' TWINED; 'END'"
    says "from git"     0 "Built.     twined-1"         "$cybrpk" switch yes
    unit=$(echo "$root"/nix/store/*-twined-1)
    says "with what is inside" 0 "made of @WHAT@ inner" sh -c 'echo $(cat "$0")' "$unit/both"
    holds "changed after that" "$unit/changed"          "made of 100% & more"
    holds "with what git knew" "$unit/changed"          "$(git -C "$work/git/outer" rev-parse HEAD)"
    holds "an archive of loose files" "$unit/loose"     "loose"
    says "it is kept"   0 "already matches"             "$cybrpk" switch
    sed -i "s/tag = \"v1\"; hash = \"[^\"]*/tag = \"v1\"; hash = \"$(sum_of "$work/git/inner" | sed 's/[&/]/\\&/g')/" "$theirs/by-name/tw/twined/package.nix"; rm -f "$lock"
    says "another commit" 1 "What it holds isn't what nixpkgs had" "$cybrpk" switch yes
else echo "Passed over: sources from git, as it isn't here"
fi
# Several sources beside each other, one with a longer checksum, and then none at all.
cat > "$theirs/by-name/tw/twined/package.nix" <<S
{ stdenv, fetchurl, fetchzip }:
stdenv.mkDerivation {
  pname = "twined"; version = "2";
  srcs = [
    (fetchurl { url = "file://$work/snake.tar"; hash = "sha512-$(openssl dgst -sha512 -binary "$work/snake.tar" | openssl base64 -A)"; })
    (fetchzip { name = "tree"; url = "file://$work/tree.tar"; hash = "sha256-fa/99w43gaeNK4XTTHJvE8dCkg0fHYsAyZ6NzTDCK+s="; })
  ];
  sourceRoot = "snake-3";
  installPhase = "mkdir \$out; cat ../tree/file snake.py > \$out/both; for i in \$srcs; do stripHash \$i; done > \$out/names";
}
S
rm -f "$lock"; describe "'CONTAINS' TWINED; 'PACKAGE' TWINED 'FROM' TWINED; 'END'"
says "several sources"  0 "Built.     twined-2"         "$cybrpk" switch yes
says "beside each other" 0 "inside import os, sys, teller" sh -c 'echo $(cat "$0")' "$root"/nix/store/*-twined-2/both
says "and by name"      0 "snake.tar"                   sh -c 'echo $(cat "$0")' "$root"/nix/store/*-twined-2/names
sed -i 's/sourceRoot = .*/sourceRoot = "."; unpackCmd = "echo unpacked > \$(stripHash \$curSrc).got";/; s/version = "2"/version = "2.1"/; s/cat ...tree.file snake.py/echo *.got tree/; /fetchzip {/d' "$theirs/by-name/tw/twined/package.nix"
sed -i '/fetchurl {/p' "$theirs/by-name/tw/twined/package.nix"; rm -f "$lock"
says "unpacked its own way" 0 "Built.     twined-2.1"   "$cybrpk" switch yes
holds "each of them"    "$(echo "$root"/nix/store/*-twined-2.1)/both" "snake.tar.got"
echo '{ stdenv }: stdenv.mkDerivation { pname = "twined"; version = "3"; dontUnpack = true; installPhase = "mkdir $out; echo by itself > $out/said"; }' > "$theirs/by-name/tw/twined/package.nix"
rm -f "$lock"
says "no source"        0 "Built.     twined-3"         "$cybrpk" switch yes
holds "it is made"      "$(echo "$root"/nix/store/*-twined-3)/said" "by itself"
describe "'CONTAINS' NEWER; 'PACKAGE' NEWER 'FROM' MISSING; 'END'"
says "from nothing"     1 "missing isn't a 'PACKAGE' here, and nixpkgs has no recipe called that" "$cybrpk" switch yes
# Ways of doing a step that few recipes have.
mkdir -p "$work/rare/part"; echo 'echo "$@" > said' > "$work/rare/configure"; echo ours > "$work/rare/part/file"; tar -C "$work" -cf "$work/rare.tar" rare
printf -- '--- a/part/file\n+++ b/part/file\n@@ -1 +1 @@\n-ours\n+theirs\n' > "$theirs/by-name/tw/twined/one.patch"
cat > "$theirs/by-name/tw/twined/package.nix" <<S
{ stdenv, fetchurl }:
let all = stdenv.mkDerivation { name = "all-of-it"; ownFile = ./one.patch; src = fetchurl { url = "file://$work/rare.tar"; hash = "sha256-$(openssl dgst -sha256 -binary "$work/rare.tar" | openssl base64 -A)"; }; buildCommand = "mkdir \$out; ls -A > \$out/there; cp \$ownFile \$out/src"; };
in stdenv.mkDerivation {
  pname = "twined"; version = "4";
  src = fetchurl { url = "file://$work/rare.tar"; hash = "sha256-$(openssl dgst -sha256 -binary "$work/rare.tar" | openssl base64 -A)"; };
  preUnpack = "echo first > before"; unpackCmd = "tar -xf \$curSrc; mv rare other";
  sourceRoot = "other";
  cargoPatches = [ ./one.patch ];
  prefixKey = "PREFIX="; configureFlags = [ "--more" ];
  dontBuild = true;
  installPhase = "mkdir \$out; cat said part/file ../before \${all}/src > \$out/all; cat \${all}/there > \$out/there";
}
S
rm -f "$lock"; describe "'CONTAINS' TWINED; 'PACKAGE' TWINED 'FROM' TWINED; 'END'"
says "rare ways"        0 "Built.     twined-4"         "$cybrpk" switch yes
unit=$(echo "$root"/nix/store/*-twined-4)
says "each as it says"  0 "PREFIX=$(echo "$unit" | sed "s|^$root||") --more theirs first --- a/part/file" sh -c 'echo $(cat "$0")' "$unit/all"
says "nothing but that" 0 "none"                        sh -c 'test -s "$0" || echo none' "$unit/there"
sed -i 's/dontBuild = true;/mitmCache = "x";/' "$theirs/by-name/tw/twined/package.nix"; rm -f "$lock"
says "one that isn't known" 1 "mitmCache depends on a way of building that isn't known here" "$cybrpk" switch yes
# Something that is made with a network, and has a checksum of all that comes of it.
mkdir "$work/brought"; echo "from far away" > "$work/brought/thing"
cat > "$theirs/by-name/tw/twined/package.nix" <<S
{ stdenv }:
let brought = stdenv.mkDerivation {
      name = "brought"; dontUnpack = true; buildPhase = "test -e /etc/hosts"; installPhase = "mkdir \$out; echo from far away > \$out/thing";
      outputHashMode = "recursive"; outputHash = "$(sum_of "$work/brought")";
    };
in stdenv.mkDerivation { pname = "twined"; version = "5"; dontUnpack = true; installPhase = "grep localhost /etc/hosts; cp -r \${brought} \$out"; }
S
rm -f "$lock"
says "with a network"   0 "Built.     twined-5"         "$cybrpk" switch yes
holds "what it brought" "$(echo "$root"/nix/store/*-twined-5)/thing" "from far away"
sed -i 's/from far away/from elsewhere/' "$theirs/by-name/tw/twined/package.nix"; rm -f "$lock"
says "something else"   1 "What was fetched for it isn't what nixpkgs had" "$cybrpk" switch yes
# Small things that recipes make in passing: a changed source, a script, a command, and several of those in one by links.
cat > "$theirs/by-name/tw/twined/package.nix" <<S
{ lib, stdenv, fetchurl, applyPatches, writeShellScriptBin, writeText, runCommand, symlinkJoin, pkgs }:
let src = fetchurl { url = "file://$work/rare.tar"; hash = "sha256-$(openssl dgst -sha256 -binary "$work/rare.tar" | openssl base64 -A)"; };
    greets = writeShellScriptBin "greets" ''
      echo "it's \$1, not \\ or ''\${2}"
    '';
    counted = pkgs.runCommand "counted" { much = 3; } "mkdir \$out; echo \$much > \$out/much";
    built = stdenv.mkDerivation {
      pname = "built"; version = "1";
      src = applyPatches { inherit src; patches = [ ./one.patch ]; };
      installPhase = "mkdir \$out; cp part/file \$out/changed; cp \${writeText "words" (builtins.toJSON { b = [ 1 "two" ]; a = null; })} \$out/json; echo \${lib.makeSearchPath "x" [ counted greets ]} > \$out/places";
    };
in symlinkJoin { name = "twined-6.5"; paths = [ greets counted built ]; postBuild = "echo after > \$out/last"; }
S
rm -f "$lock"
says "small things"     0 "Built.     twined-6.5"       "$cybrpk" switch yes
unit=$(echo "$root"/nix/store/*-twined-6.5)
says "a script"         0 "it's one, not \\ or two"     bash "$(echo "$root"/nix/store/*-twined.greets-0)/bin/greets" one two
says "all in one place" 0 "bin changed json last much places" sh -c 'echo $(ls "$0")' "$unit"
says "a changed source" 0 "theirs"                      cat "$(echo "$root"/nix/store/*-twined.built-1)/changed"
says "words for others" 0 '{"a":null,"b":[1,"two"]}'    cat "$(echo "$root"/nix/store/*-twined.built-1)/json"
says "places in a row"  0 "-twined.greets-0/x"        cat "$(echo "$root"/nix/store/*-twined.built-1)/places"
# A program that comes ready made, for a system that has everything in the usual places. One library that it wants
# is in a unit, one comes along with it, and one is nowhere.
if command -v patchelf cc > /dev/null; then
    mkdir -p "$work/ready/own"
    echo 'int say(void); int own(void); int gone(void); int main(void) { return say() + own() + gone(); }' > "$work/ready.c"
    for i in say own gone; do echo "int $i(void) { return 1; }" > "$work/$i.c"; cc -shared -nostdlib -Wl,-soname,lib$i.so.1 -o "$work/ready/own/lib$i.so" "$work/$i.c"; done
    cc -o "$work/ready/ready" "$work/ready.c" -L"$work/ready/own" -lsay -lown -lgone
    mv "$work/ready/own/libown.so" "$work/ready/own/libown.so.1"; mv "$work/ready/own/libsay.so" "$work/ready/own/libgone.so" "$work"
    echo "no program" > "$work/ready/own/words.so"; tar -C "$work" -cf "$work/ready.tar" ready
    ready() { cat > "$theirs/by-name/tw/twined/package.nix" <<S
{ lib, stdenv, fetchurl, autoPatchelfHook, sayer }:
stdenv.mkDerivation {
  pname = "twined"; version = "$1";
  src = fetchurl { url = "file://$work/ready.tar"; hash = "sha256-$(openssl dgst -sha256 -binary "$work/ready.tar" | openssl base64 -A)"; };
  nativeBuildInputs = [ autoPatchelfHook ]; buildInputs = [ sayer ]; dontBuild = true; $2
  runtimeDependencies = map lib.getLib [ sayer ]; appendRunpaths = [ "/a/place" ];
  installPhase = "mkdir -p \$out/bin; cp -r ready own \$out/bin";
}
S
        rm -f "$lock"; }
    ready 6 ""
    says "a library that isn't there" 1 "libgone.so.1 isn't anywhere" "$cybrpk" switch yes
    ready 7 'autoPatchelfIgnoreMissingDeps = [ "libg*" ];'
    says "ready made"   0 "Built.     twined-7"         "$cybrpk" switch yes
    unit=$(echo "$root"/nix/store/*-twined-7) sayer=$(echo "$root"/nix/store/*-sayer-1.0)
    says "its loader"   0 "$(echo "$root"/nix/store/*-glibc-2.42* | tr ' ' '\n' | while read -r u; do [ ! -e "$u/lib/ld.so" ] || echo "${u#"$root"}/lib/ld.so"; done)" patchelf --print-interpreter "$unit/bin/ready"
    says "its libraries" 0 "${sayer#"$root"}/lib:${unit#"$root"}/bin/own:/a/place" patchelf --print-rpath "$unit/bin/ready"
    says "and theirs"   0 "/a/place"                    patchelf --print-rpath "$unit/bin/own/libown.so.1"
else echo "Passed over: programs that come ready made, which takes patchelf and cc"
fi
# Libraries that Rust and Go look for by themselves. This stands in for the network: it
# reads the orders that curl would, and has only what is in the folder.
mkdir -p "$work/net" "$work/pbin" "$work/pack/tiny-1.0.0+x" "$at/rusty" "$at/goes"
cat > "$work/pbin/curl" <<'S'
#!/bin/bash
[[ " $* " = *" --config "* ]] || exec "$REAL_CURL" "$@"
while read -r word _ value; do
    value=${value%\"}; value=${value#\"}
    if [ "$word" = url ]; then from=$NET/${value##*/}; echo "$value" >> "$NET/asked"; else cp "$from" "$value" || exit 22; fi
done < "${!#}"
S
chmod +x "$work/pbin/curl"; REAL_CURL=$(command -v curl); export REAL_CURL NET="$work/net"
wanted() { env PATH="$work/pbin:$PATH" "$cybrpk" "$@"; }
echo "tiny" > "$work/pack/tiny-1.0.0+x/lib.rs"; tar -C "$work/pack" -czf "$work/net/tiny-1.0.0%2Bx.crate" tiny-1.0.0+x
crate=$(sha256sum < "$work/net/tiny-1.0.0%2Bx.crate" | cut -c1-64)
index=registry+https://github.com/rust-lang/crates.io-index
# crate SOURCE SUM: what the program is made of
crate() { printf 'version = 3\n\n[[package]]\nname = "rusty"\nversion = "1.0.0"\ndependencies = [\n "tiny",\n]\n\n[[package]]\nname = "tiny"\nversion = "1.0.0+x"\nsource = "%s"\nchecksum = "%s"\n' "$1" "$2" > "$at/rusty/Cargo.lock"; }
rusty="'CONTAINS' RUSTY; 'PACKAGE' RUSTY; 'VERSION' \"1\"; 'SOURCE' \"rusty\"; 'BUILD' \"cp -r /build/vendor/* \$CARGO_HOME/config.toml \$OUT\"; 'END'"
describe "$rusty"
crate "$index" "$(echo x | sha256sum | cut -c1-64)"
says "a crate that isn't it" 1 "Its library tiny-1.0.0+x. Checksum. False" wanted switch yes
crate "$index" "$crate"
says "a crate"          0 "Fetching.  1 file of its"    wanted switch yes
unit=$(echo "$root"/nix/store/*-rusty-1)
holds "it is there"     "$unit/tiny-1.0.0+x/lib.rs"     "tiny"
holds "with its checksum" "$unit/tiny-1.0.0+x/.cargo-checksum.json" "\"package\":\"$crate\""
holds "cargo is told"   "$unit/config.toml"             'directory = "/build/vendor"'
holds "where it came from" "$work/net/asked"            "https://static.crates.io/crates/tiny/tiny-1.0.0%2Bx.crate"
printf '[[package]]\nname = "tiny"\nversion = "1.0.0+x"\nsource = "%s"\n\n[metadata]\n"checksum tiny 1.0.0+x (%s)" = "%s"\n' $index $index "$crate" > "$at/rusty/Cargo.lock"
says "an old list, and nothing to fetch" 0 "Built.     rusty-1" "$cybrpk" switch yes
mkdir "$at/rusty/deep"; mv "$at/rusty/Cargo.lock" "$at/rusty/deep"
sed -i "s/'BUILD'/'WITH' \"FOLDER=deep\"; 'BUILD' \"pwd > \$OUT\/where\",/" "$CYBRPK_SYSTEM"
says "in a folder"      0 "Built.     rusty-1"          "$cybrpk" switch yes
holds "it began there"  "$(echo "$root"/nix/store/*-rusty-1 | tr ' ' '\n' | while read -r u; do [ ! -e "$u/where" ] || echo "$u"; done)/where" "/deep"
mv "$at/rusty/deep/Cargo.lock" "$at/rusty"; describe "$rusty"
# From git, at one commit and with another project inside. This stands in for the network again.
crate "git+https://example.org/tiny#1" ""
says "a crate from no commit" 1 "comes from a project that can't be fetched here" wanted switch yes
if command -v git > /dev/null; then
    cat > "$work/pbin/git" <<'S'
#!/bin/bash
export GIT_ALLOW_PROTOCOL=file GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0="url.file://$NET/git/.insteadOf" GIT_CONFIG_VALUE_0=https://example.org/
exec "$REAL_GIT" "$@"
S
    chmod +x "$work/pbin/git"; REAL_GIT=$(command -v git); export REAL_GIT
    ( mkdir -p "$work/net/git/tiny" "$work/net/git/small"
      cd "$work/net/git/small" && echo small > file && quietly init && quietly add . && quietly commit -m one
      cd ../tiny && echo tiny > lib.rs && quietly init && quietly submodule add "file://$work/net/git/small" part && quietly config -f .gitmodules submodule.part.url ../small && quietly add . && quietly commit -m one
      echo later > lib.rs && quietly add . && quietly commit -m two )
    tiny=$(git -C "$work/net/git/tiny" rev-parse HEAD~1) small=$(git -C "$work/net/git/small" rev-parse HEAD)
    describe "'CONTAINS' RUSTY; 'PACKAGE' RUSTY; 'VERSION' \"2\"; 'SOURCE' \"rusty\"; 'NEEDS' CARGO; 'BUILD' \"cp -r /build/projects /build/gitconfig /build/tmp/asked \$OUT\"; 'END'"
    crate "git+https://example.org/tiny?branch=main#$tiny" ""
    says "a crate from git" 0 "https://example.org/tiny, with git" wanted switch yes
    unit=$(echo "$root"/nix/store/*-rusty-2)
    says "at that commit" 0 "tiny"                  git -c safe.directory='*' -C "$unit/projects/1" show "$tiny:lib.rs"
    says "and what is inside it" 0 "small"          git -c safe.directory='*' -C "$unit/projects/2" show "$small:file"
    says "and nothing before or after" 0 "1"        git -c safe.directory='*' -C "$unit/projects/1" rev-list --count --all --reflog "$tiny"
    says "git is led there" 0 "insteadOf = https://example.org/small" cat "$unit/gitconfig"
    says "cargo fetches them" 0 "cargo fetch --locked, true" cat "$unit/asked"
    says "and git lets it" 0 "git -C there fetch --update-shallow --force here" cat "$unit/asked"
    crate "git+https://example.org/tiny?branch=main#$(echo "$tiny" | tr 0-9a-f 1-9a-f0)" ""
    says "a commit that isn't there" 1 "https://example.org/tiny hasn't got the commit" wanted switch yes
    rm "$work/pbin/git"; describe "$rusty"
else echo "Passed over: crates from git, as it isn't here"
fi
crate "registry+https://example.org/index" "$crate"
says "from elsewhere"   1 "comes from somewhere else than crates.io" wanted switch yes
crate "$index" "../../x"
says "a spoiled list"   1 "Its Cargo.lock is damaged"   wanted switch yes
# Libraries for .NET, some that the program names and some that come with .NET itself. Each is a zip.
if command -v python3 > /dev/null && busybox --list 2> /dev/null | grep -qx unzip; then
    net="$theirs/development/compilers/dotnet/10.0"; mkdir -p "$net" "$theirs/by-name/ne/netted" "$work/netted"; echo "<Project />" > "$work/netted/Netted.csproj"; echo old > "$work/netted/NuGet.Config"; tar -C "$work" -cf "$work/netted.tar" netted
    nupkg() { python3 -c 'import sys, zipfile
z = zipfile.ZipFile(sys.argv[1], "w")
for n in sys.argv[2:]: z.writestr(n, "inside")' "$work/net/$1.nupkg" "$2" lib/net10.0/it.dll .signature.p7s tools/tool; echo "sha256-$(openssl dgst -sha256 -binary "$work/net/$1.nupkg" | openssl base64 -A)"; }
    ours=$(nupkg some.library.1.2.0-beta Some.Library.nuspec) comes=$(nupkg it.comes.10.0.0 It.Comes.nuspec) large=$(nupkg microsoft.dotnet.ilcompiler.10.0.0 M.nuspec)
    cat > "$net/releases.nix" <<S
{ buildAspNetCore, buildNetRuntime, buildNetSdk, fetchNupkg }:
let
  commonPackages = [ (fetchNupkg { pname = "It.Comes"; version = "10.0.0"; hash = "$comes"; }) ];
  hostPackages = { linux-x64 = [ (fetchNupkg { pname = "Microsoft.DotNet.ILCompiler"; version = "10.0.0"; hash = "$large"; }) ]; linux-arm = [ (throw "no") ]; };
in rec { sdk_10_0_1xx = buildNetSdk { version = "10.0.100"; inherit commonPackages hostPackages; targetPackages = { linux-x64 = [ ]; }; }; sdk_10_0 = sdk_10_0_1xx; }
S
    cat > "$theirs/by-name/ne/netted/package.nix" <<S
{ buildDotnetModule, fetchurl, dotnetCorePackages }:
buildDotnetModule {
  pname = "netted"; version = "2.1-rc3";
  src = fetchurl { url = "file://$work/netted.tar"; hash = "sha256-$(openssl dgst -sha256 -binary "$work/netted.tar" | openssl base64 -A)"; };
  projectFile = "Netted.csproj"; nugetDeps = ./deps.json; dotnet-sdk = dotnetCorePackages.sdk_10_0; dotnetFlags = [ "-p:Its=own" ]; dotnetInstallFlags = "-f net10.0";
}
S
    echo "[ { \"pname\": \"Some.Library\", \"version\": \"1.2.0-Beta\", \"hash\": \"sha256-$(echo x | openssl dgst -sha256 -binary | openssl base64 -A)\" } ]" > "$theirs/by-name/ne/netted/deps.json"
    rm -f "$lock"; describe "'CONTAINS' NETTED; 'PACKAGE' NETTED 'FROM' NETTED; 'END'"
    says "not that library" 1 "Its library some.library. Checksum. False" wanted switch yes
    sed -i "s|\"hash\": \"[^\"]*|\"hash\": \"$ours|" "$theirs/by-name/ne/netted/deps.json"; rm -f "$lock"
    says ".NET"         0 "Built.     netted-2.1-rc3"   wanted switch yes
    unit=$(echo "$root"/nix/store/*-netted-2.1-rc3)
    holds "restored"    "$unit/lib/netted/asked"        "restore Netted.csproj -p:ContinuousIntegrationBuild=true -p:Deterministic=true -p:NuGetAudit=false --runtime linux-x64 -p:SelfContained=false -p:Its=own"
    holds "its version in numbers" "$unit/lib/netted/asked" "-p:Version=2.1.3.0"
    holds "published"   "$unit/lib/netted/asked"        "-p:Its=own -f net10.0 --no-self-contained -p:PublishTrimmed=false -p:UseAppHost=true"
    holds "only from here" "$unit/lib/netted/config"    'packageSources><clear /><add key="here" value="/build/tmp/nuget/source" /></packageSources'
    says "its libraries" 0 "it.comes: 10.0.0 /build/tmp/nuget/fallback/some.library: 1.2.0-beta" sh -c 'echo $(cat "$0")' "$unit/lib/netted/libraries"
    if grep -q ilcompiler "$unit/lib/netted/libraries"; then cp "$unit/lib/netted/libraries" "$work/out"; fail "nothing large for nothing"; else pass; fi
    says "it is one program" 0 "Netted"                 sh -c 'echo $(ls "$0")' "$unit/bin"
    holds "that knows its .NET" "$unit/bin/Netted"      "-dotnet-runtime-wrapped-10.0.0/share/dotnet"
    wanted build netted > /dev/null
    says "by another name" 0 "-dotnet-runtime-wrapped-10.0.0/share/dotnet" "$cybrpk" try netted
else echo "Passed over: programs for .NET, which takes python3 and busybox's unzip"
fi
# A program made with Maven: that is let fetch what it wants, once, and all of it is proved.
mkdir -p "$theirs/by-name/ma/mavened" "$work/repo/.m2"; echo library > "$work/repo/.m2/fetched"
mavened() { cat > "$theirs/by-name/ma/mavened/package.nix" <<S
{ maven, fetchurl }:
maven.buildMavenPackage (finalAttrs: {
  pname = "mavened"; version = "1";
  src = fetchurl { url = "file://$work/rare.tar"; hash = "sha256-$(openssl dgst -sha256 -binary "$work/rare.tar" | openssl base64 -A)"; };
  mvnHash = "$1"; mvnParameters = "-Dits=own"; doCheck = false; installPhase = "cp target/made \$out";
})
S
    rm -f "$lock"; }
describe "'CONTAINS' MAVENED; 'PACKAGE' MAVENED 'FROM' MAVENED; 'END'"
mavened "$(sum_of "$work/flat")"
says "Maven, and not what it was" 1 "What was fetched for it isn't what nixpkgs had" "$cybrpk" switch yes
mavened "$(sum_of "$work/repo")"
says "Maven"            0 "Built.     mavened-1"        "$cybrpk" switch yes
says "from what it fetched" 0 "-nsu -Dmaven.repo.local=/build/source/rare/.m2 -DskipTests -Dits=own library" sh -c 'echo $(cat "$0")' "$(ls -d "$root"/nix/store/*-mavened-1 | grep -v deps)"
says "with its Java"    0 "-jdk_headless-21.0.1 package -o" cat "$(ls -d "$root"/nix/store/*-mavened-1 | grep -v deps)"
# An AppImage: taken out of its file, and started where it finds what it expects. The size of the program in front of it is in
# three numbers of its first 64 bytes.
mkdir -p "$theirs/by-name/im/imaged"
python3 -c 'import sys, struct
h = bytearray(64); h[:4] = b"\x7fELF"; h[8:11] = b"AI\x02"; h[40:48] = struct.pack("<Q", 5000); h[58:60] = struct.pack("<H", 64); h[60:62] = struct.pack("<H", 3)
open(sys.argv[1], "wb").write(bytes(h) + b"the rest")' "$work/it.AppImage"
cat > "$theirs/by-name/im/imaged/package.nix" <<S
{ appimageTools, fetchurl, makeWrapper }:
appimageTools.wrapType2 (finalAttrs: {
  pname = "imaged"; version = "4";
  src = fetchurl { url = "file://$work/it.AppImage"; hash = "sha256-$(openssl dgst -sha256 -binary "$work/it.AppImage" | openssl base64 -A)"; };
  extraPkgs = pkgs: [ pkgs.sayer ]; extraBwrapArgs = [ "--its own" ];
  extraInstallCommands = "mkdir -p \$out/share; cp \${finalAttrs.contents}/it.desktop \$out/share; substituteInPlace \$out/share/it.desktop --replace-fail AppRun imaged";
})
S
rm -f "$lock"; describe "'CONTAINS' IMAGED; 'PACKAGE' IMAGED 'FROM' IMAGED; 'END'"
says "an AppImage"      0 "Built.     imaged-4"         "$cybrpk" switch yes
inside=$(echo "$root"/nix/store/*-imaged.imaged-extracted-4) unit=$(echo "$root"/nix/store/*-imaged-4)
holds "taken out of its file" "$inside/AppRun"          "from 5192"
holds "called by its name" "$unit/share/it.desktop"     "Exec=imaged"
holds "it is what starts" "$unit/fhs/start"             "/AppRun \"\$@\""
says "libraries in the usual place" 0 "-sayer-1.0/lib/libsay.so.1" readlink "$unit/fhs/usr/lib64/libsay.so.1"
says "and where it looks" 0 "/usr/lib64"                readlink "$unit/fhs/lib"
says "shown to it"      0 "--symlink /usr/lib64 /lib "  "$cybrpk" try imaged word
says "with its own"     0 "--its own --die-with-parent" "$cybrpk" try imaged word
# A version by its beginning, and by what is said after it.
echo '{ stdenv, openjdk8, webkitgtk_4_1 }: stdenv.mkDerivation { pname = "twined"; version = "7.7"; dontUnpack = true; buildInputs = [ openjdk8 webkitgtk_4_1 ]; installPhase = "echo ${openjdk8} ${webkitgtk_4_1} > $out"; }' > "$theirs/by-name/tw/twined/package.nix"
rm -f "$lock"; describe "'CONTAINS' TWINED; 'PACKAGE' TWINED 'FROM' TWINED; 'END'"
says "8 isn't 81"       0 "Built.     twined-7.7"        "$cybrpk" switch yes
unit=$(echo "$root"/nix/store/*-twined-7.7)
holds "it is the older" "$unit"                         "-openjdk-8u5-b1"
holds "and the right sort" "$unit"                      "-webkitgtk-2.0+abi=4.1"
printf 'module\n' > "$work/net/v1.2.0.mod"; echo zip > "$work/net/v1.2.0.zip"
printf 'example.org/!Big/thing v1.2.0 h1:x=\n' > "$at/goes/go.sum"
describe "'CONTAINS' GOES; 'PACKAGE' GOES; 'VERSION' \"1\"; 'SOURCE' \"goes\"; 'BUILD' \"cp -r /build/modules/* \$OUT; echo \$GOPROXY > \$OUT/from\"; 'END'"
says "a spoiled go.sum" 1 "Its go.sum is damaged"       wanted switch yes
printf 'example.org/Big/thing v1.2.0 h1:x=\nexample.org/Big/thing v1.2.0/go.mod h1:y=\n' > "$at/goes/go.sum"
says "modules"          0 "Fetching.  2 files of its"   wanted switch yes
unit=$(echo "$root"/nix/store/*-goes-1)
holds "a module"        "$unit/example.org/!big/thing/@v/v1.2.0.zip" "zip"
holds "what it needs"   "$unit/example.org/!big/thing/@v/v1.2.0.mod" "module"
holds "its version"     "$unit/example.org/!big/thing/@v/v1.2.0.info" '{"Version":"v1.2.0"}'
holds "go is told"      "$unit/from"                    "file:///build/modules"
printf 'example.org/other v9.0.0 h1:x=\n' > "$at/goes/go.sum"
says "one that isn't there" 1 "Its libraries. Not all downloaded" wanted switch yes
# Libraries for JavaScript, one with each sort of checksum. What the folder of them comes to is worked out
# here once more, in another language.
mkdir -p "$work/scripted/deep" "$theirs/by-name/sc/scripted"
printf 'left' > "$work/net/left-1.0.0.tgz"; printf 'old' > "$work/net/old-2.0.0.tgz"
echo 'one' > "$work/scripted/index.js"; echo 'more' > "$work/scripted/deep/more.js"; echo '{ "name": "@some/scripted" }' > "$work/scripted/package.json"
ssri() { echo "$1-$(openssl dgst "-$1" -binary "$2" | openssl base64 -A)"; }
left=$(ssri sha512 "$work/net/left-1.0.0.tgz") old=$(ssri sha1 "$work/net/old-2.0.0.tgz")
cat > "$work/scripted/package-lock.json" <<S
{ "name": "scripted", "lockfileVersion": 3, "packages": {
  "": { "name": "scripted" }, "node_modules/here": { "resolved": "here", "link": true },
  "node_modules/left": { "version": "1.0.0", "resolved": "http://registry.npmjs.org/left/-/left-1.0.0.tgz", "integrity": "$left" },
  "node_modules/old": { "version": "2.0.0", "resolved": "https://registry.npmjs.org/old/-/old-2.0.0.tgz", "integrity": "$old" },
  "node_modules/left/node_modules/left": { "version": "1.0.0", "resolved": "http://registry.npmjs.org/left/-/left-1.0.0.tgz", "integrity": "$(ssri sha1 "$work/net/left-1.0.0.tgz")" } } }
S
printf '# yarn lockfile v1\n\n"left@^1", left@1.0.0:\n  version "1.0.0"\n  resolved "https://registry.yarnpkg.com/left/-/left-1.0.0.tgz#%s"\n  integrity %s\n\nold@2:\n  version "2.0.0"\n  resolved "https://example.org/a@b/old-2.0.0.tgz"\n  integrity %s\n' \
    "$(sha1sum < "$work/net/left-1.0.0.tgz" | cut -c1-40)" "$left" "$old" > "$work/scripted/yarn.lock"
python3 - "$work" "$left" "$old" <<'P'
import base64, hashlib, json, os, shutil, sys
work, left, old = sys.argv[1:]
def put(name, data):
    os.makedirs(os.path.dirname(name), exist_ok=True)
    open(name, "wb").write(data)
for url, file, sri in [("http://registry.npmjs.org/left/-/left-1.0.0.tgz", "left-1.0.0.tgz", left), ("https://registry.npmjs.org/old/-/old-2.0.0.tgz", "old-2.0.0.tgz", old)]:
    data, (sort, sum) = open(work + "/net/" + file, "rb").read(), sri.split("-", 1)
    at = lambda h: h[:2] + "/" + h[2:4] + "/" + h[4:]
    put(work + "/npm/_cacache/content-v2/" + sort + "/" + at(base64.b64decode(sum).hex()), data)
    key = "make-fetch-happen:request-cache:" + url
    note = json.dumps({"key": key, "integrity": sri, "time": 0, "size": len(data), "metadata": {"url": url, "options": {"compress": True}}}, separators=(",", ":"))
    put(work + "/npm/_cacache/index-v5/" + at(hashlib.sha256(key.encode()).hexdigest()), (hashlib.sha1(note.encode()).hexdigest() + "\t" + note).encode())
shutil.copy(work + "/scripted/package-lock.json", work + "/npm/package-lock.json")
put(work + "/yarn/left___left_1.0.0.tgz", open(work + "/net/left-1.0.0.tgz", "rb").read())
put(work + "/yarn/https___example.org_a_b_old_2.0.0.tgz", open(work + "/net/old-2.0.0.tgz", "rb").read())
shutil.copy(work + "/scripted/yarn.lock", work + "/yarn/yarn.lock")
P
tar -C "$work" -cf "$work/scripted.tar" scripted
cat > "$theirs/by-name/sc/scripted/package.nix" <<S
{ lib, buildNpmPackage, stdenv, fetchzip, fetchYarnDeps, yarnConfigHook, yarnBuildHook, nodejs, callPackage }:
let about = lib.importJSON ./about.json;
    src = fetchzip { url = "file://$work/scripted.tar"; hash = "$(sum_of "$work/scripted")"; };
    front = callPackage ./parts/front.nix { inherit src; word = about.word; };
    yarned = stdenv.mkDerivation (own: {
      name = "yarned-1"; inherit src;
      yarnOfflineCache = fetchYarnDeps { yarnLock = "\${own.src}/yarn.lock"; hash = "$(sum_of "$work/yarn")"; };
      nativeBuildInputs = [ yarnConfigHook yarnBuildHook nodejs ];
      installPhase = "cp -r node_modules \$out; cp /build/tmp/asked \$out/asked";
    });
in buildNpmPackage {
  pname = "scripted"; inherit (about) version; inherit src;
  npmDepsHash = "$(sum_of "$work/npm")";
  npmFlags = [ "--some-flag" ]; npmBuildScript = "make-it";
  ownWord = "of its own";
  postInstall = ''
    cp \${front}/word \$out/front; echo "\$ownWord" > \$out/own; ln -s \${yarned} \$out/yarned
  '';
}
S
mkdir "$theirs/by-name/sc/scripted/parts"
echo '{ "version": "4.2", "word": "from a file" }' > "$theirs/by-name/sc/scripted/about.json"
echo '{ stdenv, src, word }: stdenv.mkDerivation { pname = "front"; version = "0"; src = "${src}/deep"; nativeBuildInputs = [ ]; patches = [ ./front.patch ]; installPhase = "mkdir $out; { echo ${word}; ls; cat more.js; } > $out/word"; }' > "$theirs/by-name/sc/scripted/parts/front.nix"
printf -- '--- a/more.js\n+++ b/more.js\n@@ -1 +1 @@\n-more\n+less\n' > "$theirs/by-name/sc/scripted/parts/front.patch"
rm -f "$lock"; describe "'CONTAINS' SCRIPTED; 'PACKAGE' SCRIPTED 'FROM' SCRIPTED; 'END'"
says "JavaScript"       0 "Built.     scripted-4.2"     wanted switch yes
unit=$(echo "$root"/nix/store/*-scripted-4.2)
put="$unit/lib/node_modules/@some/scripted"
says "its libraries"    0 "leftold"                     sh -c 'cat "$0" | fold -w1 | sort | tr -d "\n" | grep -q defllot && echo leftold' "$put/node_modules/all"
holds "one checksum of each" "$put/node_modules/lock"   "\"node_modules/left/node_modules/left\":{\"integrity\":\"$left\""
holds "in order"        "$put/node_modules/asked"       "ci --ignore-scripts --some-flag"
holds "how it is built" "$put/node_modules/asked"       "run make-it --some-flag"
holds "what is in it"   "$put/deep/more.js"             "more"
holds "how it is run"   "$unit/bin/scripted"            "-nodejs-24.0.0/bin/node"
holds "a script among them" "$put/node_modules/tool"    "-nodejs-24.0.0/bin/node"
says "a part of it, by itself" 0 "from a file more.js less" sh -c 'echo $(cat "$0")' "$unit/front"
holds "a name of its own" "$unit/own"                   "of its own"
unit=$(echo "$root"/nix/store/*-scripted.yarned-1)
holds "and with yarn"   "$unit/asked"            "install --frozen-lockfile --force --production=false"
holds "where those are" "$unit/lock"                    'resolved "left___left_1.0.0.tgz#'
says "yarn's libraries" 0 "oldleft"                     cat "$unit/all"
rm "$root"/sources/npm/*; printf 'lift' > "$work/net/left-1.0.0.tgz"
sed -i 's/make-it/make-it-2/' "$theirs/by-name/sc/scripted/package.nix"; rm -f "$lock"
says "one that isn't it" 1 "One of its libraries isn't what it should be. Checksum. False" wanted switch yes
holds "fetched safely"  "$work/net/asked"               "https://registry.npmjs.org/left/-/left-1.0.0.tgz"
printf 'left' > "$work/net/left-1.0.0.tgz"
sed -i "s|npmDepsHash = \"[^\"]*|npmDepsHash = \"$(sum_of "$work/yarn")|" "$theirs/by-name/sc/scripted/package.nix"; rm -f "$lock"
says "not all of them"  1 "Its libraries from npm, all together. Checksum. False" wanted switch yes
unset CYBRPK_TOOLS REAL_CURL NET
else
    echo "Passed over: building packages (needs bash and busybox)"
fi

# Facts go to init as they are; the places of units are settled here.
{ echo "'USE' \"mondas/facts.l66\"; 'RULE' LOW := BATTERY_LEVEL < 5 * 4;"
  echo "'SYSTEM' TEST; 'SERVICE' A; 'RUN' \"/bin/x\", PLACE_OF(\"nss-cacert\") + \"/y\"; 'WHILE' LOW; 'END'"
  echo "'SERVICE' B; 'RUN' \"/bin/x\"; 'END' 'PROGRAM' P; 'FILE' \"f\" := \"at \" + PLACE_OF(\"nss-cacert\") + \"/z\"; 'END' 'END'"; } > "$CYBRPK_SYSTEM"
says "facts"            0 "Add.       rule LOW"         "$cybrpk" switch yes
says "a rule"           0 "BATTERY_LEVEL 20 <"          grep "rule LOW" "$root/current/facts"
says "when it runs"     0 "while a	LOW"                cat "$root/current/facts"
says "place in a file"  0 "at /nix/store/"              grep -E '^at /nix/store/[a-z0-9]{32}-nss-cacert-1/z$' "$root/current/config/p/f"
says "place in a word"  0 "-nss-cacert-1/y"             cat "$root/current/services"
says "it comes along"   0 "nss-cacert-1 service"        cat "$lock"
says "still the same"   0 "already matches"             "$cybrpk" switch
sed -i 's/5 \* 4/5 * 5/' "$CYBRPK_SYSTEM"
says "rule changed"     0 "Change.    rule LOW"         "$cybrpk" switch yes
sed -i "s/'SERVICE' B;/'WHEN' LOW 'RUN' \"hi\", BATTERY_LEVEL; 'SERVICE' B;/" "$CYBRPK_SYSTEM"
says "event needs a program" 1 "The system has no program called hi" "$cybrpk" switch yes
sed -i "s/'SERVICE' B;/'CONTAINS' HELLO; 'SERVICE' B;/" "$CYBRPK_SYSTEM"
says "an event"         0 "Add.       when 1"           "$cybrpk" switch yes
sed -i "s/'WHEN' LOW 'RUN' \"hi\", BATTERY_LEVEL; 'CONTAINS' HELLO;//" "$CYBRPK_SYSTEM"
sed -i "s/'WHILE' LOW;//" "$CYBRPK_SYSTEM"
says "no longer waits"  0 "Remove.    while a"          "$cybrpk" switch yes

# ---- A machine of its own ----

says "not for a machine" 1 "see MACHINE.ENABLE"         "$cybrpk" vm
# machine LINE...: write a system for one, with these as well
machine() { { echo "'USE' \"mondas/machine.l66\"; 'SYSTEM' TEST; MACHINE.ENABLE := 'TRUE'; MACHINE.HOST_NAME := \"telos\"; MACHINE.EVERYDAY := [];"
    echo "MACHINE.SHELL := \"busybox\"; MACHINE.TOOLS := [\"busybox\"];"; printf '%s\n' "$@"; echo "'END'"; } > "$CYBRPK_SYSTEM"; }
if grep -q busybox "$CYBRPK_ROOT/names"; then
machine "MACHINE.SHELL_PROGRAM := \"sh\"; 'CONTAINS' HELLO;"
says "machine"          0 "Add.       file mondas/machine" "$cybrpk" switch yes
# A kernel that isn't one, with modules pressed in every way there is.
modules="$work/modules"; mkdir -p "$modules/a"
for name in deep:zst middle:xz 9pnet_virtio:gz 9p:; do
    file=$modules/a/${name%:*}.ko; echo "in ${name%:*}" > "$file"
    case $name in *:zst) zstd -q --rm "$file";; *:xz) xz "$file";; *:gz) gzip "$file";; esac
done
printf '%s\n' "a/9p.ko: a/middle.ko.xz a/deep.ko.zst" "a/x9p.ko: a/9p.ko" "a/9pnet_virtio.ko.gz: a/deep.ko.zst" \
    "a/middle.ko.xz: a/deep.ko.zst" "a/deep.ko.zst:" > "$modules/modules.dep"
printf "a/%s.ko\n" virtio_pci virtio_net af_packet > "$modules/modules.builtin"; echo kernel > "$work/kernel"
export CYBRPK_KERNEL="$work/kernel" CYBRPK_MODULES="$modules"
mkdir "$work/bin"; printf '#!/bin/sh\nprintf "%%s\\n" "$@"\n' > "$work/bin/qemu-system-x86_64"; chmod +x "$work/bin/qemu-system-x86_64"
says "machine starts"   0 "mount_tag=nix,security_model=none,readonly=on" env PATH="$work/bin:$PATH" "$cybrpk" vm
if command -v cpio > /dev/null; then
    (mkdir "$work/open" && cd "$work/open" && cpio -i --quiet --no-absolute-filenames < "$root/work/archive") 2> /dev/null
    cat "$work/open/modules/order" "$work/open/modules/"[dm9]*.ko > "$work/out" 2>&1
    printf '%s\n' deep.ko 9pnet_virtio.ko middle.ko 9p.ko "in 9p" "in 9pnet_virtio" "in deep" "in middle" > "$work/want"
    if cmp -s "$work/out" "$work/want" && cmp -s ../init/init "$work/open/init"; then pass; else fail "the archive is right"; fi
fi
# A disk that starts a computer. It is looked into with other people's tools.
says "never a device"   1 "Is a device"                 "$cybrpk" image /dev/nothing
echo mine > "$work/mine.img"
says "nor over a file"  1 "Already there"               "$cybrpk" image "$work/mine.img"
PATH=$PATH:/usr/sbin:/sbin
if [ -e ../boot/start.efi ] && command -v mformat sfdisk mke2fs debugfs modinfo > /dev/null; then
    mkdir -p "$work/firmware/card"; echo 9 > "$work/firmware/card/a-9.bin"; echo 10 > "$work/firmware/card/a-10.bin"; echo x > "$work/firmware/regulatory.db"
    printf '#!/bin/sh\n[ "$5" != card ] || echo card/a-12.bin\n' > "$work/bin/modinfo"; chmod +x "$work/bin/modinfo"
    says "image"        0 "with 1 GiB free"             env PATH="$work/bin:$PATH" CYBRPK_ALSO=card CYBRPK_FIRMWARE="$work/firmware" \
        "$cybrpk" image "$work/m.img" 1
    start() { sfdisk -d "$work/m.img" | sed -n "s/.*img$1 : start= *\([0-9]*\),.*/\1/p"; }
    mtype -i "$work/m.img@@$(start 1)s" ::/mondas/line > "$work/line" 2>&1
    mcopy -n -i "$work/m.img@@$(start 1)s" ::/EFI/BOOT/BOOTX64.EFI ::/mondas/kernel ::/mondas/archive "$work/open/" > /dev/null 2>&1
    if cmp -s ../boot/start.efi "$work/open/BOOTX64.EFI" && cmp -s "$work/kernel" "$work/open/kernel"; then pass; else fail "what the firmware reads"; fi
    dd if="$work/m.img" of="$work/disk" bs=512 skip="$(start 2)" status=none
    if grep -q "mondas.disk=$(dumpe2fs -h "$work/disk" 2>/dev/null | sed -n 's/.*UUID: *//p') " "$work/line"; then pass; else fail "the kernel is told which disk"; fi
    if e2fsck -fn "$work/disk" > "$work/out" 2>&1; then pass; else fail "the disk is sound"; fi
    { debugfs -R "cat /current/number" "$work/disk"; debugfs -R "ls -p /kernel/firmware/card" "$work/disk"; } > "$work/out" 2>/dev/null
    if grep -q "^$(cat "$root/current/number")" "$work/out" && grep -q /a-10.bin/ "$work/out" && ! grep -q /a-9.bin/ "$work/out"
    then pass; else fail "what is on the disk"; fi
    rm "$work/m.img" "$work/disk"
fi
# An ISO. What the firmware reads is a file on it, which both of its lists say the place of.
if [ -e ../boot/start.efi ] && command -v mformat mksquashfs unsquashfs xorriso > /dev/null; then
    echo "a/card.ko:" >> "$modules/modules.dep"; echo 7 > "$work/firmware/card/b-7.bin"
    # This one is asked about files, many at a time, and not about a part by its name.
    printf '#!/bin/sh\ncase "$*" in *"/a/card.ko"*) echo card/b-9.bin;; esac\n' > "$work/bin/modinfo"
    says "an ISO"       0 "Done. Put it on"             env PATH="$work/bin:$PATH" CYBRPK_FIRMWARE="$work/firmware" "$cybrpk" iso "$work/m.iso"
    says "nor over an ISO" 1 "Already there"            "$cybrpk" iso "$work/m.iso"
    osirrox() { xorriso -osirrox on -indev "$work/m.iso" -extract "$1" "$2" > /dev/null 2>&1; }
    osirrox /mondas/first "$work/first"; osirrox /mondas/whole "$work/whole"
    disc=$(dd if="$work/m.iso" bs=1 skip=33342 count=36 status=none)
    if mtype -i "$work/first" ::/mondas/line | grep -q "mondas.disc=$disc "; then pass; else fail "the kernel is told which disc"; fi
    at=$(sfdisk -d "$work/m.iso" 2>/dev/null | sed -n 's/.*start= *\([0-9]*\),.*C12A7328.*/\1/p')
    if [ -n "$at" ] && dd if="$work/m.iso" bs=512 skip="$at" count=80 status=none | cmp -s -n 40960 - "$work/first"
    then pass; else fail "it can be a USB stick"; fi
    unsquashfs -lln "$work/whole" > "$work/out" 2>&1
    if grep -q "1000/100 .*/kernel/firmware/card/b-7.bin" "$work/out" && grep -q "/systems/$(cat "$root/current/number")/number" "$work/out"
    then pass; else fail "what is on the disc"; fi
    rm "$work/m.iso" "$work/first" "$work/whole"
fi
# Mondas's own kernel: a unit that a system has, or hasn't, and that goes back with it.
own="$work/own"; mkdir "$own"; cp -r "$modules" "$own/modules"; echo ours > "$own/kernel"; echo options > "$own/options"
cp "$CYBRPK_SYSTEM" "$work/without"; before=$(cat "$root/current/number")
sed -i "1s/^/'USE' \"mondas\/kernel.l66\"; /; s/MACHINE.HOST_NAME/KERNEL.ENABLE := 'TRUE'; MACHINE.HOST_NAME/" "$CYBRPK_SYSTEM"
export CYBRPK_OWN_KERNEL="$own"
says "own kernel not made" 1 "make kernel does that"    "$cybrpk" switch yes
echo 9.9-mondas > "$own/release"
says "own kernel"       0 "Add.       mondas-kernel-9.9-mondas" "$cybrpk" switch yes
says "starts with it"   0 "Kernel.    9.9-mondas"       env PATH="$work/bin:$PATH" "$cybrpk" vm
holds "and no other"    "$root$(cat "$root/current/config/mondas/kernel")/kernel" "ours"
says "goes back"        0 ""                            "$cybrpk" back "$before"
says "to the one before" 0 "borrowed from this computer" env PATH="$work/bin:$PATH" "$cybrpk" vm
cp "$work/without" "$CYBRPK_SYSTEM"; unset CYBRPK_OWN_KERNEL
echo > "$modules/modules.builtin"
says "kernel lacks a part" 1 "Has no virtio_pci"        "$cybrpk" vm
unset CYBRPK_KERNEL CYBRPK_MODULES
# With a real kernel, start it. CYBRPK_TEST_KERNEL and CYBRPK_TEST_MODULES say
# where one is.
if [ -n "$CYBRPK_TEST_KERNEL" ] && command -v qemu-system-x86_64 > /dev/null; then
    export CYBRPK_KERNEL="$CYBRPK_TEST_KERNEL" CYBRPK_MODULES="$CYBRPK_TEST_MODULES"
    says "a real start"     0 "Hello, world."           python3 tests/machine.py "$cybrpk" '@Host. *telos[^>]*> ' \
        'hello\r@> ' 'touch /nix/x\r@Read-only' 'sleep 50\r@sleep 50' '\x03@> ' 'exit\r@> ' \
        'mondas restart\r@Restarting[^$]*Operational[^>]*> ' 'cat /etc/os-release\r@ID=mondas' 'mondas off\r@Turning off'
    machine "MACHINE.SHELL_PROGRAM := \"sh\"; NETWORK.ENABLE := 'TRUE'; 'END' 'USE' \"mondas/network.l66\";" \
        "'PROCEDURE' MORE; 'BEGIN' 'SERVICE' TICK; 'RUN' \"sh\", \"-c\", \"echo tick; exec sleep 1000\"; 'END'" \
        "'SERVICE' BROKEN; 'RUN' \"sh\", \"-c\", \"exit 3\"; 'END'"
    sed -i "s/'SYSTEM' TEST;/'SYSTEM' TEST; MORE();/" "$CYBRPK_SYSTEM"; "$cybrpk" switch yes > /dev/null
    says "real services"    0 "Address. 10.0.2.15"      python3 tests/machine.py "$cybrpk" '@Services. *3[^>]*> ' \
        'sleep 9; mondas services\r@broken. *fault' 'mondas why network\r@doing what' 'mondas log network\r@Address. 10' \
        'mondas why broken\r@ended by itself, with 3' 'mondas stop tick\r@> ' 'mondas why tick\r@stopped by hand' \
        'mondas start tick\r@> ' 'mondas why tick\r@State. *running' 'mondas why x\r@Not a service' \
        'grep volun /proc/1/status; sleep 9; grep volun /proc/1/status\r@(voluntary_ctxt_switches:\s+\d+)[^>]*\1' \
        'mondas off\r@Turning off'
    # A pretend battery and plug, if the kernel has them: they make real news.
    if grep -q '/test_power.ko' "$CYBRPK_MODULES/modules.dep"; then
        machine "MACHINE.SHELL_PROGRAM := \"sh\"; NETWORK.ENABLE := 'TRUE'; 'END' 'USE' \"mondas/network.l66\"; 'USE' \"mondas/facts.l66\";" \
            "'FACT' QUIET : 'TRUTH'; 'RULE' SAVING := ON_BATTERY 'AND' BATTERY_LEVEL < 30;" \
            "'PROCEDURE' MORE; 'BEGIN' 'WHEN' SAVING 'RUN' \"echo\", \"saving at\", BATTERY_LEVEL; 'SERVICE' TICK; 'RUN' \"sleep\", \"1000\"; 'WHILE' ONLINE 'AND' 'NOT' (SAVING 'OR' QUIET); 'END'"
        sed -i "s/'SYSTEM' TEST;/'SYSTEM' TEST; MORE();/" "$CYBRPK_SYSTEM"; "$cybrpk" switch yes > /dev/null
        at=/sys/module/test_power/parameters
        says "real facts"       0 "ON_BATTERY is True and BATTERY_LEVEL is 12" env CYBRPK_ALSO=test_power \
            python3 tests/machine.py "$cybrpk" '@Services. *2[^>]*> ' 'sleep 3; mondas why tick\r@because ONLINE is True' \
            'cat /etc/ssl/certs/ca-bundle.crt\r@a certificate' \
            "echo off > $at/usb_online; echo off > $at/ac_online; echo 12 > $at/battery_capacity\\r@> " \
            'mondas why tick\r@State. *resting' 'mondas why saving\r@LEVEL is 12' \
            "echo on > $at/ac_online\\r@> " 'mondas services\r@tick. *running' 'mondas set quiet true\r@> ' \
            'mondas why tick\r@because QUIET is True' 'mondas release quiet\r@> ' 'mondas services\r@tick. *running' \
            'mondas log events\r@saving at 12' 'mondas set saving true\r@Is a rule' 'mondas set battery_level x\r@Is a number' 'mondas off\r@Turning off'
    fi
    # Services that wait for one another, a task, a timed one, and a person. The
    # folders lent to the machine are lost when it sleeps, so nothing may be started
    # from them after that.
    machine "MACHINE.SHELL_PROGRAM := \"sh\"; MACHINE.USER := \"kit\"; 'END'" \
        "'RULE' ALL_WELL := 'READY' LAST 'AND' 'READY' TASK; 'PROCEDURE' MORE; 'BEGIN'" \
        "'SERVICE' LAST; 'RUN' \"sh\", \"-c\", \"id; echo at \$PWD with \$COLOUR \$LOGNAME; exec sleep 1000\"; 'AS' \"kit\"; 'WITH' \"COLOUR=blue\", \"LOGNAME=unit\"; 'WHILE' 'READY' SLOW 'AND' 'READY' TASK; 'END'" \
        "'SERVICE' SLOW; 'RUN' \"sh\", \"-c\", \"sleep 2; echo x > /run/slow; exec sleep 1000\"; 'MAKES' \"/run/slow\"; 'WHILE' 'READY' TASK; 'END'" \
        "'SERVICE' TASK; 'RUN' \"sh\", \"-c\", \"echo did it\"; 'ONCE'; 'END'" \
        "'SERVICE' OFTEN; 'RUN' \"echo\", \"again\"; 'EVERY' 2 'SECONDS'; 'END'" \
        "'SERVICE' NOBODY; 'RUN' \"sleep\", \"9\"; 'AS' \"rose\"; 'END'" \
        "'WHEN' ALL_WELL 'RUN' \"echo\", \"all is well\"; 'END'"
    sed -i "s/'SYSTEM' TEST;/'SYSTEM' TEST; MORE();/; \$d" "$CYBRPK_SYSTEM"; "$cybrpk" switch yes > /dev/null
    says "files are kept"   0 "can't sleep"             python3 tests/machine.py "$cybrpk" '@> ' \
        'echo kept > /home/kit/note; mondas sleep\r@lose them' 'mondas off\r@Turning off'
    says "and come back"    0 "kept"                    python3 tests/machine.py "$cybrpk" '@> ' \
        'cat /home/kit/note\r@kept' 'mondas off\r@Turning off'
    says "services wait"    0 "all is well"             env CYBRPK_HOME=none python3 tests/machine.py "$cybrpk" '@User. *kit[^>]*> ' \
        'mondas why last\r@slow isn.t ready' 'sleep 5; mondas services\r@last. *running[^>]*slow. *running[^>]*task. *done' \
        'mondas log last\r@uid=1000.kit. gid=100.users.' 'mondas log last\r@at /home/kit with blue unit' 'mondas why last\r@User. *kit' \
        'mondas why often\r@again every 2 s' 'mondas log often\r@again\s+again' 'mondas why nobody\r@no one here called rose' \
        'mondas why all_well\r@last is ready and task is ready' 'mondas stop task\r@> ' 'mondas services\r@task. *stopped' \
        'id\r@uid=1000' 'touch /home/kit/x /run/user/1000/y; ls -ld /home/kit\r@drwx------' 'ls /run/requests\r@denied' \
        'grep volun /proc/1/status; mondas log events\r@all is well' 'mondas stop often\r@> ' 'mondas sleep\r@> ' '\x01c@.qemu. ' 'system_wakeup\r@.qemu. ' \
        '\x01c@' '@' '@' '@' '\r@> ' 'echo a$((1+1))wake\r@a2wake' 'mondas off\r@Turning off'
    # One that is shut in, starts something that tries to get away, and has its own way to stop.
    machine "MACHINE.SHELL_PROGRAM := \"sh\"; 'END' 'PROCEDURE' MORE; 'BEGIN'" \
        "'SERVICE' SHUT; 'RUN' \"sh\", \"-c\", \"id -u; touch /etc/x || echo kept out; set -m; sleep 4001 & exec sleep 4002\"; 'MEMORY' 30;" \
        "'SETTING' \"User\" := \"zed\"; 'SETTING' \"ProtectSystem\" := \"strict\"; 'SETTING' \"ExecStop\" := \"/bin/sh -c 'echo last words'\"; 'SETTING' \"StateDirectory\" := \"shut\"; 'END'"
    sed -i "s/'SYSTEM' TEST;/'SYSTEM' TEST; MORE();/" "$CYBRPK_SYSTEM"; "$cybrpk" switch yes > /dev/null
    says "a service shut in" 0 "last words"             python3 tests/machine.py "$cybrpk" '@> ' \
        'sleep 3; mondas log shut\r@20\d[^>]*kept out' 'ps\r@sleep 4002[^>]*sleep 4001' 'mondas why shut\r@User. *zed[^>]*of 30.0 MB' \
        'ls -ld /var/lib/shut\r@zed' 'cat /sys/fs/cgroup/shut/memory.max\r@31457280' 'mondas stop shut; sleep 2\r@> ' 'ps | grep -c "sleep 400[12]"\r@\D0\D' \
        'mondas log shut\r@last words' 'mondas start shut; sleep 2\r@> ' 'mondas why shut\r@State. *running' 'mondas off\r@Turning off'
    machine "'END' 'PROCEDURE' MORE; 'BEGIN' 'SERVICE' A; 'RUN' \"sh\"; 'WHILE' 'READY' GHOST; 'END'"
    sed -i "s/'SYSTEM' TEST;/'SYSTEM' TEST; MORE();/" "$CYBRPK_SYSTEM"
    says "waits for nothing" 1 "no service called ghost" "$cybrpk" switch yes
    machine "MACHINE.SHELL_PROGRAM := \"nothing\";" > /dev/null
    sed -i 's/busybox/hello/g' "$CYBRPK_SYSTEM"; "$cybrpk" switch yes > /dev/null
    says "no shell"         1 "The system has no shell" python3 tests/machine.py "$cybrpk" "@can't go on" '@never'
else
    echo "Passed over: starting a real machine (see CYBRPK_TEST_KERNEL)"
fi
fi

# The shell: the computer as it was, with the system and other units added.
describe "'CONTAINS' HELLO;" "'PROGRAM' HELLO; 'FILE' \"a.ini\" := \"from the system\"; 'END'"
"$cybrpk" switch yes > /dev/null
echo "the user's own" > "$work/mine"
says "shell runs units"     0 "Hello, world."           "$cybrpk" shell -- hello
says "shell sees files"     0 "the user's own"          "$cybrpk" shell -- cat "$work/mine"
says "shell stays put"      0 "$(pwd)"                  "$cybrpk" shell -- pwd
says "shell finds settings" 0 "from the system"         "$cybrpk" shell -- sh -c 'cat "${XDG_CONFIG_DIRS%%:*}/hello/a.ini"'
says "shell passes failure" 7 ""                        "$cybrpk" shell -- sh -c 'echo; exit 7'
says "shell adds a unit"    0 "/nix/store/"             "$cybrpk" shell clash -- sh -c 'command -v hi'
says "and it comes first"   0 "-clash-1/bin/hi"         "$cybrpk" shell clash -- sh -c 'command -v hi'
says "and is remembered"    0 "-clash-1/bin/hi"         env CYBRPK_CACHE=file:///nowhere "$cybrpk" shell clash -- sh -c 'command -v hi'
says "and isn't added"      0 "/system/bin/hi"          "$cybrpk" shell -- sh -c 'command -v hi'
says "shell inside a shell" 0 "Hello, world."           "$cybrpk" shell clash -- "$cybrpk" shell -- hello
says "shell, unknown unit"  1 "nothing. Unknown"        "$cybrpk" shell nothing
says "shell, bad name"      1 "Not a unit's name"       "$cybrpk" shell ../x
says "shell inside says so" 0 "Inside."               env CYBRPK_SHELL=1 SHELL=/bin/sh "$cybrpk" shell < /dev/null
says "shell itself"         0 "SHELL"                   env SHELL=/bin/sh "$cybrpk" shell < /dev/null
describe "'CONTAINS' HELLO, LATER;"
"$cybrpk" switch yes > /dev/null

# The lock holds versions still until they are asked to move.
CYBRPK_NAMES="file://$work/cache/newer.xz"; export CYBRPK_NAMES
"$cybrpk" names > /dev/null
says "locked"           0 "already matches"             "$cybrpk" switch
says "update, n"        0 "Change.    later-1 to later-2" press n "$cybrpk" update
holds "n keeps the lock" "$lock"                        "-later-1"
says "update"           0 "Change.    later-1 to later-2"             "$cybrpk" update yes
holds "update moves it" "$lock"                         "-later-2"
describe "'CONTAINS' HELLO;"
says "remove"           0 "Remove.    later-2"          "$cybrpk" switch yes
describe
says "empty"            0 "Units.     0"                "$cybrpk" switch yes
rm -r "$root/complete" "$root/nix" "$root/systems" "$root/current"
describe "'CONTAINS' HELLO;"
says "from file and lock alone" 0 "System 1 in use"     "$cybrpk" switch yes
says "and it runs"      0 "Hello, world."               "$cybrpk" try hello

# A description with a desktop, in place of one that is kept.
echo "'SYSTEM' MINE; 'END'" > "$CYBRPK_SYSTEM"
kept="${CYBRPK_SYSTEM%.l66}-before1.l66"
says "desktop, n"       0 "Nothing was changed"         press n "$cybrpk" begin desktop
holds "n keeps it"      "$CYBRPK_SYSTEM"                "MINE"
says "desktop, y"       0 "Made."                       press y env USER=Kit-7 "$cybrpk" begin desktop
holds "the old is kept" "$kept"                         "MINE"
holds "for whoever asks" "$CYBRPK_SYSTEM"               'MACHINE.USER     := "kit7"'
says "it is accepted"   0 "service"                     ../l66 run "$CYBRPK_SYSTEM"

# The compositor, made here, if this computer has been able to build it.
if [ -x ../wc/mondas-wc ]; then
    describe "'CONTAINS' \"mondas-wc\";"
    says "made here"        0 "Making.    mondas-wc"        "$cybrpk" switch yes
    says "only once"        0 "already matches"             "$cybrpk" switch yes
    unit=$(echo "$root"/nix/store/*-mondas-wc-*)
    says "linked to itself" 0 "/nix/store/${unit##*/}/lib/ld.so" readelf -l "$unit/wc/mondas-wc"
    says "finds it all"     1 "mondas-wc.l66"               "$cybrpk" try mondas-wc x
    # The same as a system has it: with the store, and nothing else of this computer.
    for app in apps/krail apps/music apps/view net/tunnel; do
        bwrap --ro-bind "$root/nix" /nix --proc /proc "/nix/store/${unit##*/}/lib/ld.so" --list "/nix/store/${unit##*/}/$app" > "$work/out" 2>&1
        if grep -q "libc.so" "$work/out" && ! grep -q "not found" "$work/out"; then pass; else fail "$app finds its libraries"; fi
    done
fi

# Mistakes name the line, and leave everything as it was.
describe "'CONTAINS' HELLO;" "'CONTAINS' NOTHING;"
says "unknown unit"     1 "system.l66, line 3. nothing. Unknown" "$cybrpk" switch yes
describe "'CONTAINS' \"a/../b\";"
says "unsafe name"      1 "Not a unit's name"           "$cybrpk" switch yes
describe "'CONTAINS' \"x\\ny\";"
says "line in a name"   1 "Reason."                     "$cybrpk" switch yes
describe "'CONTAINS' SPOILED;"
says "spoiled unit"     1 "Checksum. False"             "$cybrpk" switch yes
describe "'CONTAINS' 5;"
says "mistake"          1 "Line.      2"                "$cybrpk" switch yes
echo "'PROGRAM' P; 'BEGIN' PRINT(\"hello\"); 'END'" > "$CYBRPK_SYSTEM"
says "not a system"     1 "not a 'SYSTEM'"              "$cybrpk" switch yes
# A description is sealed: it sees no files, settings, programs or keyboard.
describe "PRINT(READ_FILE(\"/etc/passwd\"));"
says "sealed files"     1 "/etc/passwd. Not found"      "$cybrpk" switch yes
describe "PRINT(SETTING(\"CYBRPK_KEY\"));"
says "sealed settings"  1 "system.l66. Refused"         "$cybrpk" switch yes
describe "PRINT(OUTPUT_OF([\"/bin/true\"]));"
says "sealed programs"  1 "/bin/true. Not found"        "$cybrpk" switch yes
describe "PRINT(TEXT_OF(KEY()));"
says "sealed keyboard"  1 "Keyboard. Not there"         press y "$cybrpk" switch
says "still in use"     0 "1 unit, in use"             "$cybrpk" systems
else
    echo "Passed over: whole systems (bwrap isn't usable here)"
fi

# The usual key must not believe this cache.
unset CYBRPK_KEY
says "another key" 1 "Signature. False" env CYBRPK_ROOT="$work/other" "$cybrpk" fetch hello

echo "cybrpk. Passed. $passed  Failed. $failed"
[ $failed -eq 0 ]
