#!/usr/bin/env python3
"""Drives files, edit and link through a terminal, as somebody at the keys would, and
looks at what that did to the files. Needs nothing but Python itself."""
import os, pty, re, select, shutil, signal, struct, fcntl, tempfile, termios, time

APPS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = tempfile.mkdtemp(prefix="l66-apps-")         # everything happens in here
HOME = os.path.join(ROOT, "home")
os.mkdir(HOME)
passed = failed = 0


class Terminal:
    def __init__(self, program, *words):
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            os.chdir(ROOT)
            env = dict(os.environ, HOME=HOME, TERM="xterm")
            env.pop("XDG_DATA_HOME", None)
            os.execve(os.path.join(APPS, program), [program, *words], env)
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 100, 0, 0))
        self.ended, self.seen = False, b""
        self.wait(b"[?2026l")

    def wait(self, wanted=None, longest=5.0):
        """Read until WANTED is drawn and then nothing more comes for a moment."""
        got, end = b"", time.time() + longest
        while time.time() < end:
            if select.select([self.fd], [], [], 0.08)[0]:
                try:
                    more = os.read(self.fd, 65536)
                except OSError:
                    more = b""
                if not more:
                    self.ended = True
                    break
                got += more
            elif wanted is None or wanted in got:
                break
        self.seen = got
        return got

    def press(self, *keys):
        for k in keys:
            os.write(self.fd, k if isinstance(k, bytes) else k.encode())
            self.wait(b"[?2026l", 2)
            if self.ended:
                break
        return self

    def kill(self):
        os.kill(self.pid, signal.SIGKILL)
        os.waitpid(self.pid, 0)


def check(what, truth):
    global passed, failed
    passed, failed = passed + bool(truth), failed + (not truth)
    if not truth:
        print("FAILED   ", what)


def path(name):
    return os.path.join(ROOT, name)


def put(name, text):
    os.makedirs(os.path.dirname(path(name)), exist_ok=True)
    with open(path(name), "w", newline="") as f:
        f.write(text)


def get(name):
    with open(path(name), newline="") as f:
        return f.read()


UP, DOWN, END, HOME_KEY = "\x1b[A", "\x1b[B", "\x1b[F", "\x1b[H"
SAVE, OFF, UNDO, REDO = "\x13", "\x11", "\x1a", "\x19"
F2, F3, F5, F6, F7, F8, F9, F10 = "\x1bOQ", "\x1bOR", "\x1b[15~", "\x1b[17~", "\x1b[18~", "\x1b[19~", "\x1b[20~", "\x1b[21~"

# ---- edit ----
put("a.txt", "one\n\ttwo\nthree\n")
os.chmod(path("a.txt"), 0o750)
t = Terminal("edit", "a.txt")
t.press(DOWN, END, "\r", "new", SAVE)
check("a new line begins as far in", get("a.txt") == "one\n\ttwo\n\tnew\nthree\n")
check("the permissions stay", os.stat(path("a.txt")).st_mode & 0o777 == 0o750)
t.press(UNDO, UNDO, SAVE)
check("undo", get("a.txt") == "one\n\ttwo\nthree\n")
t.press(REDO, REDO, SAVE)
check("redo", get("a.txt") == "one\n\ttwo\n\tnew\nthree\n")
t.press("\x1b[1;5H", "\x1b[1;2B", "\x18", "\x1b[1;5F", "\x16", SAVE)
check("select, cut and paste", get("a.txt") == "\ttwo\n\tnew\nthree\none\n")
t.press("\x06", "THREE\r", SAVE)
check("capitals matter when asked for", b"Not found" in t.press("\x06", "THREE\r").seen)
t.press("\x06", "three\r", "h\u00e9", SAVE)
check("typing replaces what was found", get("a.txt") == "\ttwo\n\tnew\nh\u00e9\none\n")
t.press("\x12", "\x15", "\tx\r", "\x1b", "\x12", "\x15", "one\r", "1\r", "y", SAVE)
check("replace", get("a.txt") == "\ttwo\n\tnew\nh\u00e9\n1\n")
t.press("\x1b[1;5H", "\x1b[200~p\r\nq\r\x1b[201~", SAVE)
check("pasted line ends", get("a.txt").startswith("p\nq\n\ttwo"))
t.press("lost", OFF, "\x1b")
check("Escape stays", not t.ended)
t.press(OFF + "n")
t.wait(b"nothing", 0.5)
check("keys typed quickly reach the question", t.ended)
check("N leaves the file alone", "lost" not in get("a.txt"))

