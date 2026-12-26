#!/usr/bin/env python3
"""Make a small nixpkgs-style cache to test cybrpk against, without a network.

Usage: cache.py FOLDER

It holds a real program, "hello", linked to its own copy of the C library in
/nix/store, so that running it proves the whole chain works. It also holds
units that are damaged in different ways, which cybrpk must refuse.

Everything here follows the published descriptions of the formats, and shares
no code with cybrpk, so the two check each other.
"""
import base64, hashlib, os, re, subprocess, struct, sys, shutil

out = sys.argv[1]
work = os.path.join(out, "work")
os.makedirs(os.path.join(out, "nar"))
os.makedirs(work)
ALPHABET = "0123456789abcdfghijklmnpqrsvwxyz"


def run(*words, **more):
    return subprocess.run(words, check=True, capture_output=True, **more).stdout


def nix32(data):
    """Nix's base 32: the whole thing as one number, lowest byte first."""
    number = int.from_bytes(data, "little")
    size = (len(data) * 8 + 4) // 5
    return "".join(ALPHABET[number >> (5 * i) & 31] for i in reversed(range(size)))


def word(data):
    data = data.encode() if isinstance(data, str) else data
    return struct.pack("<Q", len(data)) + data + b"\0" * (-len(data) % 8)


def nar(thing):
    """Archive a thing: ("file", bytes, runs), ("link", target) or a dict."""
    if isinstance(thing, dict):
        body = word("type") + word("directory")
        for name in sorted(thing, key=lambda n: n if isinstance(n, bytes) else n.encode()):
            body += word("entry") + word("(") + word("name") + word(name)
            body += word("node") + nar(thing[name]) + word(")")
    elif thing[0] == "link":
        body = word("type") + word("symlink") + word("target") + word(thing[1])
    else:
        body = word("type") + word("regular")
        if thing[2]:
            body += word("executable") + word("")
        body += word("contents") + word(thing[1])
    return word("(") + body + word(")")


def store_name(name, salt=""):
    return nix32(hashlib.sha256((name + salt).encode()).digest()[:20]) + "-" + name


# The key that signs this cache, and another that nobody should believe.
def new_key(name):
    path = os.path.join(work, name)
    run("openssl", "genpkey", "-algorithm", "ed25519", "-out", path)
    public = run("openssl", "pkey", "-in", path, "-pubout", "-outform", "DER")[-32:]
    return path, "test-1:" + base64.b64encode(public).decode()


def sign(key, message):
    with open(work + "/message", "w") as f:
        f.write(message)
    mark = run("openssl", "pkeyutl", "-sign", "-rawin", "-inkey", key, "-in", work + "/message")
    return "test-1:" + base64.b64encode(mark).decode()


good_key, good_public = new_key("good")
other_key, _ = new_key("other")
names = []


def publish(name, thing, needs=(), press="xz", key=None, listed=True, archive=None, change=lambda page: page,
            spoil=lambda data: data):
    """Put a unit in the cache. `change` edits its page after signing, and
    `spoil` damages its archive after its checksum is taken."""
    whole = archive if archive is not None else word("nix-archive-1") + nar(thing)
    checksum = "sha256:" + nix32(hashlib.sha256(whole).digest())
    needs = sorted(needs)
    message = "1;/nix/store/%s;%s;%d;%s" % (name, checksum, len(whole),
                                            ",".join("/nix/store/" + n for n in needs))
    data = spoil(whole)
    if press == "xz":
        data = run("xz", "-c", "-1", input=data)
    elif press == "zstd":
        data = run("zstd", "-c", "-q", input=data)
    address = "nar/" + nix32(hashlib.sha256(data).digest()) + ".nar" + {"xz": ".xz", "zstd": ".zst"}.get(press, "")
    with open(os.path.join(out, address), "wb") as f:
        f.write(data)
    page = ("StorePath: /nix/store/%s\nURL: %s\nCompression: %s\nFileSize: %d\nNarHash: %s\nNarSize: %d\n"
            "References: %s\nSig: other-1:AAAA\nSig: %s\n" % (
                name, address, press, len(data), checksum, len(whole), " ".join(needs), sign(key or good_key, message)))
    with open(os.path.join(out, name[:32] + ".narinfo"), "w") as f:
        f.write(change(page))
    if listed:
        names.append(name)
    return name


