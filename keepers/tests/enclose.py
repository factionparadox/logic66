#!/usr/bin/env python3
"""Checks enclose: what a service that it starts can see and do. It needs root, and a kernel
that lets it make places of its own, and otherwise passes that over."""

import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ENCLOSE = os.path.join(HERE, "..", "enclose")
good = bad = 0


def check(what, ok, found=""):
    global good, bad
    good += ok
    bad += not ok
    if not ok:
        print(f"WRONG  {what}\n       {found!r}")


def ran(lines, words=("t", "a program"), wait=10):
    """Run a service that is described by these lines, and give its code and what it said."""
    with open(place + "/t", "w") as f:
        f.write("\n".join(lines) + "\n")
    p = subprocess.run([ENCLOSE, *words], env={"ENCLOSE_FROM": place, "PATH": "/usr/bin:/bin", "HOME": "/"},
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=wait)
    return p.returncode, p.stdout.decode()


def sh(script, *lines):
    return ran([*lines, "start\t\t/bin/sh\t-c\t" + script])


def says(what, script, expected, *lines):
    code, out = sh(script, *lines)
    check(what, out.strip() == expected and code == 0, (code, out))


def main():
    says("it becomes the program", "echo $$HOME done", "/ done")
    check("what it ends with", sh("exit 7")[0] == 7)
    says("words are filled in", "echo ${A}-$$1", "one two-", "env\tA=one two")
    code, out = ran(["env\tA=one two", "start\t\t/bin/echo\t$A\t${A}\tx$A\t$$A"])
    check("a whole word becomes several", out == "one two one two x$A $A\n", out)
    code, out = ran(["env\tA=1", "start\t:\t/bin/echo\t$A"])
    check("unless it says not to", out == "$A\n", out)
    with open(place + "/env", "w") as f:
        f.write("# a\nB=2\n C=\"3 3\" \nD='4'\n")
    says("a file of settings", "echo $$B/$$C/$$D", "2/3 3/4", f"envfile\t{place}/env", "envfile\t-/not/there")
    check("which has to be there", sh("true", "envfile\t/not/there")[0] != 0)

    says("who it is", "id -u; id -g; echo $$HOME", "65534\n65534\n/nonexistent", "user\tnobody")
    says("its group", "id -g; id -G", "1\n1 2", "user\tnobody", "group\tdaemon", "groups\tbin")
    check("someone unknown", "nosuch. Not in /etc/passwd" in sh("true", "user\tnosuch")[1])

    says("its folders", "stat -c '%a %U %n' /run/tfold /var/lib/tkept; echo $$RUNTIME_DIRECTORY $$STATE_DIRECTORY",
         "750 nobody /run/tfold\n700 nobody /var/lib/tkept\n/run/tfold /var/lib/tkept",
         "user\tnobody", "folder\tRUNTIME_DIRECTORY\t/run/tfold\t488", "folder\tSTATE_DIRECTORY\t/var/lib/tkept\t448")
    open("/var/lib/tkept/file", "w").close()
    says("they follow whoever it runs as", "stat -c %U /var/lib/tkept/file", "daemon", "user\tdaemon", "folder\tSTATE_DIRECTORY\t/var/lib/tkept\t448")
    says("what has to be there", "stat -c '%a %U' /run/tmade; cat /run/tfile; echo; readlink /run/tlink", "700 daemon\nhello\n/etc",
         "make\td\t/run/tmade\t448\tdaemon\t\t", "make\tf\t/run/tfile\t420\t\t\thello", "make\tL\t/run/tlink\t\t\t\t/etc")

    says("limits", "ulimit -Sn; ulimit -Hn; umask; nice", "99\n111\n0077\n5", "limit\t7\t99\t111", "umask\t63", "nice\t5")
    says("in order", "echo b", "a\nb", "before\t\t/bin/echo\ta")
    check("what comes before has to go well", sh("echo b", "before\t\t/bin/false") == (1, "/bin/false. Ended with 1\n"), sh("echo b", "before\t\t/bin/false"))
    check("unless it may not", sh("echo b", "before\t-\t/bin/false")[0] == 0)
    code, out = ran(["once", "start\t\t/bin/echo\ta", "start\t\t/bin/echo\tb", "after\t\t/bin/echo\tc"])
    check("a few things to do", (code, out) == (0, "a\nb\nc\n"), out)
    code, out = ran(["once", "when\texists\tis\t/not/there", "start\t\t/bin/echo\ta"])
    check("nothing for it to do", code == 0 and "nothing for it to do" in out, out)
    code, out = ran(["once", "when\texists\tnot\t/not/there", "when\tfolder\tis\t/etc", "start\t\t/bin/echo\ta"])
    check("something for it to do", out == "a\n", out)
    code, out = ran(["start\t\t/not/there"])
    check("no such program", code != 0 and "No such file" in out, out)
    says("what it wants done to stop", "true", "")
    code, out = ran(["stop\t\t/bin/echo\tbye\t$FOO", "env\tFOO=now"], ("t", "stop"))
    check("stopping", out == "bye now\n", out)

    # Sockets that are opened first
    script = "echo $$LISTEN_FDS $$LISTEN_FDNAMES; test $$LISTEN_PID = $$$$ && echo mine; readlink /proc/self/fd/3 | cut -c1-6; stat -c %a /run/tsock"
    says("sockets", script, "2 one:two\nmine\nsocket\n660", "socket\t1\t/run/tsock\t432\t\t\tone", "socket\t1\t127.0.0.1:47111\t0\t\t\ttwo")

    # Being ready
    def ready_after(lines, wait=3):
        if os.path.exists("/run/ready/t"):
            os.remove("/run/ready/t")
        with open(place + "/t", "w") as f:
            f.write("\n".join(lines) + "\n")
        p = subprocess.Popen([ENCLOSE, "t", "x"], env={"ENCLOSE_FROM": place, "PATH": "/usr/bin:/bin"}, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        begun = time.time()
        while time.time() - begun < wait and not os.path.exists("/run/ready/t"):
            time.sleep(0.02)
        took = time.time() - begun
        there = os.path.exists("/run/ready/t")
        name = open(f"/proc/{p.pid}/comm").read().strip() if p.poll() is None else ""
        p.kill()
        out = p.stdout.read().decode()
        p.wait()
        return there, took, name, out
    tell = "import socket,os,time; time.sleep(0.4); s=socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM); s.connect(os.environ['NOTIFY_SOCKET']); s.send(b'STATUS=Up\\\\nREADY=1'); time.sleep(5)"
    there, took, name, out = ready_after(["ready\tnotify", "start\t\t/usr/bin/python3\t-c\t" + tell])
    check("it says when it is ready", there and 0.3 < took < 2 and name == "python3" and "Up" in out, (there, took, name, out))
    there, took, name, out = ready_after(["ready\tnotify", "start\t\t/bin/sleep\t9"], 1)
    check("and isn't until then", not there and name == "sleep")
    there, took, name, out = ready_after(["ready\texec", "after\t\t/bin/echo\tpid $MAINPID ${MAINPID}", "start\t\t/bin/sleep\t9"])
    check("what comes after", there and "pid $MAINPID " in out, out)
    there, took, name, out = ready_after(["ready\tforked", "start\t\t/bin/sh\t-c\tsleep 3 & exit 0"])
    check("one that goes into the background", there and name == "enclose-stays", (there, name, out))
    code, out = ran(["ready\tforked", "start\t\t/bin/sh\t-c\t(sleep 0.5; exit 5) & exit 0"])
    check("how that ends is known", code == 5, (code, out))
    begun = time.time()
    code, out = ran(["ready\texec", "watchdog\t300", "start\t\t/bin/sleep\t9"])
    check("one that is stuck is ended", code == -6 and time.time() - begun < 3 and "Nothing was heard" in out, (code, out))

    # What it may do
    show = "grep -E '^(CapEff|CapBnd|CapAmb|NoNewPrivs|Seccomp):' /proc/self/status | tr -s '\\\\t\\\\n' '  '"
    code, out = sh(show, "rights\tonly\tcap_chown\tcap_net_raw")
    check("fewer rights", "CapEff: 0000000000002001 CapBnd: 0000000000002001" in out, out)
    code, out = sh(show, "rights\tnot\tcap_chown")
    check("all but one right", not int(out.split("CapBnd: ")[1].split()[0], 16) & 1 and int(out.split("CapBnd: ")[1].split()[0], 16) & 2, out)
    code, out = sh(show, "user\tnobody", "rights\tonly\tcap_net_admin", "give\tcap_net_admin", "no-new")
    check("a right for someone else", "CapEff: 0000000000001000 CapBnd: 0000000000001000 CapAmb: 0000000000001000 NoNewPrivs: 1" in out, out)
    py = lambda code: "/usr/bin/python3 -c \"" + code + "\""
    says("which sockets", py("import socket\nfor f in (socket.AF_UNIX, socket.AF_INET, socket.AF_NETLINK):\n  try: socket.socket(f, socket.SOCK_DGRAM); print('yes')\n  except OSError as e: print(e.errno)").replace("\n", "\\n"),
         "yes\n97\nyes", "sockets\tonly\tAF_UNIX\tAF_NETLINK")
    says("which it may not", py("import socket\nfor f in (socket.AF_UNIX, socket.AF_INET):\n  try: socket.socket(f, socket.SOCK_DGRAM); print('yes')\n  except OSError as e: print(e.errno)").replace("\n", "\\n"),
         "yes\n97", "sockets\tnot\tAF_INET")
    says("no setuid files", "touch /tmp/ts; chmod 4755 /tmp/ts 2>/dev/null || echo no; chmod 700 /tmp/ts && echo yes; rm /tmp/ts", "no\nyes", "never\tsetuid")
    says("no names for the machine", "hostname x 2>/dev/null || echo no", "no", "calls\tnot\tsethostname")
    says("only what a service needs", "unshare -n true 2>/dev/null && echo yes; mount -t tmpfs x /mnt 2>/dev/null || echo no", "yes\nno", "calls\tonly\t@system-service")
    says("no places of its own", "unshare -m true 2>/dev/null || echo no; (echo child)", "no\nchild", "never\tplaces")

    # What it can see
    if subprocess.run(["unshare", "-m", "true"]).returncode:
        print("Passed over. This kernel gives no places of their own here")
        return
    says("only its own network", "tail -n +3 /proc/self/net/dev | cut -d: -f1 | tr -d ' '", "lo", "shut\tnetwork")
    says("its own /tmp", "ls /tmp; touch /tmp/x && echo yes", "yes", "shut\ttmp")
    says("few devices", "ls /dev | tr '\\\\n' ' '; echo x > /dev/null && echo ok", "fd full log null ptmx pts random shm stderr stdin stdout tty urandom zero ok", "shut\tdevices")
    says("homes that aren't there", "ls /root 2>&1 | grep -c .; ls /home | grep -c .; true", "0\n0", "home\tyes")
    says("what is hidden", "cat /etc/hostname | wc -c; ls /var/log | wc -l", "0\n0", "place\thide\t/etc/hostname", "place\thide\t/var/log", "place\thide\t-/not/there")
    says("what is only to be looked at", "touch /etc/tx 2>/dev/null || echo no; touch /var/tx && echo yes; rm /var/tx", "no\nyes", "system\tfull")
    says("nearly everything", "touch /var/tx 2>/dev/null || echo no; touch /var/lib/tkept/x && echo yes; touch /var/log/x && echo yes; echo > /dev/null; touch /run/tx 2>/dev/null || echo no",
         "no\nyes\nyes\nno", "system\tstrict", "folder\tSTATE_DIRECTORY\t/var/lib/tkept\t448", "place\twrite\t/var/log")
    says("something put elsewhere", "cat /mnt/hostname | head -c1 | wc -c; touch /mnt/x 2>/dev/null || echo no", "1\nno", "place\tshow\t/etc\t/mnt")
    says("settings of the kernel", "(echo 1 > /proc/sys/vm/swappiness) 2>/dev/null || echo no", "no", "shut\ttunables")
    code, out = sh("true", "place\tread\t/not/there")
    check("a place that isn't there", code != 0 and "/not/there. Isn't there" in out, out)
    says("a command with every right", "touch /etc/tx 2>/dev/null || echo no; rm -f /run/tx; true", "no", "before\t+\t/bin/touch\t/etc/tplus", "system\tstrict", "user\tnobody")
    check("was done outside", os.path.exists("/etc/tplus"))
    there, took, name, out = ready_after(["ready\texec", "system\tstrict", "home\tyes", "shut\tnetwork", "start\t\t/bin/sleep\t9"])
    check("ready from inside", there, out)
    says("all of it at once", "id -u; touch /x 2>/dev/null || echo no", "65534\nno", "user\tnobody", "system\tstrict", "home\tyes", "shut\ttmp", "shut\tdevices",
         "shut\tnetwork", "shut\tproc", "shut\ttunables", "shut\tlogs", "shut\tclock", "shut\tmodules", "shut\tgroups", "shut\thostname", "never\tplaces", "never\trealtime", "never\tpersonality",
         "never\tsetuid", "never\tcode", "rights\tonly", "no-new", "calls\tonly\t@system-service", "calls\tnot\t@privileged\t@resources", "sockets\tonly\tAF_UNIX")


if os.getuid() or not os.path.exists(ENCLOSE):
    print("enclose. Passed over: needs root")
    sys.exit(0)
if "inside" not in sys.argv:            # in a place of its own, so that nothing is left behind
    sys.exit(subprocess.run(["unshare", "-m", sys.executable, os.path.abspath(__file__), "inside"]).returncode)
for path in ("/run", "/var/lib", "/mnt"):
    subprocess.run(["mount", "-t", "tmpfs", "none", path], check=True)
shutil.copytree("/etc", "/run/etc", symlinks=True)
subprocess.run(["mount", "--bind", "/run/etc", "/etc"], check=True)
place = tempfile.mkdtemp(prefix="enclose-")
os.chmod(place, 0o755)
try:
    main()
finally:
    shutil.rmtree(place)
print(f"{good} passed, {bad} failed")
sys.exit(bad > 0)
