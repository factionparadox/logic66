#!/usr/bin/env python3
"""Try the keepers, as far as that can be done without devices of our own.

Usage: keepers/tests/run.py   (from anywhere; make first)
"""
import atexit, fnmatch, os, random, socket, struct, subprocess, sys, tempfile, time

here = os.path.dirname(os.path.abspath(__file__))
top = os.path.dirname(os.path.dirname(here))
passed = failed = 0


def check(name, got, want):
    global passed, failed
    if got == want:
        passed += 1
    else:
        failed += 1
        print(f"False.  {name}\n    got  {got!r}\n    want {want!r}")


work = tempfile.mkdtemp()
tool = work + "/sorts"
subprocess.run([top + "/l66", "build", here + "/sorts.l66", tool], check=True)


def tried(*words):
    return subprocess.run([tool, *words], capture_output=True, text=True).stdout.split("\n")[:-1]


# ---- What sort of thing it is. These are what real devices say, and what udev makes of them.
THINGS = {
    "a laptop's keyboard": (dict(ev="120013", key="402000000 3803078f800d001 feffffdfffefffff fffffffffffffffe"), "KEY KEYBOARD"),
    "a laptop's touchpad": (dict(ev="1b", key="e520 10000 0 0 0 0", abs="2e0800000000003", properties="5", bus="0018"), "TOUCHPAD"),
    "the mouse that such a touchpad also claims to be": (dict(ev="17", key="30000 0 0 0 0", rel="3", bus="0018"), "MOUSE POINTINGSTICK"),
    "a mouse": (dict(ev="17", key="ffff0000 0 0 0 0", rel="1943", bus="0003"), "MOUSE"),
    "a ThinkPad's red point": (dict(ev="7", key="70000 0 0 0 0", rel="3", properties="21"), "MOUSE POINTINGSTICK"),
    "a game pad": (dict(ev="20000b", key="7cdb000000000000 0 0 0 0", abs="3003f"), "JOYSTICK"),
    "a screen to touch": (dict(ev="b", key="400 0 0 0 0 0", abs="260800000000003", properties="2"), "TOUCHSCREEN"),
    "a pen for drawing": (dict(ev="1b", key="1c03 0 0 0 0 0", abs="1000003"), "TABLET"),
    "a virtual machine's pointer": (dict(ev="1f", key="70000 0 0 0 0", abs="3", rel="100"), "MOUSE"),
    "a power button": (dict(ev="3", key="10000000000000 0"), "KEY"),
    "a lid": (dict(ev="21"), "SWITCH"),
    "the keys for sound on a headset": (dict(ev="1b", key="1000000000 0 0 c000000000 0", abs="100000000"), "KEY"),
    "how a machine is held": (dict(ev="8", abs="7", properties="40"), "ACCELEROMETER"),
    "a light": (dict(ev="120001"), ""),
}
for n, (name, (said, want)) in enumerate(THINGS.items()):
    f = f"{work}/thing{n}"
    os.makedirs(f + "/capabilities")
    os.makedirs(f + "/id")
    for c in ("ev", "key", "abs", "rel"):
        open(f"{f}/capabilities/{c}", "w").write(said.get(c, "0") + "\n")
    open(f + "/properties", "w").write(said.get("properties", "0") + "\n")
    open(f + "/id/bustype", "w").write(said.get("bus", "0003") + "\n")
    check(name, " ".join(sorted(w.removeprefix("ID_INPUT").lstrip("_") for w in tried("sorts", f))).strip(), want)

# ---- Patterns, against somebody else's idea of them.
random.seed(66)
for _ in range(300):
    pattern = "".join(random.choice(["a", "b", "c", "*", "*", "?", "[ab]", "[!b]", "[a-c]", ":"]) for _ in range(random.randint(0, 7)))
    name = "".join(random.choice("abcd:") for _ in range(random.randint(0, 8)))
    check(f"{pattern} for {name}", tried("fits", pattern, name), [str(fnmatch.fnmatchcase(name, pattern))])