# A C library and a program that will only run if it is found in /nix/store.
with open(work + "/hello.c", "w") as f:
    f.write('#include <stdio.h>\nint main(int n, char **w) { FILE *f = fopen(DATA, "r"); char b[64];\n'
            'if (!f || !fgets(b, 64, f)) return 1; printf("%s, %s", n > 1 ? w[1] : "Hello", b); return 0; }\n')
found = run("ldd", "/bin/true").decode()
libc = re.search(r"libc\.so\.6 => (\S+)", found).group(1)
loader = re.search(r"(/\S*ld-linux\S+)", found).group(1)
glibc = store_name("glibc-2.42")
hello = store_name("hello-2.12.2")
data = store_name("hello-data-1")
run("cc", "-o", work + "/hello", work + "/hello.c", '-DDATA="/nix/store/%s/words"' % data,
    "-Wl,-rpath,/nix/store/%s/lib" % glibc, "-Wl,--dynamic-linker=/nix/store/%s/lib/ld.so" % glibc)
read = lambda path: open(path, "rb").read()
program = read(work + "/hello")

publish(glibc, {"lib": {"libc.so.6": ("file", read(libc), True), "ld.so": ("link", "ld-real.so"),
                        "ld-real.so": ("file", read(loader), True)}, b"bokm\xe5l": ("file", b"", False)},
        needs=[glibc], press="zstd")
# It needs nothing, and like some real pages, its page doesn't say so.
publish(data, {"words": ("file", b"world.\n", False), "empty": {}}, press="none",
        change=lambda p: re.sub(r"References: .*\n", "", p))
# The same name for another processor comes first, as it may in the real list.
arm = bytearray(program)
arm[18:20] = b"\xb7\0"
publish(store_name("hello-2.12.2", "arm"), {"bin": {"hello": ("file", bytes(arm), True)}})
publish(hello, {"bin": {"hello": ("file", program, True), "hi": ("link", "hello")}, "share": {}},
        needs=[hello, glibc, data])
publish(store_name("hello-2.12.2-man"), {})
publish(store_name("hello-wayland-1.0"), {})
publish(store_name("two-1.0"), {})
publish(store_name("two-2.0"), {})
publish(store_name("two-3.0-unstable-2026-01-01"), {})
publish(store_name("two-unstable-3"), {})

# Three with one name, as nixpkgs has: with a g before each program, standing alone with
# hardly anything in it, and the one that is meant.
for salt, has, needs in (("g", ["gplayerctl"], [glibc]), ("alone", ["play"], []), ("meant", ["playerctl"], [glibc])):
    unit = publish(store_name("playerctl-2.4", salt), {"bin": {n: ("file", b"#!/bin/sh\necho " + salt.encode() + b"\n", True) for n in has}}, needs=needs)
    if salt == "g":
        with open(os.path.join(out, "mistaken"), "w") as f:
            f.write(unit)

# For systems: one with a program that hello has too, and one that is replaced
# by a newer version in the second list of names.
publish(store_name("clash-1"), {"bin": {"hi": ("file", b"another", True), b"\xe5": ("file", b"", True)}})
publish(store_name("later-1"), {"bin": {"later": ("file", b"1", True)}})
later = publish(store_name("later-2"), {"bin": {"later": ("file", b"2", True)}}, listed=False)

# For a virtual machine: a shell and tools, if this computer has them in one
# program that needs nothing else.
try:
    busybox = read("/usr/bin/busybox" if os.path.exists("/usr/bin/busybox") else "/bin/busybox")
    tools = {name: ("link", "busybox") for name in "unzip od echo sort stat sh ls cat grep ps sleep uname mount touch dmesg stty id tty env mkdir cp chmod find head tail tr printf cat tar gzip xz readlink dirname wc ln mv rm test patch install sed realpath".split()}
    publish(store_name("busybox-1"), {"bin": {"busybox": ("file", busybox, True), **tools}})
except OSError:
    pass