t = Terminal("edit", "a.txt")
t.press("KEPT")
t.wait(b"nothing", 2.6)
t.kill()
t = Terminal("edit", "a.txt")
t.press("y", SAVE, OFF)
check("work comes back after a crash", get("a.txt").startswith("KEPT"))
check("and is then forgotten", not os.listdir(HOME + "/.local/state/mondas/edit"))

put("w.txt", "a\r\nb\r\n")
Terminal("edit", "w.txt", "2").press("X\r", SAVE, OFF)
check("lines that end as Windows ends them", get("w.txt") == "a\r\nX\r\nb\r\n")
os.symlink("w.txt", path("link"))
Terminal("edit", "link").press("L", SAVE, OFF)
check("a link stays a link", os.path.islink(path("link")) and get("w.txt").startswith("L"))
t = Terminal("edit", "w.txt")
put("w.txt", "theirs")
os.utime(path("w.txt"), (1, 1))
t.press("mine", SAVE, "n")
check("another program's change isn't lost", get("w.txt") == "theirs")
t.press(OFF, "n")
Terminal("edit").press("new", SAVE, "made.txt\r", OFF)
check("save as", get("made.txt") == "new")
put("bin", "a\0b")
check("not text", b"Not text" in Terminal("edit", "bin").seen)
put("bad.l66", "'PROGRAM' X;\n'BEGIN'\n  PRINT(1;\n'END'\n")
t = Terminal("edit", "bad.l66")
t.press(F9)
t.wait(b"nothing", 0.6)
t.press("-- ", SAVE, OFF)
check("a mistake is gone to", get("bad.l66").split("\n")[2].startswith("-- "))

# ---- files ----
put("one/sub/deep/gate.l66", "x\nthe LOGIC gate\n")
put("one/it's $x.txt", "old")
put("one/zero.txt", "0")
os.makedirs(path("two"))
os.symlink(path("one"), path("one/loop"))
t = Terminal("files", "one", "two")
check("both sides", b"sub" in t.seen and b"zero.txt" in t.seen)
t.press(F2, "GATE\r")
check("find names, not round in circles", b"sub/deep/gate.l66" in t.seen and b"Found. \x1b" not in t.seen and b"Found. 1" in t.seen)
t.press("\x1b", F3, "logic\r")
check("find inside files", b"the LOGIC gate" in t.seen)
t.press("\r")
check("and open it at that line", b"Line. 2 of 3" in t.seen + t.wait(b"Line.", 2))
t.press(OFF, "\x1b")
t.press("i", F5, "\r")
t.wait(b"nothing", 0.4)
check("copy", get("two/it's $x.txt") == "old" and get("one/it's $x.txt") == "old")
put("one/it's $x.txt", "new")
t.press(F5, "\r", "n")
check("N doesn't replace", get("two/it's $x.txt") == "old")
t.press(F5, "\r", "y")
t.wait(b"nothing", 0.5)
TRASH = HOME + "/.local/share/Trash"
check("Y does, and the old one is in the trash",
      get("two/it's $x.txt") == "new" and get("home/.local/share/Trash/files/it's $x.txt") == "old")
check("with where it was", "Path=" + path("two/").replace("/two/", "/two/it%27s%20%24x.txt")
      in get("home/.local/share/Trash/info/it's $x.txt.trashinfo"))
t.press("z", " ", "i", " ", F8, "n")
check("N removes nothing", os.path.exists(path("one/zero.txt")))
t.press(F8, "y")
t.wait(b"nothing", 0.5)
check("remove what is marked", not os.path.exists(path("one/zero.txt")) and not os.path.exists(path("one/it's $x.txt"))
      and os.path.exists(TRASH + "/files/zero.txt") and os.path.exists(path("one/sub")))
