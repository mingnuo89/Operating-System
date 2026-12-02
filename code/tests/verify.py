#!/usr/bin/env python3
"""Run inside the course container, from code/."""
import argparse
import os
from pathlib import Path
import selectors
import re
import subprocess
import time


def run_qemu(qemu, program, report):
    command = [qemu, "-machine", "virt", "-nographic", "-bios", "default",
               "-kernel", "bin/ucore.img", "-monitor", "none"]
    proc = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    output = bytearray()
    selector = selectors.DefaultSelector()
    selector.register(proc.stdout, selectors.EVENT_READ)
    try:
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            for key, _ in selector.select(0.1):
                data = os.read(key.fileobj.fileno(), 65536)
                if not data:
                    raise AssertionError(f"{program}: QEMU exited before completion")
                output.extend(data)
            if b"kernel panic" in output:
                raise AssertionError(f"{program}: kernel panic")
            if b"init check memory pass." in output:
                break
        else:
            raise AssertionError(f"{program}: boot or process completion timed out")
        text = output.decode(errors="replace")
        assert "[COW] all kernel checks PASS, no physical-page leak" in text
        assert "[COW] do_fork allocation failures" in text
        if program == "forktree":
            assert "I am '1111'" in text
        elif program != "testbss":
            assert f"{program} pass." in text, f"{program}: missing success marker"
        else:
            assert "testbss may pass." in text
        assert "user panic" not in text, f"{program}: user assertion failed"
        print(f"{program}: PASS", flush=True)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        selector.close()
        (report / f"{program}.log").write_bytes(output)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("programs", nargs="*", default=["cowtest", "exit", "forktest", "forktree", "testbss"])
    parser.add_argument("--qemu", default="qemu-system-riscv64")
    args = parser.parse_args()
    version = subprocess.check_output([args.qemu, "--version"], text=True).splitlines()[0]
    report = Path("../report/evidence") / ("qemu-" + re.search(r"version ([\d.]+)", version)[1])
    report.mkdir(parents=True, exist_ok=True)
    print(version, flush=True)
    (report / "summary.log").write_text(version + "\n")
    with (report / "build.log").open("w") as log:
        subprocess.run(["make", "clean"], stdout=log, stderr=subprocess.STDOUT, check=True)
        for program in args.programs:
            assert (Path("user") / f"{program}.c").is_file(), program
            subprocess.run(["make", "-j6", f"build-{program}", "DEFS+=-DLAB5_COW_TEST"],
                           stdout=log, stderr=subprocess.STDOUT, check=True)
            run_qemu(args.qemu, program, report)
            with (report / "summary.log").open("a") as summary:
                summary.write(f"{program}: PASS\n")


if __name__ == "__main__":
    main()