# To build with: this computer's bash, which is started by its loader so that it finds its
# libraries, grep in the same way, as busybox's can't pass over what isn't text, and everything else from busybox.
if os.path.exists("/bin/bash"):
    bash = store_name("bash-5.3")
    with open(work + "/bash.c", "w") as f:
        f.write('#include <stdlib.h>\n#include <string.h>\n#include <unistd.h>\nint main(int n, char **w) { char **a = calloc(n + 8, sizeof *a); int i = 0;\n'
                'a[i++] = "ld.so"; a[i++] = "--library-path"; a[i++] = LIB; a[i++] = "--argv0"; a[i++] = w[0]; a[i++] = BASH;\n'
                'memcpy(a + i, w + 1, n * sizeof *a); execv(LD, a); return 126; }\n')
    grep = os.path.realpath(shutil.which("grep"))
    patchelf = shutil.which("patchelf")
    for name in ("bash", "grep", "patchelf"):
        run("cc", "-o", work + "/" + name, work + "/bash.c", '-DLIB="/nix/store/%s/lib:/nix/store/%s/lib"' % (bash, glibc), '-DBASH="/nix/store/%s/lib/%s"' % (bash, name),
            '-DLD="/nix/store/%s/lib/ld.so"' % glibc, "-Wl,-rpath,/nix/store/%s/lib" % glibc, "-Wl,--dynamic-linker=/nix/store/%s/lib/ld.so" % glibc)
    libs = dict(re.findall(r"(\S+) => (/\S+)", (run("ldd", "/bin/bash") + run("ldd", grep) + (run("ldd", patchelf) if patchelf else b"")).decode()))
    libs.pop("libc.so.6", None)
    publish(bash, {"bin": {"bash": ("file", read(work + "/bash"), True), "grep": ("file", read(work + "/grep"), True),
                           **({"patchelf": ("file", read(work + "/patchelf"), True)} if patchelf else {})},
                   "lib": {"bash": ("file", read("/bin/bash"), True), "grep": ("file", read(grep), True), **({"patchelf": ("file", read(patchelf), True)} if patchelf else {}), **{n: ("file", read(p), True) for n, p in libs.items()}}}, needs=[glibc, bash])
    # A library in two parts, of which the second says that it leads to the first.
    parted = publish(store_name("parted-3"), {"lib": {"libparted.so": ("file", b"", False)}})
    publish(store_name("parted-3-dev"), {"include": {"parted.h": ("file", b"", False)},
            "nix-support": {"propagated-build-inputs": ("file", b" /nix/store/" + parted.encode() + b"\n", False)}}, needs=[parted])
    # what programs with windows look for in a unit
    publish(store_name("setter-2"), {"share": {"gsettings-schemas": {"setter-2": {"glib-2.0": {"schemas": {"theirs.xml": ("file", b"", False)}}}}},
            "lib": {"gio": {"modules": {"keeps.so": ("file", b"", False)}}}})
    # A library that somebody else's program asks for.
    with open(work + "/say.c", "w") as f: f.write("int say(void) { return 7; }\n")
    run("cc", "-shared", "-nostdlib", "-Wl,-soname,libsay.so.1", "-o", work + "/libsay.so.1", work + "/say.c")
    publish(store_name("sayer-1.0"), {"lib": {"libsay.so.1.0": ("file", read(work + "/libsay.so.1"), True), "libsay.so.1": ("link", "libsay.so.1.0")}})
    # What programs in JavaScript are built with, as far as it takes to see that each step is asked for, in its order and with
    # what it needs. They put down what they were asked, and what of the libraries they could find.
    publish(store_name("nodejs-24.0.0"), {"bin": {
        "node": ("file", b'''#!/bin/sh
case "$*" in *files.map*) echo index.js; echo deep/more.js;; *p.bin*) echo "scripted index.js";; *p.name*) echo @some/scripted;; *p.man*) ;; esac
''', True),
        "npm": ("file", b'''#!/bin/sh
echo "$*" >> /build/tmp/asked
case "$1" in
    ci) mkdir -p node_modules; cat "$npm_config_cache"/_cacache/content-v2/*/*/*/* > node_modules/all; cp package-lock.json node_modules/lock; printf '#!/usr/bin/env node\\n' > node_modules/tool; chmod +x node_modules/tool;;
    pack) echo "[]";;
    prune) cp /build/tmp/asked node_modules/asked;;
esac
''', True)}})
    publish(store_name("yarn-1.0.0"), {"bin": {"yarn": ("file", b'''#!/bin/sh
echo "$*" >> /build/tmp/asked
case "$1" in install) mkdir -p node_modules; cat /build/yarn/*.tgz > node_modules/all; cp yarn.lock node_modules/lock;; esac
''', True)}})
    # cargo and git put down how they were asked too, and git where it would have gone.
    publish(store_name("cargo-1.0.0"), {"bin": {"cargo": ("file", b'''#!/bin/sh
echo "cargo $*, $CARGO_NET_GIT_FETCH_WITH_CLI" >> /build/tmp/asked
git -C there fetch --force here
''', True)}})
    publish(store_name("git-minimal-1.0.0"), {"bin": {"git": ("file", b'''#!/bin/sh
echo "git $*" >> /build/tmp/asked
''', True)}})
    # .NET, which puts down what it was asked and makes one program and one library. What it runs with is another unit.
    publish(store_name("dotnet-sdk-wrapped-10.0.100"), {"share": {"dotnet": {}}, "bin": {"dotnet": ("file", b'''#!/bin/sh
[ "$1" != sln ] || exit 1
echo "$*" >> /build/tmp/asked
[ "$1" != restore ] || { cat *u*et.*onfig > /build/tmp/config; ls "$NUGET_FALLBACK_PACKAGES"* > /build/tmp/libraries; }
if [ "$1" = publish ]; then
    while [ "$1" != --output ]; do shift; done
    mkdir -p "$2"; printf '#!/bin/sh\\necho "with $DOTNET_ROOT"\\n' > "$2/Netted"; echo library > "$2/Netted.dll"; chmod +x "$2/Netted" "$2/Netted.dll"
    cp /build/tmp/asked /build/tmp/config /build/tmp/libraries "$2"
fi
''', True)}})
    publish(store_name("dotnet-runtime-wrapped-10.0.0"), {"share": {"dotnet": {}}, "bin": {}})
    # Maven, which fetches something where it is told to, or uses what is there.
    publish(store_name("maven-3.0.0"), {"bin": {"mvn": ("file", b'''#!/bin/sh
for i; do case "$i" in -Dmaven.repo.local=*) repo=${i#*=};; esac; done
case " $* " in
    *" -o "*) mkdir target; { echo "$JAVA_HOME $*"; cat "$repo/fetched"; } > target/made;;
    *) mkdir -p "$repo"; echo library > "$repo/fetched"; echo today > "$repo/_remote.repositories";;
esac
''', True)}})
    publish(store_name("jdk_headless-21.0.1"), {"bin": {}})
    # For an AppImage: what opens one, which puts down where it was told to begin, and what a program is shown another system by.
    publish(store_name("squashfs-tools-4"), {"bin": {"unsquashfs": ("file", b'''#!/bin/sh
while [ $# -gt 1 ]; do case "$1" in -d) to=$2;; -o) at=$2;; esac; shift; done
mkdir "$to"; echo "from $at" > "$to/AppRun"; echo Exec=AppRun > "$to/it.desktop"
''', True)}})
    publish(store_name("libarchive-3"), {"bin": {}})
    publish(store_name("bubblewrap-1"), {"bin": {"bwrap": ("file", ("#!/nix/store/%s/bin/bash\necho \"$@\"\n" % bash).encode(), True)}}, needs=[bash])
    # Two of one name, where the older is what is meant.
    for name in ("openjdk-8u5-b1", "openjdk-81.0", "webkitgtk-2.0+abi=4.1", "webkitgtk-2.0+abi=6.0"): publish(store_name(name), {})
    for name in ("icu-78.1", "openssl-3.5.0", "zlib-1.3", "unzip-6.0", "gcc-15.0.0", "gcc-15.0.0-lib"):
        publish(store_name(name), {"bin": {"unzip": ("file", b"#!/bin/sh\nexec busybox unzip \"$@\"\n", True)} if name.startswith("unzip") else {}, "lib": {}})
    # Python: this computer's, started by its loader too, with as much of its library as is used here. What nixpkgs
    # builds programs in Python with is stood in for by a few lines each, which do the same to an easy one.
    import sysconfig
    snake = store_name("python3-3.14.0")
    real, lib = os.path.realpath(sys.executable), sysconfig.get_path("stdlib")
    line = "lib/python%d.%d" % sys.version_info[:2]
    run("cc", "-o", work + "/python", work + "/bash.c", '-DLIB="/nix/store/%s/lib:/nix/store/%s/lib"' % (snake, glibc), '-DBASH="/nix/store/%s/lib/python"' % snake,
        '-DLD="/nix/store/%s/lib/ld.so"' % glibc, "-Wl,-rpath,/nix/store/%s/lib" % glibc, "-Wl,--dynamic-linker=/nix/store/%s/lib/ld.so" % glibc)
    def folder(place):
        found = {}
        for n in os.listdir(place):
            p = place + "/" + n
            if os.path.isdir(p) and not n.startswith("config-") and n not in "test tests idlelib tkinter lib2to3 ensurepip site-packages dist-packages pydoc_data turtledemo __pycache__".split(): found[n] = folder(p)
            elif n.endswith(".py"): found[n] = ("file", read(p).replace(b'"dist-packages"', b'"site-packages"').replace(b"'dist-packages'", b"'site-packages'") if n == "site.py" else read(p), False)
        return found
    whole = folder(lib)
    whole["lib-dynload"] = {n: ("file", read(lib + "/lib-dynload/" + n), True) for n in os.listdir(lib + "/lib-dynload") if n.startswith(("zlib", "binascii", "_struct", "math", "_random", "_bisect", "_sha", "_md5", "_blake", "select", "_posixsubprocess", "fcntl", "_datetime", "_opcode"))}
    libs = dict(re.findall(r"(\S+) => (/\S+)", run("ldd", real).decode()))
    libs.pop("libc.so.6", None)
    publish(snake, {"bin": {"python3": ("file", read(work + "/python"), True)},
                    "lib": {"python": ("file", read(real), True), line.split("/")[1]: whole, **{n: ("file", read(p), True) for n, p in libs.items()}}}, needs=[glibc, snake])
    def module(name, files, needs=()):
        unit = store_name("python3.14-" + name)
        publish(unit, {"lib": {line.split("/")[1]: {"site-packages": files}},
                       "nix-support": {"propagated-build-inputs": ("file", " ".join("/nix/store/" + n for n in [*needs, snake]).encode(), False)}}, needs=[*needs, snake])
        return unit
    code = lambda words: ("file", words.encode(), False)
    said = lambda name, version, more="": {"METADATA": code("Metadata-Version: 2.1\nName: %s\nVersion: %s\n%s" % (name, version, more))}
    module("build-1", {"build": {"__init__.py": code(""), "__main__.py": code('''
import os, sys, zipfile, configparser
said = configparser.ConfigParser(); said.read("pyproject.toml")
name, version = (said["project"][k].strip('"') for k in ("name", "version"))
os.makedirs("dist", exist_ok=True)
with zipfile.ZipFile("dist/%s-%s-py3-none-any.whl" % (name, version), "w") as z:
    z.write(name + ".py")
    needs = "".join("Requires-Dist: %s\\n" % n.strip(' "') for n in said["project"]["dependencies"].strip("[]").split(","))
    z.writestr("%s-%s.dist-info/METADATA" % (name, version), "Metadata-Version: 2.1\\nName: %s\\nVersion: %s\\n%s" % (name, version, needs))
''')}})
    module("installer-1", {"installer": {"__init__.py": code(""), "__main__.py": code('''
import os, sys, zipfile
at = sys.argv[sys.argv.index("--prefix") + 1]
place = "%s/lib/python%d.%d/site-packages" % (at, *sys.version_info[:2])
with zipfile.ZipFile(sys.argv[-1]) as z: z.extractall(place)
name = os.path.basename(sys.argv[-1]).split("-")[0]
os.makedirs(at + "/bin", exist_ok=True)
with open(at + "/bin/" + name, "w") as f: f.write("#!%s\\n# -*- coding: utf-8 -*-\\nimport sys\\nfrom %s import main\\nmain()\\n" % (sys.executable, name))
os.chmod(at + "/bin/" + name, 0o755)
''')}})
    module("wheel-1", {"wheel": {"__init__.py": code(""), "__main__.py": code('''
import os, sys, zipfile
if sys.argv[1] == "unpack":
    with zipfile.ZipFile(sys.argv[4]) as z: z.extractall(sys.argv[3] + "/" + os.path.basename(sys.argv[4])[:-len("-py3-none-any.whl")])
else:
    at = sys.argv[2]
    with zipfile.ZipFile(os.path.basename(at) + "-py3-none-any.whl", "w") as z:
        for d, _, files in os.walk(at):
            for f in files: z.write(d + "/" + f, os.path.relpath(d + "/" + f, at))
''')}})
    module("packaging-1", {"packaging": {"__init__.py": code(""), "requirements.py": code('''
import re
class Requirement:
    def __init__(self, said):
        self.name, self.specifier = re.match(r"([\\w.-]+)(.*)", said).groups()
        self.marker, self.specifier = None, Specifier(self.specifier)
class Specifier(str):
    def contains(self, version, prereleases): return not self or self == "==" + version
''')}})
    deeper = module("deeper-1", {"deeper.py": code("word = 'found'\n"), "deeper-1.dist-info": said("deeper", "1")})
    module("teller-2", {"teller.py": code("import deeper\ndef tell(): return 'teller ' + deeper.word\n"), "teller-2.dist-info": said("teller", "2", "Requires-Dist: deeper\n")}, needs=[deeper])
    # something that needs it
    publish(store_name("parter-1"), {"bin": {"parter": ("file", parted.encode(), True)}}, needs=[parted])

