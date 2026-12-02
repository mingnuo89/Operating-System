#!/usr/bin/env python3
"""Capture QEMU 4.1.1 translation and execution with host and guest GDBs."""
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import time


def main():
    qemu = sys.argv[1] if len(sys.argv) == 2 else "/tmp/lab5-qemu/qemu-4.1.1/riscv64-softmmu/qemu-system-riscv64"
    subprocess.run(["make", "clean"], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["make", "build-exit"], check=True, stdout=subprocess.DEVNULL)
    user_asm = subprocess.check_output(["riscv64-unknown-elf-objdump", "-d", "obj/__user_exit.out"], text=True)
    fork_asm = user_asm.split("<sys_fork>:", 1)[1].split("\n\n", 1)[0]
    match = re.search(r"^\s*([0-9a-f]+):.*\becall\b", fork_asm, re.M)
    if match is None:
        match = re.search(r"^\s*([0-9a-f]+):.*\becall\b", user_asm, re.M)
    assert match is not None, "no user ecall instruction found"
    ecall = int(match[1], 16)
    kernel_asm = subprocess.check_output(["riscv64-unknown-elf-objdump", "-d", "bin/kernel"], text=True)
    trapret = kernel_asm.split("<__trapret>:", 1)[1].split("<forkrets>:", 1)[0]
    sret = int(re.search(r"^\s*([0-9a-f]+):.*\bsret\b", trapret, re.M)[1], 16)
    report = Path("../report/evidence/tcg")
    report.mkdir(parents=True, exist_ok=True)
    host_script = report / "host.gdb"
    host_script.write_text(f"""set pagination off
set confirm off
set startup-with-shell off
handle SIGPIPE nostop noprint pass
handle SIGUSR1 nostop noprint pass
break trans_ecall if ctx->base.pc_next == {ecall:#x}
commands
silent
printf "[HOST translate ecall] guest_pc=%#lx\\n", ctx->base.pc_next
bt 7
disable 1
continue
end
break helper_raise_exception if env->pc == {ecall:#x} && exception == 8 && env->gpr[10] == 2
commands
silent
printf "[HOST execute ecall] pc=%#lx priv=%lu syscall_a0=%lu exception=%u\\n", env->pc, env->priv, env->gpr[10], exception
bt 5
disable 2
continue
end
break trans_sret if ctx->base.pc_next == {sret:#x}
commands
silent
printf "[HOST translate sret] guest_pc=%#lx\\n", ctx->base.pc_next
bt 7
disable 3
continue
end
break helper_sret if env->sepc == {ecall + 4:#x} && (env->mstatus & 0x100) == 0 && env->gpr[10] > 0
commands
silent
printf "[HOST execute sret] sepc=%#lx priv=%lu mstatus=%#lx result_a0=%lu\\n", env->sepc, env->priv, env->mstatus, env->gpr[10]
bt 5
disable 4
continue
end
run
""")
    guest_script = report / "guest.gdb"
    guest_script.write_text(f"""set pagination off
set confirm off
set tcp auto-retry on
set tcp connect-timeout 10
file bin/kernel
target remote :1236
add-symbol-file obj/__user_exit.out
hbreak *{ecall:#x} if $a0 == 2
continue
printf "[GUEST before ecall]\\n"
x/i $pc
info registers pc a0 a1 sp
delete 1
hbreak __alltraps
continue
printf "[GUEST after ecall]\\n"
info registers pc sepc scause sstatus stvec
delete 2
hbreak *{sret:#x} if $sepc == {ecall + 4:#x} && ($sstatus & 0x100) == 0
continue
printf "[GUEST before sret]\\n"
x/i $pc
info registers pc sepc scause sstatus a0
delete 3
hbreak *{ecall + 4:#x}
continue
printf "[GUEST returned to user]\\n"
x/i $pc
info registers pc a0 sp
detach
quit
""")
    pidfile = report / "qemu.pid"
    pidfile.unlink(missing_ok=True)
    command = ["gdb", "-q", "-batch", "-x", str(host_script), "--args", qemu,
               "-machine", "virt", "-nographic", "-bios", "default", "-kernel", "bin/ucore.img",
               "-serial", f"file:{report}/console.log", "-monitor", "none", "-pidfile", str(pidfile),
               "-S", "-gdb", "tcp:127.0.0.1:1236", "-d", "in_asm,op,out_asm",
               "-dfilter", f"0x800000..0x900000,{sret:#x}..{sret + 4:#x}", "-D", f"{report}/translation.log"]
    with (report / "host.log").open("w") as host_log:
        host = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=host_log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 10
            while not pidfile.exists() and host.poll() is None and time.monotonic() < deadline:
                time.sleep(0.1)
            assert host.poll() is None and pidfile.exists(), "host GDB failed to start QEMU; inspect ../report/evidence/tcg/host.log"
            with (report / "guest.log").open("w") as guest_log:
                result = subprocess.run(["gdb-multiarch", "-q", "-batch", "-x", str(guest_script)],
                                        stdout=guest_log, stderr=subprocess.STDOUT, timeout=25)
            assert result.returncode == 0, (report / "guest.log").read_text()
        finally:
            if pidfile.exists():
                try:
                    os.kill(int(pidfile.read_text()), signal.SIGTERM)
                except ProcessLookupError:
                    pass
            try:
                host.wait(timeout=5)
            except subprocess.TimeoutExpired:
                host.terminate()
                host.wait(timeout=5)
            pidfile.unlink(missing_ok=True)
    host_text = (report / "host.log").read_text()
    guest_text = (report / "guest.log").read_text()
    for marker in ["[HOST translate ecall]", "[HOST execute ecall]", "[HOST translate sret]", "[HOST execute sret]"]:
        assert marker in host_text, f"missing {marker}"
    assert "[GUEST returned to user]" in guest_text
    assert f"pc={ecall:#x} priv=0 syscall_a0=2 exception=8" in host_text
    returned = guest_text.split("[GUEST returned to user]", 1)[1]
    assert int(re.search(r"a0\s+0x([0-9a-f]+)", returned)[1], 16) > 0
    translation = (report / "translation.log").read_text()
    assert all(op in translation for op in ["ecall", "sret", "call raise_exception", "call sret", "OUT:", "blr"])
    print(f"TCG dual-GDB capture PASS: ecall={ecall:#x}, sret={sret:#x}; logs in {report}/")


if __name__ == "__main__":
    main()