# ---- What is known.
os.mkdir(work + "/known")
open(work + "/known/60-a.hwdb", "w").write("""# A note.
evdev:name:Good Keyboard:*
evdev:name:Better Keyboard:*
 KEYBOARD_KEY_c1=prog1
 KEYBOARD_KEY_c2=!mute   # which is never let go

evdev:input:b0003v1234*
 EVDEV_ABS_00=::12

evdev:name:Better *:dmi:*svnFramework*
 KEYBOARD_KEY_c1=f21
""")
open(work + "/known/70-b.hwdb", "w").write("evdev:name:Good*\n KEYBOARD_KEY_c1=f20\n")
known = lambda what, *files: tried("known", work + "/known", what, *files)
check("one of two patterns", known("evdev:name:Good Keyboard:dmi:x", "60-a"), ["KEYBOARD_KEY_c1=prog1", "KEYBOARD_KEY_c2=!mute"])
check("the last wins", known("evdev:name:Better Keyboard:dmi:svnFramework:", "60-a"), ["KEYBOARD_KEY_c1=f21", "KEYBOARD_KEY_c2=!mute"])
check("the last file wins", known("evdev:name:Good Keyboard:dmi:x", "60-a", "70-b"), ["KEYBOARD_KEY_c1=f20", "KEYBOARD_KEY_c2=!mute"])
check("by number", known("evdev:input:b0003v1234p0001", "60-a", "70-b"), ["EVDEV_ABS_00=::12"])
check("nothing", known("evdev:name:Bad", "60-a", "70-b", "80-none"), [])
check("the number of a key", tried("code", "KEY_PROG1"), ["148"])
check("another name for a key", tried("code", "KEY_SCREENLOCK"), ["152"])
check("a key by its number", tried("code", "0xf8"), ["248"])
check("no key", tried("code", "KEY_NONSENSE"), ["-1"])

# ---- Seats. Without a console of its own it can give none, but it must not be fooled.
at = work + "/seat"
seats = subprocess.Popen([top + "/keepers/seats"], env={**os.environ, "SEATD_SOCK": at}, stdout=subprocess.PIPE, text=True)
atexit.register(seats.kill)             # whatever happens here, it doesn't outlive this
for _ in range(100):
    if os.path.exists(at):
        break
    time.sleep(0.02)
if os.geteuid() == 0:
    check("who may come", oct(os.stat(at).st_mode & 0o777), "0o660")

    def comes():
        s = socket.socket(socket.AF_UNIX)
        s.settimeout(3)
        for _ in range(200):            # a crowd may be more than can wait at the door
            try:
                s.connect(at)
                break
            except BlockingIOError:
                time.sleep(0.01)
        return s

    def says(s, what, more=b""):
        s.sendall(struct.pack("<HH", what, len(more)) + more)
        return s.recv(4096)

    a = comes()
    check("ping", says(a, 7), struct.pack("<HH", 0x8007, 0))
    a.sendall(struct.pack("<HH", 7, 0) * 3 + b"\x07")           # three and a part
    time.sleep(0.1)
    a.sendall(b"\x00\x00\x00")
    got = b""
    while len(got) < 16:
        got += a.recv(4096)
    check("four pings, in pieces", got, struct.pack("<HH", 0x8007, 0) * 4)
    name = b"/etc/shadow\0"
    check("a file without a seat", says(a, 3, struct.pack("<H", len(name)) + name), b"")
    for why, m in {"nonsense": struct.pack("<HH", 99, 0), "a letting go of nothing": struct.pack("<HH", 5, 0),
                   "a message that is too long": struct.pack("<HH", 3, 60000) + b"x" * 2000}.items():
        b = comes()
        b.sendall(m)
        try:
            check(why, b.recv(100), b"")
        except ConnectionResetError:
            check(why, b"", b"")
    crowd = [comes() for _ in range(31)]
    check("a crowd", says(crowd[-1], 7), struct.pack("<HH", 0x8007, 0))
    second = subprocess.run([top + "/keepers/seats"], env={**os.environ, "SEATD_SOCK": at}, capture_output=True, text=True)
    check("only one keeper", "Somebody keeps the seats already" in second.stdout + second.stderr, True)
    check("the first goes on", says(crowd[0], 7), struct.pack("<HH", 0x8007, 0))
seats.terminate()
check("ends when told to", seats.wait(5), 0)
check("leaves nothing", os.path.exists(at), False)

subprocess.run(["rm", "-r", work])
print(f"keepers. Passed. {passed}   Failed. {failed}")
sys.exit(failed != 0)