# What the kernel asks for its parts: here one that has none.
publish(store_name("kmod-34"), {"bin": {"modprobe": ("file", b"#!/bin/sh\nexit 1\n", True)}})

# A unit in two parts, with its programs in the second.
publish(store_name("split-1.0"), {"lib": {}})
publish(store_name("split-0.3"), {"lib": {}})      # unrelated, with the same name
publish(store_name("split-1.0-bin"), {"bin": {"split": ("file", b"", True)}}, needs=[store_name("split-1.0")])

# The same names as in the real list, where the newest number is something else: a
# module for some language, and a stand-in with a standard's number for its version.
publish(store_name("bus-4.1"), {"lib": {}})
publish(store_name("bus-1.16.4"), {"bin": {"bus": ("file", b"", True)}})
publish(store_name("bus-1.16.4-dev"), {})
publish(store_name("procs-1003.1-2008"), {"bin": {}})
publish(store_name("procs-4.0.7"), {"bin": {}})
# One whose programs are in another part than what a setting points to.
publish(store_name("zones-1"), {"share": {"zone": ("file", b"noon", False)}})
publish(store_name("zones-1-bin"), {"bin": {"zdump": ("file", b"", True)}})
# One made three times: with a card maker's libraries, with less in it, and as usual. And
# one for another C library, which is smaller than any.
gpu = publish(store_name("gpu-1"), {"big": ("file", b"x" * 9000000, False)})
extra = publish(store_name("extra-1"), {"some": ("file", b"y" * 400000, False)})
musl = publish(store_name("musl-1.2.5"), {"lib": {"libc.so": ("file", read(libc), True)}})
for salt, needs, what in (("gpu", [glibc, extra, gpu], b"heavy"), ("less", [glibc], b"less"),
                          ("", [glibc, extra], b"usual"), ("musl", [musl], b"musl")):
    publish(store_name("fox-1", salt), {"bin": {"fox": ("file", b"#!/bin/sh\necho " + what + b"\n", True)}}, needs=needs)