t.press(F7, "made\r")
check("make a folder", os.path.isdir(path("one/made")))
t.press(F6, "\x15", "renamed\r")
t.wait(b"nothing", 0.4)
check("rename", os.path.isdir(path("one/renamed")) and not os.path.exists(path("one/made")))
t.press("s", F5, "\x15", path("one/sub/again") + "\r")
check("not inside itself", not os.path.exists(path("one/sub/again")))
t.press(F10)
t.wait(b"nothing", 0.3)
check("off", t.ended)

# ---- link, with something that answers as wpa_cli does ----

put("fake/wpa_cli", r"""#!/bin/sh
echo "Selected interface 'wlan0'"
printf '%s\n' "$*" >> "$HOME/asked"
case $1 in
  status) printf 'bssid=aa\nssid=Home \\"5\\"\nwpa_state=COMPLETED\nip_address=192.168.1.4\n' ;;
  list_networks) printf 'network id / ssid / bssid / flags\n0\tHome \\"5\\"\tany\t[CURRENT]\n3\tcaf\\xc3\\xa9\tany\t\n' ;;
  scan_results) printf 'bssid / frequency / signal level / flags / ssid\n'
    printf 'aa\t2412\t-50\t[WPA2-PSK-CCMP][ESS]\tHome \\"5\\"\nbb\t2412\t-80\t[WPA2-PSK-CCMP][ESS]\tHome \\"5\\"\n'
    printf 'cc\t5180\t-66\t[WPA2-SAE-CCMP][ESS]\tcaf\\xc3\\xa9\nee\t5180\t-81\t[WPA2-PSK-CCMP][ESS]\tNext door\n' ;;
  add_network) echo 7 ;;
  *) echo OK ;;
esac
""")
os.chmod(path("fake/wpa_cli"), 0o755)
os.environ["PATH"] = path("fake") + ":" + os.environ["PATH"]
t = Terminal("link")
check("what it is on, once", t.seen.count(b'Home "5"') == 2 and b"192.168.1.4" in t.seen)
check("names as they are written", "caf\u00e9".encode() in t.seen)
t.press(b"\x1b[F", "\r", "short\r")
check("a password too short", b"8 to 63" in t.seen and "add_network" not in get("home/asked"))
t.press("\r", "pass\"word1\r")
check("join", 'set_network 7 ssid 4e65787420646f6f72\n' in get("home/asked") and 'psk "pass"word1"' in get("home/asked")
      and "save_config" in get("home/asked"))
t.press(b"\x1b[H", b"\x1b[B", "\r")
check("one that is remembered needs no password", "select_network 3" in get("home/asked"))
t.press(F8)
check("forget", "remove_network 3" in get("home/asked"))
t.press(F10)
t.wait(b"nothing", 0.3)
check("link off", t.ended)

# ---- shav ----
import subprocess
victim = subprocess.Popen(["sleep", "300"])
t = Terminal("shav")
t.press("/", "sleep\r")
check("only those with a name", b"sleep" in t.seen and b"shav  " not in t.seen)
t.press("m", F8, "n")
time.sleep(0.1)
check("N leaves it alone", victim.poll() is None)
t.press("/", "sleep\r")
if subprocess.run(["pgrep", "-c", "-x", "sleep"], capture_output=True, text=True).stdout.strip() == "1":
    t.press(F8, "y")
    check("Y stops it", victim.wait(3) == -15)
victim.poll() is None and victim.kill()
t.press(F10)
t.wait(b"nothing", 0.3)
check("shav off", t.ended)

# ---- talon and tool ----
TALON = os.path.join(APPS, "talon")
os.mkdir(path("shell"))


def talon(lines, words=(), at="shell"):
    return subprocess.run([TALON, "-c", lines, *words], cwd=path(at), capture_output=True, text=True, env=dict(os.environ, HOME=HOME), stdin=subprocess.DEVNULL)


