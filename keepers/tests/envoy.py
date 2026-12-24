#!/usr/bin/env python3
"""Checks envoy, on a bus of its own, by asking it things as programs do."""

import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ENVOY = os.path.join(HERE, "..", "envoy")
CONF = os.path.join(HERE, "..", "..", "modules", "bus.l66")
good = bad = 0


def check(what, ok, found=""):
    global good, bad
    good += ok
    bad += not ok
    if not ok:
        print(f"WRONG  {what}\n       {found!r}")


def ask(member, *words, at="/org/freedesktop/login1", of="org.freedesktop.login1.Manager", to="org.freedesktop.login1", user=0):
    p = subprocess.run(["dbus-send", "--system", "--print-reply", f"--dest={to}", at, f"{of}.{member}", *words],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, user=user)
    return p.stdout.decode().split("\n", 1)[-1] if p.returncode == 0 else p.stdout.decode()


def get(name, at="/org/freedesktop/login1", sort="Manager"):
    return ask("Get", f"string:org.freedesktop.login1.{sort}", f"string:{name}", at=at, of="org.freedesktop.DBus.Properties")


def request(name, wait):
    begun = time.time()
    while time.time() - begun < wait:
        if os.path.exists("/run/requests/=" + name):
            os.remove("/run/requests/=" + name)
            return time.time() - begun
        time.sleep(0.02)
    return None


# Holds something up, as programs do, and hears what is told to all: python has no library
# for this here, so it is said by hand.
HOLD = r"""
import socket, struct, sys, os, time
s = socket.socket(socket.AF_UNIX); s.connect('/run/dbus/system_bus_socket')
s.sendall(b'\0AUTH EXTERNAL ' + str(os.getuid()).encode().hex().encode() + b'\r\n'); s.recv(100)
s.sendall(b'NEGOTIATE_UNIX_FD\r\n'); s.recv(100); s.sendall(b'BEGIN\r\n')
n = 0
def pad(b, k): return b + b'\0' * (-len(b) % k)
def st(t): return struct.pack('<I', len(t)) + t.encode() + b'\0'
def call(to, at, of, what, sig, body):
    global n; n += 1; f = b''
    for code, kind, v in ((1, 'o', at), (2, 's', of), (3, 's', what), (6, 's', to)): f = pad(f, 8) + bytes([code, 1]) + kind.encode() + b'\0' + st(v)
    if sig: f = pad(f, 8) + bytes([8, 1]) + b'g\0' + bytes([len(sig)]) + sig.encode() + b'\0'
    s.sendall(pad(b'l\1\0\1' + struct.pack('<III', len(body), n, len(f)) + f, 8) + body)
call('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus', 'Hello', '', b'')
call('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus', 'AddMatch', 's', st("type='signal',sender='org.freedesktop.login1'"))
b = b''
for w in (sys.argv[1], 'tester', 'because', sys.argv[2]): b = pad(b, 4) + st(w)
call('org.freedesktop.login1', '/org/freedesktop/login1', 'org.freedesktop.login1.Manager', 'Inhibit', 'ssss', b)
fds = []
end = time.time() + float(sys.argv[3]); s.settimeout(0.05); seen = b''; ready = False
while time.time() < end:
    try: d, a, _, _ = s.recvmsg(65536, 1024)
    except TimeoutError: continue
    for l, t, v in a: fds += list(struct.unpack('i', v[:4]))
    if fds and not ready: print('held', flush=True); ready = True
    seen += d
    if b'PrepareFor' in seen and len(sys.argv) > 4: print('told', flush=True); time.sleep(float(sys.argv[4])); break
"""


def hold(what, mode, long, after=None):
    p = subprocess.Popen([sys.executable, "-c", HOLD, what, mode, str(long)] + ([str(after)] if after is not None else []), stdout=subprocess.PIPE)
    check(f"holding up {what}", p.stdout.readline() == b"held\n")
    return p


