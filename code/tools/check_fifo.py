"""Lab6 FIFO check (2410878). Run with python3 tools/check_fifo.py on Linux."""
from pathlib import Path
import shutil
import subprocess
import tempfile


def prepare(root, tmp):
    dst = tmp / "lab6"
    shutil.copytree(root, dst, ignore=shutil.ignore_patterns(".git", "obj", "bin", "__pycache__"))
    sched = dst / "kern/schedule/sched.c"
    source = sched.read_text(encoding="utf-8")
    old = "sched_class = &default_sched_class;"
    if source.count(old) != 1:
        raise SystemExit("Unexpected sched_init binding; check the source first.")
    sched.write_text(source.replace(old, "sched_class = &fifo_sched_class;"), encoding="utf-8")
    return dst


def check(log):
    lines = log.splitlines()
    for marker in ("sched class: FIFO_scheduler", "init check memory pass.",
                   "all user-mode processes have quit."):
        if marker not in lines:
            raise ValueError("Missing: " + marker)
    if "panic" in log.lower():
        raise ValueError("Kernel or user panic")
    events = iter(line for line in lines if line.startswith("FIFO "))

    def take(expected, fields=0):
        line = next(events, "")
        parts = line.split()
        if len(parts) != len(expected.split()) + fields or parts[:len(expected.split())] != expected.split():
            raise ValueError(f"Expected {expected}, got {line!r}")
        return list(map(int, parts[len(expected.split()):]))

    for group, durations in enumerate(((100, 100, 100), (200, 40, 80))):
        rows = []
        for i, duration in enumerate(durations):
            take(f"FIFO begin {group} {i}")
            response, turnaround = take(f"FIFO end {group} {i}", 2)
            if response < 0 or turnaround - response < duration:
                raise ValueError("Invalid elapsed time")
            rows.append((response, turnaround))
        print(f"Group {group}: mean response {sum(r for r,t in rows)/3:.2f} ms, "
              f"mean turnaround {sum(t for r,t in rows)/3:.2f} ms")
    for action in ("yield", "resume"):
        for i in range(3):
            take(f"FIFO {action} {i}")
    take("FIFO done")
    if next(events, None) is not None:
        raise ValueError("Extra FIFO events")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        dst = prepare(Path(__file__).resolve().parents[1], Path(tmp))
        subprocess.run(["make", "build-fifotest"], cwd=dst, check=True)
        # The kernel idles after init finishes. Bound the run even on a hang.
        cmd = ["qemu-system-riscv64", "-machine", "virt", "-nographic", "-bios", "default",
               "-device", "loader,file=bin/ucore.img,addr=0x80200000"]
        with subprocess.Popen(cmd, cwd=dst, stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as vm:
            try:
                out, _ = vm.communicate(timeout=12)
            except subprocess.TimeoutExpired:
                vm.kill()
                out, _ = vm.communicate()
        log = out.decode(errors="replace")
        print(log)
        check(log)
        print("FIFO checks passed")


if __name__ == "__main__":
    main()