for line in open(os.path.join(APPS, "tests/talon.txt")).read().split("\n----\n"):
    lines, wanted = line.split("\n>>>>\n")
    got = talon(lines, ["one", "two words"])
    said = (got.stdout + got.stderr).rstrip("\n")
    if said != wanted.rstrip("\n"):
        print("  wanted:", repr(wanted), "\n  got:   ", repr(said))
    check("talon. " + lines.split("\n")[0], said == wanted.rstrip("\n"))
check("its code", talon("sh -c 'exit 7'").returncode == 7 and talon("nosuch").returncode == 127 and talon("= 1 / 0").returncode == 1)
t = Terminal("talon")
t.press("echo a\\ b", "\r")
check("a line", b"\x07a b\r\n" in t.seen)
t.press("for i := 1 to 2 do\r", "print(text_of(i * 11))\r")
check("one that goes on", b"\x0711\r\n22\r\n" in t.seen)
t.press("sleep 20\r")
os.write(t.fd, b"\x1a")
t.wait(b"Held", 2)
t.press("jobs\r")
check("held", b"Held.    sleep 20" in t.seen)
t.press("\x1b[A", "\x1b[A")
check("what was typed before", b"sleep" in t.seen)
t.press("\x03", "ech\t")
check("a word finished", b"echo" in t.seen)
t.press("\x03", "while true do let x := 1\r")
os.write(t.fd, b"\x03")
t.wait(b"130", 3)
check("Ctrl C stops a loop", b"130" in t.seen)
t.press("exit\r", "exit\r")
t.wait(b"nothing", 0.3)
check("talon off", t.ended)
check("history is private", os.stat(HOME + "/.local/state/mondas/talon").st_mode & 0o777 == 0o600)

# ---- ask ----
def ask(lines, *words):
    left = set(os.listdir(tempfile.gettempdir()))
    got = subprocess.run([os.path.join(APPS, "ask"), *words], input=lines, cwd=ROOT, capture_output=True, text=True)
    check("ask leaves nothing behind", not {n for n in set(os.listdir(tempfile.gettempdir())) - left if n.startswith(("tmp.", "l66-"))})
    return got.stdout + got.stderr


put("mine.l66", "'FUNCTION' TWICE(N : 'NUMBER') : 'NUMBER';\n'BEGIN' 'ANSWER' N * 2; 'END'\n")
for lines, wanted in [
        ("1 + 2", "3\n"), ("\"a\\t\" + \"b\";", '"a\\tb"\n'), ("print(\"x\")", "x\n"),
        ("let a := [1,\n2]\neach n in a gives n * 2", "[1, 2]\n[2, 4]\n"), ("let a := 1\nlet a := \"b\"\na", '1\n"b"\n"b"\n'),
        ("record r;\n x : number;\nend\nr(x := 1) with (x := 2)", "R(X := 2)\n"), ("use \"mine.l66\"\ntwice(4)", "8\n"),
        ("function f(n : number) : number;\nbegin\n answer n + 1;\nend\nf(1)", "2\n"), ("for i := 1 to 2 do\n print(\"\\(i)\")", "1\n2\n"),
        ("let t := \"\"\"\n  a\n    b\n  \"\"\"", '"a\\n  b\\n"\n'), ("nothing", "    Nothing is called NOTHING\n"),
        ("let a := 5\nforget\na", "5\n    Nothing is called A\n"), ("let a := 5\nkept", "5\nlet a := 5;\n")]:
    got = ask(lines)
    if got != wanted:
        print("  wanted:", repr(wanted), "\n  got:   ", repr(got))
    check("ask. " + lines.split("\n")[0], got == wanted)
check("ask a file", ask("twice(3)", "mine.l66") == "6\n")
check("ask refused", "By zero" in ask("1 / 0"))
t = Terminal("ask")
t.press("1 + 1", "\x1b[D", "2", "\r")
check("ask at a terminal", b"\r\n22\r\n" in t.seen)
t.press("\x1b[A", "\x7f", "3\r")
check("ask again", b"\r\n24\r\n" in t.seen)
t.press("\x04")
t.wait(b"nothing", 0.3)
check("ask off", t.ended)

