#!/usr/bin/env python3
"""Runs the launcher for a test with a time limit, and says where it stopped when it goes past it.

  run_limited.py SECONDS HANGDIR COMMAND...

Exits with the command's code (128 + the signal when one ended it). Past SECONDS, writes every thread's stack (gdb, when
there is one; the kernel's state of each thread always) and what the launcher printed so far to HANGDIR/hang-N.txt, ends
the launcher and exits 124. The launcher ends with this script.
"""
import ctypes, os, signal, subprocess, sys

PR_SET_PDEATHSIG, PR_SET_PTRACER, ANY = 1, 0x59616D61, ctypes.c_ulong(-1)
libc = ctypes.CDLL(None)
parent = os.getpid()


def child():
    # the launcher must not outlive a killed test, and gdb (not its parent) may look at it (Yama)
    libc.prctl(PR_SET_PDEATHSIG, ctypes.c_ulong(signal.SIGKILL), 0, 0, 0)
    libc.prctl(PR_SET_PTRACER, ANY, 0, 0, 0)
    if os.getppid() != parent:
        os._exit(1)


def threads(pid):
    out = []
    for tid in sorted(os.listdir("/proc/%d/task" % pid), key=int):
        d = "/proc/%d/task/%s/" % (pid, tid)
        try:
            name, wchan = open(d + "comm").read().strip(), open(d + "wchan").read().strip()
            state = [l.split()[1] for l in open(d + "status") if l.startswith("State:")][0]
        except (OSError, IndexError):
            continue
        out.append("%s %s %s %s" % (tid, state, wchan or "-", name))
    return "\n".join(out)


def stacks(pid):
    try:
        return subprocess.run(["gdb", "-nx", "-batch", "-p", str(pid), "-ex", "set pagination off",
                               "-ex", "thread apply all bt 48"], stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90,
                              env=dict(os.environ, DEBUGINFOD_URLS="")).stdout.decode(errors="replace")
    except (OSError, subprocess.TimeoutExpired) as e:
        return "no gdb stacks: %s\n" % e


def printed(fd):
    try:
        path = os.readlink("/proc/self/fd/%d" % fd)
        return open(path, errors="replace").read()[-20000:] if os.path.isfile(path) else "(%s)\n" % path
    except OSError as e:
        return "(%s)\n" % e


def report(p, limit, hangdir, cmd):
    os.makedirs(hangdir, exist_ok=True)
    n = 1
    while True:
        try:
            f = open(os.path.join(hangdir, "hang-%d.txt" % n), "x")
            break
        except FileExistsError:
            n += 1
    with f:
        f.write("not done after %g s: %s\n" % (limit, " ".join(cmd)))
        for k in sorted(os.environ):
            if k.startswith(("MLXR_LAUNCHER_", "FAKE_")):
                f.write("  %s=%s\n" % (k, os.environ[k]))
        f.write("\n-- threads (id, state, waits in, name)\n%s\n" % threads(p.pid))
        f.write("\n-- stacks\n%s" % stacks(p.pid))
        for name, fd in (("stdout", 1), ("stderr", 2)):
            f.write("\n-- %s so far\n%s" % (name, printed(fd)))
    return f.name


def main():
    limit, hangdir, cmd = float(sys.argv[1]), sys.argv[2], sys.argv[3:]
    p = subprocess.Popen(cmd, preexec_fn=child)
    try:
        rc = p.wait(limit)
    except subprocess.TimeoutExpired:
        name = report(p, limit, hangdir, cmd)
        p.kill()
        p.wait()
        print("run_limited: the launcher was not done after %g s, see %s" % (limit, name), file=sys.stderr)
        return 124
    return rc if rc >= 0 else 128 - rc


sys.exit(main())