# Units that describe services of their own, as systemd has it.
tended = store_name("tended-1")
at = "/nix/store/%s" % tended
unit_file = lambda text: ("file", text.replace("@out@", at).encode(), False)
publish(tended, {
    "bin": {"tended": ("file", b"#!/bin/sh\nexec sleep 1000\n", True)},
    "libexec": {"helper": ("file", b"", True)},
    "etc": {"systemd": {"system": {"tended.service": ("link", "/nix/store/%s/lib/systemd/system/tended.service" % tended)}}},
    "lib": {
        "sysusers.d": {"tended.conf": unit_file("#Type Name\nu tended - \"Who tends\" /var/lib/tended\ng tenders -\nm tended tenders\n")},
        "tmpfiles.d": {"tended.conf": unit_file("d /run/tended 0750 tended tenders - -\nL+ /run/tended/link - - - - /etc/x\nr /run/old\n")},
        "systemd": {"system": {
            "tended.service": unit_file("""
[Unit]
Description=Something
After=network-online.target other.service dbus.service
ConditionPathExists=!/etc/no-tending
[Service]
Type=notify
# in the middle
ExecStartPre=-/usr/bin/helper --one "two  three" 'f\\x41 $$x' ; +/bin/sh -c "echo %%p is %p"
ExecStart=@@out@/bin/tended called-this \\
    # still in the middle
    --config /etc/%N.conf ${EXTRA} $MORE
ExecStop=tended --stop
Environment="A=b c" D=%t/e
Environment=F=1
EnvironmentFile=-/etc/tended.env
Restart=on-failure
RestartSec=1min 500ms
TimeoutStopSec=20
KillMode=mixed
KillSignal=SIGINT
User=tended
SupplementaryGroups=audio tenders
StateDirectory=tended tended/more
StateDirectoryMode=0700
MemoryMax=1G
CPUQuota=150%
LimitNOFILE=1024:4K
UMask=0077
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes
PrivateUsers=yes
RestrictNamespaces=user net
SystemCallFilter=@system-service
SystemCallFilter=~@privileged @resources
CapabilityBoundingSet=
AmbientCapabilities=CAP_NET_RAW
WatchdogSec=30
StandardOutput=journal
[Install]
WantedBy=multi-user.target
"""),
            "tended.service.d": {"more.conf": unit_file("[Service]\nEnvironment=\nEnvironment=ONLY=this\n")},
            "tended.socket": unit_file("[Socket]\nListenStream=/run/tended.sock\nSocketMode=0660\nSocketGroup=tenders\nListenDatagram=127.0.0.1:99\n"),
            "each@.service": unit_file("[Unit]\nRequires=tended.service\n[Service]\nExecStart=@out@/bin/tended %i %I %n %p\n"),
            "once.service": unit_file("[Service]\nType=oneshot\nExecStart=@out@/bin/tended a\nExecStart=@out@/bin/tended b\nRemainAfterExit=yes\n"),
            "talks.service": unit_file("[Service]\nBusName=org.mondas.talks\nExecStart=@out@/bin/tended\nSockets=tended.socket\n"),
            "rooted.service": unit_file("[Service]\nRootDirectory=/srv\nExecStart=@out@/bin/tended\n"),
            "gone.service": unit_file("[Service]\nExecStart=@out@/bin/gone\n"),
            "odd.service": unit_file("[Service]\nType=odd\nExecStart=@out@/bin/tended\n"),
        }}},
    "share": {"dbus-1": {"system.d": {"talks.conf": ("file", b"<busconfig/>", False)}}},
})