# ---- sound, with a wpctl that only writes down what it is asked ----
put("fake/wpctl", """#!/bin/sh
printf '%s\\n' "$*" >> "$HOME/heard"
case "$1 $2" in
  "status ") printf 'Audio\\n ├─ Sinks:\\n │  *   46. Speakers      [vol: 0.45]\\n │      47. Headphones    [vol: 1.00 MUTED]\\n ├─ Sources:\\n │  *   50. Microphone  [vol: 0.80]\\n └─ Streams:\\n        52. Firefox\\n             53. output_FL       > Speakers:playback_FL\\t[active]\\nVideo\\n ├─ Sinks:\\n │      60. Camera\\n' ;;
  "get-volume 52") echo "Volume: 0.30" ;;
esac
""")
os.chmod(path("fake/wpctl"), 0o755)
t = Terminal("sound")
check("all of it", all(w in t.seen for w in (b"Speakers", b"Headphones", b"Microphone", b"Firefox")) and b"output_FL" not in t.seen and b"Camera" not in t.seen)
t.press("\x1b[D", DOWN, " ", "\r", END, "\x1b[C")
said = get("home/heard")
check("levels", "set-volume -l 1.0 46 5%-\n" in said and "set-volume -l 1.0 52 5%+\n" in said)
check("off and chosen", "set-mute 47 toggle\n" in said and "set-default 47\n" in said)
t.press("\r")
check("a program can't be chosen", b"Only an output" in t.seen)
t.press(F10)

# ---- tunnel, as far as reading the file ----
if os.path.exists(os.path.join(APPS, "../net/tunnel")):
    key = "yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk="
    good = "[Interface]\nPrivateKey = %s # mine\nAddress = 10.2.0.2/32\nDNS = 10.2.0.1\n[Peer]\nPublicKey = %s\nAllowedIPs = 0.0.0.0/0, ::/0\nEndpoint = 1.2.3.4:51820\n" % (key, key)

    def tunnel(text):
        put("t.conf", text)
        got = subprocess.run([os.path.join(APPS, "../net/tunnel"), "check", path("t.conf")], capture_output=True, text=True)
        return got.returncode, got.stdout + got.stderr
    check("tunnel file", tunnel(good)[0] == 0 and "1.2.3.4, port 51820" in tunnel(good)[1])
    check("no keys shown", key not in tunnel(good)[1])
    check("runs nothing", "won't" in tunnel(good + "PostUp = touch /tmp/x\n")[1])
    check("what is missing", "Endpoint. Missing" in tunnel(good.replace("Endpoint", "Other"))[1])

# ---- gern ----

put("home/Letters/to dalek.txt", "one\nWe will survive the snow.\n")
put("home/.hidden/dalek.txt", "no\n")
put("home/cybrpk/names", "/nix/store/" + "a" * 32 + "-dalektool-2.1\n/nix/store/" + "b" * 32 + "-dalektool-2.1-man\n")
os.makedirs(os.path.join(HOME, ".local/share/applications"), exist_ok=True)
put("home/.local/share/applications/d.desktop", "[Desktop Entry]\nName=Dalekpaint\nExec=sh -c \"echo it ran > '%s'\" %%U\n[Desktop Action a]\nName=Wrong\n" % path("ran"))
t = Terminal("gern")
t.press("dalek")
t.wait(longest=2)
t.press("\x0c")
check("gern finds files", b"to dalek.txt" in t.seen or b"to dalek.txt" in t.wait(b"to dalek", 3))
t.kill()


def gern(words, wanted):
    """What gern shows for some words, once WANTED is there or it is too late."""
    t = Terminal("gern", *words.split())
    seen, end = t.seen, time.time() + 6
    while wanted.encode() not in seen and time.time() < end and not t.ended:
        seen += t.wait(longest=0.5)
    return t, re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", seen.decode(errors="replace"))


