> 历史实现记录：文中路径和运行环境对应当时的工作副本。当前代码与运行命令见 [代码说明](../../code/README.md)，最终个人报告见 [实验报告](../实验报告.md)。

> 此文件为成员 3 合并前的设计说明。合并后的目录、验证结果和组内分工以 [合并检查](../../../MERGE_REVIEW.md) 为准；新的 TCG 日志位于本目录的 `tcg/`。

# TCG 指令翻译分析

本节对应成员 3 的分支任务：解释 `ecall`、`sret` 的指令翻译，并联系 Lab2 的地址翻译调试。分析依据是 QEMU **4.1.1**，不是系统自带的 8.2.2。容器宿主架构为 AArch64，被模拟的 CPU 是 RV64。

## 1. 翻译代码和执行代码是两个阶段

QEMU 将一段客体指令翻译为 TCG 中间表示，再生成宿主机指令，并缓存成 Translation Block（TB）。运行已缓存的 TB 时，通常不会再次调用对应的 `trans_*` 翻译函数。TB 与 CPU 状态有关，特权级改变后不能沿用不匹配的执行上下文。这与 [QEMU 的翻译器说明](https://www.qemu.org/docs/master/devel/tcg.html)中的总体流程一致；下面的函数名和实现细节按本地 4.1.1 源码核对。

```text
RISC-V 指令字节
  → tb_gen_code / gen_intermediate_code
  → translator_loop / decode_opc / trans_ecall、trans_sret
  → TCG IR
  → tcg_gen_code / AArch64 后端
  → code_gen_buffer 中的宿主机指令
  → cpu_tb_exec / tcg_qemu_tb_exec 执行
  → 必要时调用运行时 helper
```

源码摘录保存在 `sources/qemu-4.1.1/`，包含许可证。主要位置：

| 文件 | 需要读的部分 |
| --- | --- |
| `accel/tcg/cpu-exec.c` | TB 查找、`cpu_tb_exec`、进入生成代码。 |
| `accel/tcg/translate-all.c` | `tb_gen_code`，连接客体翻译与宿主代码生成。 |
| `target/riscv/translate.c` | `decode_opc`、`generate_exception`、访存指令生成。 |
| `target/riscv/insn_trans/trans_privileged.inc.c` | `trans_ecall`、`trans_sret`。 |
| `target/riscv/op_helper.c` | `helper_raise_exception`、`helper_sret`。 |
| `target/riscv/cpu_helper.c` | `riscv_cpu_do_interrupt` 和页表遍历。 |
| `tcg/tcg.c`、`tcg/aarch64/tcg-target.inc.c` | IR 到 AArch64 机器码。 |

## 2. ecall：生成异常代码，再在运行时进入内核

[`trans_ecall`](https://github.com/qemu/qemu/blob/v4.1.1/target/riscv/insn_trans/trans_privileged.inc.c)调用 `generate_exception(ctx, RISCV_EXCP_U_ECALL)`，随后结束当前 TB。`generate_exception` 生成保存客体 PC、准备异常编号、调用 helper 的 IR。翻译阶段只是在生成代码，此时还没有替 ucore 执行系统调用。

实际执行生成的宿主指令后，`helper_raise_exception` 才把异常编号写入 CPU 状态并退出执行循环。随后 `riscv_cpu_do_interrupt` 根据当前特权级调整 ecall 原因，检查异常委托，设置 `sepc/scause` 和状态位，把 PC 转到 `stvec`。ucore 再从 trapframe 读取系统调用编号和参数。QEMU 不知道 `SYS_fork` 的操作系统语义。

本次 `sys_fork` 中的机器码是 `00000073`，地址为 `0x8000e8`。实际日志中的 IR 为：

```text
---- 00000000008000e8
movi_i64 pc,$0x8000e8
movi_i32 tmp0,$0x8
call raise_exception,$0x8,$0,env,tmp0
exit_tb $0x0
```

这里先保存 ecall 自身的 PC。进入异常时，`sepc` 仍是 `0x8000e8`；ucore 在系统调用异常分支中把它增加 4，返回点才变为 `0x8000ec`。COW 写缺页不增加 PC，因为需要重试原写指令。

## 3. sret：helper 返回新的客体 PC

`trans_sret` 生成 `gen_helper_sret(cpu_pc, cpu_env, cpu_pc)`，将 helper 的返回值放到客体 PC，再退出当前 TB。运行时 [`helper_sret`](https://github.com/qemu/qemu/blob/v4.1.1/target/riscv/op_helper.c)检查特权级、返回地址及 TSR，读取 `sepc`，根据 `SPP` 恢复特权级，按 `SPIE` 恢复中断状态，并返回目标地址。

本次通用异常返回中的指令字为 `10200073`，地址 `0xffffffffc0200dbe`。实际 IR 为：

```text
---- ffffffffc0200dbe
movi_i64 pc,$0xffffffffc0200dbe
call sret,$0x0,$1,pc,env,pc
exit_tb $0x0
```

`translation.log` 的 `OUT` 部分是 AArch64 指令，其中可以看到准备 `x0/x1`、通过 `blr x30` 调用 helper，以及把返回的 `x0` 保存为客体 PC。这里看到宿主机汇编是正常现象，RISC-V 指令已经完成翻译。

## 4. 双 GDB 的实际记录

宿主 GDB 启动并调试 QEMU 进程，客体 GDB 通过 QEMU 的 `:1236` 接口调试 ucore。脚本在用户 ecall、`__alltraps`、返回用的 sret 和用户返回地址设置硬件断点，宿主端分别记录翻译函数和运行时 helper。

| 位置 | 实际观察 |
| --- | --- |
| 用户 ecall 前 | `pc=0x8000e8`，`a0=2`，表示 `SYS_fork`。 |
| 宿主翻译断点 | `trans_ecall → decode_insn32 → decode_opc → translator_loop → tb_gen_code`，此时在生成 TB。 |
| 宿主运行断点 | `helper_raise_exception`，`env->priv=0`、异常编号 8，调用栈经过 `code_gen_buffer`。 |
| ucore trap 入口 | `pc=0xffffffffc0200cf8`，`sepc=0x8000e8`，`scause=8`。 |
| sret 前 | `sepc=0x8000ec`，父进程返回值 `a0=3`。 |
| 宿主 sret helper | 当前 `priv=1`，返回目标为 `0x8000ec`，`SPP=0`。 |
| 返回用户代码 | `pc=0x8000ec`，`a0=3`，用户栈恢复为 `0x7fffffd0`。 |

完整证据在 `report/tcg/host.log`、`guest.log`、`translation.log`。这些地址属于此次干净构建，重新编译后应按实际反汇编重新定位。`tools/trace_tcg.py` 会自动提取地址，而不是固定使用表中的数值。

调试时遇到两个具体细节：在这个旧版 QEMU 上，客体 GDB 对 ecall 执行 `stepi` 时曾直接停回用户返回点；在 U 态读取部分 supervisor CSR 还会收到远端错误 `14`。因此最终使用明确的 trap 入口断点观察切换，并在 S 态或宿主端 `CPURISCVState` 中查看 CSR。宿主栈中的 `code_gen_buffer` 也没有普通 C 源码行，结合 `OUT` 反汇编才容易读懂。

## 5. 与 Lab2 地址翻译的联系

Lab2 调试的核心是客体虚拟地址如何经过页表变成物理地址；本节关注指令如何变成宿主机器码。两者在访存指令处相接：RISC-V 的 load/store 被翻译成 `qemu_ld/qemu_st` 等 TCG 操作，生成代码在执行时检查软件 TLB，命中时走快速路径，未命中或权限不满足时进入 SoftMMU helper，必要时遍历客体页表或触发异常。

因此 Lab2 的双 GDB 实验也运行在 TCG 生成的代码之上。只是在跟踪 TLB miss 和页表遍历时，主要看到运行时的地址转换，没有专门停在生成这些访存操作的翻译函数中。

COW 则同时用到了两部分：翻译后的 store 检测到客体 PTE 不可写，触发写缺页；ucore 建立新映射并执行 `sfence.vma`，让后续软件 TLB 查询看到新权限。TB 缓存和软件 TLB 是不同缓存，不能把指令翻译、地址翻译或 TLB 失效当成同一个过程。

## 6. 复现

在课程容器内从 `/workspace/lab5` 执行。构建 QEMU 4.1.1 需要 `pkg-config`、GLib、pixman、libfdt 和 zlib 的开发包；本次依赖安装和编译日志保存在 `report/`。

```bash
mkdir -p /tmp/lab5-qemu
tar -xJf /workspace/lab2/.debug/qemu-4.1.1.tar.xz -C /tmp/lab5-qemu
cd /tmp/lab5-qemu/qemu-4.1.1
./configure --target-list=riscv64-softmmu --enable-debug --disable-werror \
  --disable-docs --disable-gtk --disable-sdl --disable-vnc \
  --disable-curses --disable-tools
make -j6
cd /workspace/lab5
python3 tools/trace_tcg.py /tmp/lab5-qemu/qemu-4.1.1/riscv64-softmmu/qemu-system-riscv64
```

也可以从 [QEMU 官方下载地址](https://download.qemu.org/qemu-4.1.1.tar.xz)获取同一源包，其 SHA-256 为 `ed6fdbbdd272611446ff8036991e9b9f04a2ab2e3ffa9e79f3bab0eb9a95a1d2`。本次复用了 Lab2 留存的该原包，没有复制整份 QEMU 工程到 Lab5。