publish(store_name("nss-cacert-1"), {"etc": {"ssl": {"certs": {"ca-bundle.crt": ("file", b"a certificate\n", False)}}}})

# Units that must be refused.
plain = {"a": ("file", b"plain", False)}
publish(store_name("forged-1"), plain, key=other_key)
publish(store_name("unsigned-1"), plain, change=lambda p: re.sub(r"Sig: .*\n", "", p))
publish(store_name("resized-1"), plain, change=lambda p: re.sub(r"NarSize: .*", "NarSize: 7", p))
publish(store_name("needy-1"), plain, change=lambda p: p.replace("References: ", "References: " + hello))
publish(store_name("hidden-1"), plain, needs=[data], change=lambda p: re.sub(r"References: .*\n", "", p))
publish(store_name("repeated-1"), plain, change=lambda p: p + "References: \n")
publish(store_name("spoiled-1"), plain, spoil=lambda d: d.replace(b"plain", b"PLAIN"))
publish(store_name("cut-1"), plain, spoil=lambda d: d[:-8])
publish(store_name("address-1"), plain, change=lambda p: p.replace("URL: nar/", "URL: ../nar/"))
publish(store_name("swapped-1"), plain, change=lambda p: open(os.path.join(out, hello[:32] + ".narinfo")).read())
publish(store_name("missing-1"), plain, needs=[store_name("nowhere-1")])


def raw(*entries):
    """An archive with names that a proper one could never hold."""
    body = word("(") + word("type") + word("directory")
    for name, thing in entries:
        body += word("entry") + word("(") + word("name") + word(name) + word("node") + nar(thing) + word(")")
    return word("nix-archive-1") + body + word(")")


evil = ("file", b"evil", False)
publish(store_name("climber-1"), None, archive=raw(("..", evil)))
publish(store_name("slasher-1"), None, archive=raw(("a/../../b", evil)))
publish(store_name("linker-1"), None, archive=raw(("a", ("link", "/tmp")), ("a", {"b": evil})))
publish(store_name("trailer-1"), None, archive=word("nix-archive-1") + nar(plain) + word("more"))
publish(store_name("hollow-1"), None, archive=word("nix-archive-1") + word("("))

listing = "".join("/nix/store/%s\n" % n for n in names)
with open(out + "/store-paths.xz", "wb") as f:
    f.write(run("xz", "-c", input=listing.encode()))
listing = listing.replace(store_name("later-1"), later)
with open(out + "/newer.xz", "wb") as f:
    f.write(run("xz", "-c", input=listing.encode()))
with open(out + "/key", "w") as f:
    f.write(good_public)
