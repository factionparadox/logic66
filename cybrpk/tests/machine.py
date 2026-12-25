#!/usr/bin/env python3
"""Start the system in use in a virtual machine, and use it as a person would.

Usage: machine.py CYBRPK STEP...

Each step is KEYS@TEXT: press KEYS, then wait until TEXT is on the screen. TEXT
is a pattern. The last step must be one that turns the machine off. Ends with 0
if everything appeared.
"""
import os, pty, re, select, sys, time

pid, screen = pty.fork()
if pid == 0:
    os.execv(sys.argv[1], [sys.argv[1], "vm", "here"])
seen, new = b"", b""


def wait(pattern, limit):
    """Read until PATTERN appears, or the machine ends."""
    global seen, new
    end = time.time() + limit
    while time.time() < end:
        found = re.search(pattern, new)
        if found:
            new = new[found.end():]
            return True
        if select.select([screen], [], [], 0.2)[0]:
            try:
                more = os.read(screen, 9999)
            except OSError:
                return False
            seen += more
            new += more
    return False


good = True
for step in sys.argv[2:]:
    keys, text = step.split("@")
    time.sleep(1)                       # keys pressed too early go astray
    os.write(screen, keys.encode().decode("unicode_escape").encode())
    if not wait(text.encode(), 90):
        print("Never saw: " + text)
        good = False
        break
if good:                                # it should end by itself now
    wait(rb"\0never", 20)
else:
    os.write(screen, b"\x01x")
    time.sleep(1)
print(seen.decode(errors="replace").replace("\r", ""))
# The screen goes a moment before the program does.
done, status = os.waitpid(pid, os.WNOHANG)
for _ in range(50):
    if done:
        break
    time.sleep(0.1)
    done, status = os.waitpid(pid, os.WNOHANG)
if not done:
    print("It didn't end")
    os.kill(pid, 9)
sys.exit(0 if good and done and status == 0 else 1)