def main():
    check("it has its names", "true" in ask("NameHasOwner", "string:org.freedesktop.systemd1", at="/org/freedesktop/DBus", of="org.freedesktop.DBus", to="org.freedesktop.DBus"))
    out = ask("ListSessions")
    check("who is here", all(w in out for w in ('string "1"', "uint32 1000", 'string "kit"', 'string "seat0"', "/org/freedesktop/login1/session/_31")), out)
    check("whose that is", "/session/_31" in ask("GetSessionByPID", "uint32:1"))
    check("their state", 'string "active"' in get("State", "/org/freedesktop/login1/session/self", "Session"))
    check("their seat", 'string "seat0"' in get("Seat", "/org/freedesktop/login1/session/_31", "Session"))
    check("who they are", "uint32 1000" in get("User", "/org/freedesktop/login1/session/_31", "Session"))
    check("something it doesn't know", "UnknownProperty" in get("Nothing"))
    out = ask("GetAll", "string:org.freedesktop.login1.Session", at="/org/freedesktop/login1/session/_31", of="org.freedesktop.DBus.Properties")
    check("all of it", out.count("dict entry") == 13 and "/org/freedesktop/login1/user/_1000" in out and "/org/freedesktop/login1/seat/seat0" in out, out)
    out = ask("GetAll", "string:org.freedesktop.login1.Manager", of="org.freedesktop.DBus.Properties")
    check("all of the machine", out.count("dict entry") == 12 and "uint64 5000000" in out, out)
    out = ask("Introspect", of="org.freedesktop.DBus.Introspectable")
    check("what can be asked", 'method name="Inhibit"' in out and out.count('direction="in"') > 5, out)
    check("something it can't do", "UnknownMethod" in ask("FlushDevices"))
    check("turning off", 'string "yes"' in ask("CanPowerOff"))

    check("not just anyone", "AccessDenied" in ask("PowerOff", "boolean:false", user=65534) and request("off", 0.3) is None)
    ask("Suspend", "boolean:false", user=1000)
    check("asleep at once", (request("sleep-now", 2) or 9) < 1)
    open("/run/envoy/awake", "w").close()

    p = hold("sleep", "delay", 5, 0.5)
    out = ask("ListInhibitors")
    check("who holds it up", all(w in out for w in ('"sleep"', '"tester"', '"because"', '"delay"', "uint32 0")), out)
    check("and what", 'string "sleep"' in get("DelayInhibited"))
    open("/run/envoy/sleeping", "w").close()
    took = request("sleep-now", 3)
    check("they are told, and have their time", took and 0.4 < took < 2 and p.stdout.readline() == b"told\n", took)
    p.wait()
    check("nobody holds it up now", 'string ""' in get("DelayInhibited"))
    p = hold("sleep", "delay", 9, 9)
    ask("Suspend", "boolean:false")
    took = request("sleep-now", 8)
    check("but not for ever", took and 4 < took < 7, took)
    p.kill()
    p.wait()

    p = hold("idle:shutdown", "block", 9)
    check("the screen stays on", os.path.exists("/run/envoy/busy"))
    check("it isn't turned off", "BlockedByInhibitor" in ask("PowerOff", "boolean:false") and request("off", 0.3) is None)
    p.kill()
    p.wait()
    time.sleep(0.2)
    check("until that is over", not os.path.exists("/run/envoy/busy"))
    ask("Reboot", "boolean:false")
    check("restarting", request("restart", 2) is not None)

    ask("SetIdleHint", "boolean:true", at="/org/freedesktop/login1/session/_31", of="org.freedesktop.login1.Session", user=1000)
    check("nothing is being done", "boolean true" in get("IdleHint"))

    # What the bus asks systemd to start
    out = ask("Hi", at="/", of="org.mondas.gone", to="org.mondas.gone")
    check("a service that isn't there", "Mondas has no service that answers as gone.service" in out, out)


if os.getuid() or not os.path.exists(ENVOY) or not shutil.which("dbus-daemon"):
    print("envoy. Passed over: needs root, and dbus-daemon")
    sys.exit(0)
if "inside" not in sys.argv:
    sys.exit(subprocess.run(["unshare", "-m", sys.executable, os.path.abspath(__file__), "inside"]).returncode)
subprocess.run(["mount", "-t", "tmpfs", "none", "/run"], check=True)
for f in ("/run/dbus", "/run/requests", "/run/envoy", "/run/etc", "/run/services.d"):
    os.mkdir(f)
passwd = [l for l in open("/etc/passwd").read().split("\n") if l and ":x:1000:" not in l]
with open("/run/etc/passwd", "w") as f:
    f.write("\n".join(passwd) + "\nkit:x:1000:100::/home/kit:/bin/sh\n")
subprocess.run(["mount", "--bind", "/run/etc/passwd", "/etc/passwd"], check=True)
# The very rules that a system has
conf = open(CONF).read().split('"system-bus.conf" := """\n')[1].split('"""')[0]
conf = conf.replace("/system/dbus/system-services", "/run/services.d")
conf = conf.replace("<includedir>/system/dbus/system.d</includedir>", '<policy context="default"><allow send_destination="org.mondas.gone"/></policy>')
with open("/run/bus.conf", "w") as f:
    f.write("\n".join(l.strip() for l in conf.split("\n")))
with open("/run/services.d/gone.service", "w") as f:
    f.write("[D-BUS Service]\nName=org.mondas.gone\nExec=/bin/false\nUser=root\nSystemdService=gone.service\n")
bus = subprocess.Popen(["dbus-daemon", "--nofork", "--nopidfile", "--systemd-activation", "--config-file=/run/bus.conf"], stderr=subprocess.DEVNULL)
envoy = None
try:
    for _ in range(100):
        if os.path.exists("/run/dbus/system_bus_socket"):
            break
        time.sleep(0.02)
    envoy = subprocess.Popen([ENVOY])
    for _ in range(100):
        if os.path.exists("/run/envoy/ready"):
            break
        time.sleep(0.02)
    os.environ["DBUS_SYSTEM_BUS_ADDRESS"] = "unix:path=/run/dbus/system_bus_socket"
    main()
    check("it is still there", envoy.poll() is None)
finally:
    if envoy:
        envoy.kill()
    bus.kill()
print(f"{good} passed, {bad} failed")
sys.exit(bad > 0)