t, said = gern("dalek", "dalektool-2.1")
check("a program", "Dalekpaint" in said and "Wrong" not in said)
check("nixpkgs", "dalektool-2.1" in said and "-man" not in said)
check("nothing hidden", "~/.hidden" not in said)
t.press("\r")
for _ in range(30):
    if os.path.exists(path("ran")):
        break
    time.sleep(0.1)
check("starts it, and ends", os.path.exists(path("ran")) and t.ended)
t, said = gern("snow survive", "to dalek.txt, 2")
check("inside files, in any order", "to dalek.txt, 2" in said and "We will survive the snow." in said)
t.press("\x1b")
t.wait(longest=1)
check("gern off", t.ended)
for sum_, is_ in (("12.5*(3+1)", "50"), ("7/8", "0.875"), ("2-5", "-3"), ("1/0", None), ("0.1+0.2", "0.3"), ("1000000*1000000", "1000000000000")):
    t, said = gern(sum_, "SUM" if is_ else "WEB")
    check("sum " + sum_, (" SUM" in said and re.search(r"   " + re.escape(is_) + " ", said) is not None) if is_ else " SUM" not in said)
    t.kill()
t, said = gern("landlock seccomp", "GUIDE")
check("the guide", "GUIDE" in said)
t.kill()

# ---- guide ----
put("doc.md", "# One\n\nSome *plain* `words` here, [a link](x) and\nmore.\n\n- first\n- second\n\n| Key | Does |\n|---|---|\n| `a|b` | Something |\n\n```\ncode *stays*\n```\n")
t = Terminal("guide", "./doc.md")
check("laid out", b"ONE" in t.seen and b"Some plain words here, a link and more." in t.seen and b"a|b               Something" in t.seen and b"code *stays*" in t.seen)
t.press("/", "second\r")
check("found", b"\x1b[0;7msecond" in t.seen)
t.press("\x1b")
check("its list", b"LOGIC 66, the language" in t.seen)
t.press("cybrpk", "\r")
check("one of ours", b"cybrpk" in t.seen and b"%" in t.seen)
t.press(F10)
t.wait(b"nothing", 0.3)
check("guide off", t.ended)

# ---- light, with lamps that are only files ----
for name, sort, most, now in (("backlight/acpi", "firmware", 200, 100), ("backlight/raw", "raw", 1000, 5), ("leds/x::kbd_backlight", "", 3, 0), ("leds/caps", "", 1, 0)):
    put("sys/%s/type" % name, sort)
    put("sys/%s/max_brightness" % name, "%d\n" % most)
    put("sys/%s/brightness" % name, "%d\n" % now)


def light(*words):
    p = subprocess.run([os.path.join(APPS, "light"), *words], capture_output=True, text=True, env=dict(os.environ, LIGHT_FROM=path("sys")))
    return p.stdout + p.stderr


check("light", "Screen.    50 of 100, by acpi" in light() and "Keys.      0 of 100, by x::kbd_backlight" in light())
light("up")
check("brighter", get("sys/backlight/acpi/brightness") == "112")
light("down")
check("darker", get("sys/backlight/acpi/brightness") == "98")
light("0")
check("never out", get("sys/backlight/acpi/brightness") == "2")
light("100")
light("up")
check("no more than there is", get("sys/backlight/acpi/brightness") == "200")
light("keys", "up")
check("the keys", get("sys/leds/x::kbd_backlight/brightness") == "1")
light("keys", "toggle")
check("the keys go out", get("sys/leds/x::kbd_backlight/brightness") == "0")
check("not a number", "Not up" in light("101") and "Not up" in light("x") and "Usage" in light("a", "b") and "doesn't go out" in light("toggle"))

