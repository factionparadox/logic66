#!/usr/bin/env python3
"""Checks scribe, by speaking to it as syslog and systemd's own library do."""

import fcntl
import os
import socket
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIBE = os.path.join(HERE, "..", "scribe")
good = bad = 0


def says(what, path, data, expected, send=None):
    """This, said to that socket, has to add exactly those lines."""
    global good, bad
    before = open(log).read() if os.path.exists(log) else ""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    s.connect(path)
    send(s) if send else s.send(data)
    found = ""
    for _ in range(50):
        found = (open(log).read() if os.path.exists(log) else "")[len(before):]
        if found:
            break
        time.sleep(0.02)
    good += found == expected
    bad += found != expected
    if found != expected:
        print(f"WRONG  {what}\n       {found!r}")


def by_file(s):
    """How a message goes that is too long for the socket: in a file that nobody can change any more."""
    fd = os.memfd_create("journal", os.MFD_ALLOW_SEALING)
    os.write(fd, b"PRIORITY=6\nMESSAGE=long one\n")
    fcntl.fcntl(fd, 1033, 15)
    s.sendmsg([b""], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, struct.pack("i", fd))])


def main():
    journal = "/run/systemd/journal/socket"
    says("syslog", "/dev/log", b"<30>Dec 24 20:33:08 tended[12]: Endpoint registered\0", "Endpoint registered\n")
    says("with no name", "/dev/log", b"<30>it: went well: yes\n", "went well: yes\n")
    says("nothing before it", "/dev/log", b"just this", "just this\n")
    says("what isn't text", "/dev/log", b"<1>caf\xe9", "caf?\n")
    says("other letters", "/dev/log", "<1>x: Привет".encode(), "Привет\n")
    says("the journal", journal, b"PRIORITY=6\nCODE_FILE=a.c\nMESSAGE=Ready\nX=y\n", "Ready\n")
    says("two lines", journal, b"X\n" + struct.pack("<Q", 3) + b"a\nb\nMESSAGE\n" + struct.pack("<Q", 7) + b"one\ntwo\nY=1\n", "one\ntwo\n")
    says("a long one", journal, b"", "long one\n", by_file)


if os.getuid() or not os.path.exists(SCRIBE):
    print("scribe. Passed over: needs root")
    sys.exit(0)
if "inside" not in sys.argv:
    sys.exit(subprocess.run(["unshare", "-m", sys.executable, os.path.abspath(__file__), "inside"]).returncode)
for path in ("/run", "/dev"):
    subprocess.run(["mount", "-t", "tmpfs", "none", path], check=True)
os.mkdir("/run/ready")
parts = open("/proc/self/cgroup").read().strip().split("\n")[-1].split("/")
log = "/run/log/" + (parts[1] if len(parts) > 1 and parts[1] else "others")
scribe = subprocess.Popen([SCRIBE])
try:
    for _ in range(100):
        if os.path.exists("/run/ready/scribe"):
            break
        time.sleep(0.02)
    main()
finally:
    scribe.kill()
print(f"{good} passed, {bad} failed")
sys.exit(bad > 0)