# ---- music and view, if they were built ----
if os.path.exists(os.path.join(APPS, "music")):
    import wave
    os.makedirs(path("tunes/Set"))
    for n in "ab":
        w = wave.open(path("tunes/Set/%s.wav" % n), "wb")
        w.setparams((1, 2, 8000, 0, "NONE", ""))
        w.writeframes(b"\0\0" * 8000 * 61)
        w.close()
    put("tunes/Set/broken.flac", "not music")
    os.environ["PULSE_SERVER"] = "/nowhere"
    t = Terminal("music", "tunes")
    check("albums", b"Not known. Set" in t.seen and b"1:01" in t.seen and b"3 pieces" in t.seen)
    t.press("\t", "\r")
    t.wait(b"heard", 3)
    check("says when it can't be heard", b"heard" in t.seen)
    t.press("/", "zzz")
    check("nothing found", b"Nothing here" in t.seen)
    t.press("\x1b", F10)

    # Asked from somewhere else, as the keyboard's own keys do
    def player(*words, name="player"):
        p = subprocess.Popen([os.path.join(APPS, name), *words], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        while p.poll() is None:         # nobody else takes in what the others draw meanwhile
            for one in opened:
                one.wait(None, 0.1)
            time.sleep(0.01)
        return p.stdout.read().decode()
    opened = []

    os.environ.pop("DBUS_SESSION_BUS_ADDRESS", None)
    check("no bus", "There is no bus here" in player())
    if shutil.which("dbus-daemon"):
        put("bus.conf", "<busconfig><type>session</type><listen>unix:path=%s</listen><auth>EXTERNAL</auth><policy context='default'><allow send_destination='*' eavesdrop='true'/><allow eavesdrop='true'/>"
                        "<allow own='*'/></policy></busconfig>" % path("bus"))
        bus = subprocess.Popen(["dbus-daemon", "--nofork", "--config-file=" + path("bus.conf")], stderr=subprocess.DEVNULL)
        for _ in range(100):
            if os.path.exists(path("bus")):
                break
            time.sleep(0.02)
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = "unix:path=" + path("bus") + ",guid=0"
        os.environ["XDG_RUNTIME_DIR"] = path("")
        check("nothing plays", "Nothing here plays" in player("next"))
        t = Terminal("music", "tunes")
        opened.append(t)
        said = player()
        check("it is there. " + said, "Program.   Music" in said and "stopped" in said)
        player("toggle")
        said = player()
        check("it begins. " + said, "held" in said and "Title.     a" in said and "Album.     Set" in said and "0:00 of 1:01" in said)
        player("forward")
        check("ten seconds on", "0:10 of 1:01" in player())
        player("back")
        player("back")
        check("not before the beginning", "0:00 of 1:01" in player())
        player("next")
        check("the next", "Title.     b" in player())
        player("last")
        check("the last", "Title.     a" in player())
        t.press("n")
        check("keys still work", "Title.     b" in player())
        check("an order it hasn't", "Not an order" in player("dance"))
        second = Terminal("music", "tunes")
        opened.append(second)
        player("next")
        check("a second one is another. ", "Title.     b" in player())
        if shutil.which("playerctl"):       # someone else's view of the same
            said = subprocess.run(["playerctl", "-p", "music", "metadata"], capture_output=True, text=True).stdout
            check("as others see it. " + said, "xesam:title" in said and "61000000" in said and "file:///" in said)
            check("how loud", subprocess.run(["playerctl", "-p", "music", "volume", "0.5"]).returncode == 0
                  and "0.5" in subprocess.run(["playerctl", "-p", "music", "volume"], capture_output=True, text=True).stdout)
        second.press(F10)
        bus.kill()
        bus.wait()
        t.press("p")
        check("it goes on without a bus", b"a" in t.seen and not t.ended)
        t.press(F10)
        check("music off", t.ended)
if os.path.exists(os.path.join(APPS, "view")):
    put("x.png", "not one")
    t = Terminal("view", "x.png")
    check("view says what it needs", b"can't show pictures" in t.seen)

# Pictures in Krail are a program of their own to test, as they need no window for that.
if os.path.exists(os.path.join(APPS, "krail")):
    built = path("pictures")
    subprocess.run([os.path.join(APPS, "../l66"), "build", os.path.join(APPS, "tests/pictures.l66"), built], check=True)
    said = subprocess.run([built], capture_output=True, text=True).stdout
    check("pictures. " + said.strip(), said == "Pictures. As they should be\n")

shutil.rmtree(ROOT)
print(f"apps. Passed. {passed}   Failed. {failed}")
raise SystemExit(failed > 0)
