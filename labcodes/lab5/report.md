# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab 5：用户进程管理 |
| **负责人** | 2410625-吴宇轩 |
| **完成日期** | 2026-11-30 |

### 小组分工

| 成员 | 负责的练习/模块 |
|------|----------------|
| 2410625-吴宇轩（成员 2） | 功能模块二（第一个用户进程创建与加载）、Challenge 2（用户程序预加载）、`sret` 双重 GDB 调试与 QEMU 源码分析 |

---

## 一、实验目的

1. 理解从 Lab 4 内核线程到 Lab 5 用户进程的过渡，建立第一个用户程序的地址空间和初始执行现场。
2. 掌握 ELF 程序头、`PT_LOAD`、段权限、BSS 和用户栈的作用，观察装载结果如何通过 `sret` 生效。
3. 理解父线程等待、子进程进入僵尸态和最终回收之间的分工，检验首个用户进程的生命周期。
4. 区分构建时嵌入、启动时随内核进入物理内存、执行时映射到用户地址空间三个阶段。

## 二、实验环境

| 项目 | 内容 |
|------|------|
| 交叉构建 | WSL Ubuntu 24.04、GNU Make、RISC-V GCC 13.2.0、`readelf`、`nm` |
| 模拟与调试 | `/opt/qemu/bin/qemu-system-riscv64` 7.0.0（带调试符号）、宿主 GDB、访客 `gdb-multiarch` |

### 使用的 AI 工具

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|------|------------|---------|------|
| 2410625-吴宇轩 | Codex 桌面应用 | GPT-6.2 Sol | 核对课程源码、编写和审阅实现、定位工具链问题、整理 GDB 和串口实测记录 |

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

Lab 4 已经可以创建和切换内核线程。Lab 5 在这条链上增加独立用户地址空间、U 态执行现场以及返回内核的 Trap 入口。`proc_init()` 先建立 idle 和 init，调度器选中 init 后，`init_main()` 让过渡内核线程 `user_main()` 执行嵌入镜像中的 ELF。程序开始运行后，通过系统调用进入内核，退出时由进程控制模块通知等待的父线程。

### 3.2 功能的逐步实现

1. 复用 Lab 2、3、4 的物理页分配、Trap、进程切换和调度。Trap 返回适配用户栈和内核栈之间的交接。
2. 在 `alloc_proc()` 中准备 PCB 及亲缘链字段。`kernel_thread()` 构造 S 态初始现场，由创建路径分配栈并登记 PID。
3. `user_main()` 选择镜像内的 ELF，`kernel_execve()` 准备临时 TrapFrame。`do_execve()` 检查参数，`load_icode()` 构建用户页表、装入程序段并设置用户栈。
4. `exec_user_return` 把构造好的现场交给 `__trapret`，CPU 执行 `sret` 后按新 `sepc` 和用户栈开始运行。子进程退出后，`do_wait()` 回收子进程剩余的管理资源。

---

## 四、实验内容与实现

### 功能模块二：创建加载第一个用户进程

**负责人：** 2410625-吴宇轩

#### 模块功能描述

| 函数 | 实现与接口要点 |
|------|----------------|
| `alloc_proc()` | `kmalloc()` 后清零 PCB，再设置 `PROC_UNINIT`、初始 PID `-1`、启动页表与链表节点。Lab 5 增加的 `exit_code`、`wait_state`、亲缘链指针也具有确定初值。 |
| `kernel_thread()` | 在初始 TrapFrame 的 `s0`、`s1` 写入线程函数与参数，`epc` 指向 `kernel_thread_entry`，设置 `SPP` 以先进入 S 态线程。 |
| `init_main()` | 创建 `user_main`，重复 `do_wait(0, NULL)` 回收子进程。检查进程链与空闲页数后阻塞 init，让 idle 接管 CPU。 |
| `user_main()` | 默认取课程的 `exit` 镜像，`make build-hello` 等目标可通过 `TEST` 选择另一个内置程序。 |
| `kernel_execve()` | 为启动过渡线程准备临时 TrapFrame，调用 `do_execve()`。成功后关中断进入汇编交接，失败则恢复原指针和中断状态并返回错误。 |
| `do_execve()` | 检查名称和二进制输入的地址范围，用户来源同时检查 VMA 与已映射 PTE。先保存进程名，再装载并更新名称。 |
| `load_icode()` | 校验 ELF 和段范围，建立新 `mm` 与根页表，按段映射并初始化物理页，建立用户栈，最后发布用户现场。 |
| `do_wait()` | `pid=0` 等任一直接子进程，正 PID 等指定子进程，负 PID 或没有对应子进程时返回 `-E_BAD_PROC`。可选 `code_store` 接收退出码。 |

#### 关键代码与分支分析

**启动线程与用户入口。** idle 沿用启动栈，PID 0。init 和 `user_main` 各有独立内核栈。`copy_thread()` 把初始现场放在内核栈顶，`context.ra` 设为 `forkret`。首次切换先通过 `forkret → forkrets → __trapret` 恢复 S 态线程，然后 `kernel_thread_entry` 将 `s1` 移入 `a0`、调用 `s0` 中的函数。`user_main` 最终把当前 PID 对应的执行映像换成用户程序。

**装载 `PT_LOAD`。** 先确认 ELF 是小端 RV64 可执行文件，检查程序头表和文件段边界。对每个可加载段，按页对齐登记 VMA，再分配物理页并映射。通过 `page2kva()` 从内核直映地址写入新页，先整页清零，再复制当前页与文件内容相交的区间。因此首段即使从页内 `0x20` 开始也能放到正确位置，`p_memsz` 超过 `p_filesz` 的字节自然为零。页权限由程序头的 R/W/X 推导，加入 `PTE_U`，写权限同时需要读权限以符合 Sv39 叶项编码。装载器使用课程静态 ELF 的布局，拒绝重叠的页对齐段，入口必须位于可执行段。

**切换页表与失败回收。** 新 ELF 先在独立地址空间构建，原用户映像仍可为装载器提供二进制数据。成功后更新 `current->mm` 和根页表物理地址，写入 `satp`，执行 `sfence.vma` 和本 hart 的 `fence.i`。旧 `mm` 引用归零才销毁。发生错误时，按 VMA 解除新映射，再释放页表及 `mm`。同一个中间页表可能覆盖多个 VMA，回收时检查中间表全部目录项是否为空，避免按单个 VMA 的局部扫描提前释放整张表。

**用户栈与 TrapFrame。** 栈顶设为 `USTACKTOP=0x80000000`，登记课程规定的用户栈 VMA，预映射最高四页且仅给 U/R/W 权限。`sepc` 取 `e_entry`，`SPP=0` 指定返回 U 态，`SPIE=1` 交由 `sret` 恢复中断使能。内核启动过渡路径把临时现场复制到内核栈顶，再跳到统一恢复路径。由于源和目标可能重叠，汇编从高地址向低地址复制。恢复时 `sscratch` 保存下一次用户陷入应切到的内核栈顶，`sp` 最后从现场第 2 槽恢复成用户栈。后续系统调用再用 `csrrw sp, sscratch, sp` 切回内核栈。

**退出与等待。** 退出方负责释放退出线程的活跃用户地址空间、记下退出码、将状态更新为 `PROC_ZOMBIE` 并唤醒父线程。等待方负责在父子关系成立且子进程已经僵尸化后，从 PID 哈希和亲缘链摘除它，再归还内核栈和 PCB。关中断覆盖“检查是否有僵尸、设置 `WT_CHILD`、进入调度”的过程，子进程不会在检查和睡眠之间发送一次无法接收的通知。

## Challenge 2：用户程序的预加载时间、区别及原因

### 1. 该用户程序何时被预先加载到内存？

**在 QEMU 启动并把内核镜像装入客户机物理内存时，用户程序的 ELF 文件字节已经随镜像一起进入内存。此时 ucore 还没有开始执行 `kern_init()`，第一个用户进程也还没有创建。** 课程默认选择 `exit`，对应 `user_main()` 中的 `KERNEL_EXECVE(exit)`。本次调试用 `make build-hello` 改选了 `hello`，两个程序的 ELF 都经过同一条嵌入流程。课程 `Makefile` 的 `qemu` 目标使用 `-device loader,file=bin/ucore.img,addr=0x80200000`，由 QEMU 将整个裸镜像加载到客户机物理地址 `0x80200000` 起始处。实测使用的 `-kernel bin/ucore.img` 同样在访客内核开始执行前装入镜像。 [QEMU Generic Loader 实现](https://github.com/qemu/qemu/blob/v7.0.0/hw/core/generic-loader.c) · [QEMU RISC-V 内核加载实现](https://github.com/qemu/qemu/blob/v7.0.0/hw/riscv/boot.c)

这一步之所以能带上用户程序，是因为构建时 `Makefile` 先生成 `obj/__user_exit.out` 等用户 ELF，再用 `ld --format=binary` 将文件原样嵌入 `bin/kernel`，最后用 `objcopy` 生成 `bin/ucore.img`。`KERNEL_EXECVE(exit)` 用链接器生成的 `_binary_obj___user_exit_out_start` 和 `_binary_obj___user_exit_out_size` 找到内存中的 ELF。等 `user_main()` 调到 `load_icode()`，内核才解析这些字节、按 `PT_LOAD` 分配物理页并建立用户映射，将程序段复制到这些物理页，再补零并设置用户栈。GDB 中见到的 `0x800020` 是 `hello` 装载后的用户虚拟入口。 [ELF 与链接符号实测](report/evidence/elf.log)

### 2. 与常用操作系统的加载有什么区别？

以 Linux 启动普通应用为例，应用 ELF 独立存放在文件系统。用户启动应用后，`execve()` 才打开对应文件、解析 ELF 程序头，并把 `PT_LOAD` 段建立为文件映射。许多文件页在首次访问触发缺页时才从页缓存取得，缓存未命中时才需要从存储读取。Lab 5 的测试程序在内核启动时就以 ELF 文件字节的形式随镜像驻留，执行时由 `load_icode()` 主动分配用户页并复制各程序段。因此两者的区别在于**程序来源、文件进入内存的时机，以及用户页面的装入方式**。 [Linux ELF 装载实现](https://github.com/torvalds/linux/blob/v6.12/fs/binfmt_elf.c)

### 3. 为什么 Lab 5 采用这种方式？

这个阶段的 ucore 尚未建立供应用程序按路径读取的完整文件系统，课程又需要在启动后立刻运行一组已知的用户程序。把 ELF 随内核镜像交给 QEMU，可以让 `user_main()` 直接通过链接符号拿到程序，集中验证 ELF 装载、用户页表、TrapFrame 和 `sret`。常用操作系统具备文件系统和缺页调入机制，程序可以独立安装、升级和启动，按需映射也能减少应用启动时必须立即读入的页面。Lab 5 的取舍是镜像体积会随内置程序增加，替换内置程序通常需要重新构建镜像。

#### `sret` 调试与 QEMU 源码分析

访客 GDB 加载 `bin/kernel`，连接 QEMU 的调试端口后，在 `__trapret` 实际的 `sret` 指令地址设置硬件断点。断点附加 `sepc == 0x800020` 条件，筛出本次返回 `hello` 的事件。启动中还存在返回 S 态的内核线程，条件可避免误把它们记录成用户态切换。宿主 GDB 加载同一 QEMU 进程的调试符号，在 `helper_sret` 设置同样的 `env->sepc` 条件。

QEMU TCG 将访客指令解码后，`trans_sret()` 生成对 `helper_sret` 的调用，用返回值更新访客 PC 并结束当前翻译块。`helper_sret()` 先检查执行权限与返回地址条件，从 `env->sepc` 读取目标 PC，再从 `mstatus.SPP` 取出目标特权级，按 `SPIE` 更新 `SIE`，将 `SPIE` 置 1 并清除 `SPP`，调用 `riscv_cpu_set_mode()` 后返回目标地址。`sp` 和 `sscratch` 在执行 `sret` 之前已经由 ucore 恢复路径准备，调试时应分别查看汇编寄存器与 QEMU 模拟 CPU 的 `env->priv`。[QEMU 7.0.0 的指令翻译](https://github.com/qemu/qemu/blob/v7.0.0/target/riscv/insn_trans/trans_privileged.c.inc) · [QEMU 7.0.0 的 `helper_sret`](https://github.com/qemu/qemu/blob/v7.0.0/target/riscv/op_helper.c)

#### 最终提示词

见文末附录。四段式 Prompt 与技术问答按本次代码、调试和复核过程整理。

#### 实现迭代过程

| 轮次 | 遇到的问题 | 问题解决策略 |
|------|------------|--------------|
| 第一次 | Lab 4 返回路径通过增加栈指针移除 TrapFrame，不能借此进入用户栈。 | 对照 Lab 5 的 `SAVE_ALL`，写回 `sscratch`，从现场槽恢复 `sp`，保证 U/S 两条恢复路径对称。 |
| 第二次 | 内核线程原始 TrapFrame 的地址可能和仍然活跃的 C 栈帧重叠。 | 先构造局部现场，再在最后的汇编交接中复制到栈顶。汇编接管后不再返回旧 C 栈。 |
| 第三次 | 本机工具链提示 `fence.i` 需要 `zifencei`，默认构建的汇编选项未声明它。 | 用汇编器的局部 `.option arch, +zifencei` 启用该指令，重新交叉编译。 |
| 第四次 | 页表收尾按某个 VMA 局部扫描，其他 VMA 仍可能使用同一张中间表。 | 保留 VMA 粒度的卸载，回收中间页表前检查全部目录项。通过跨页 BSS 用例和空闲页检查验证。 |
| 第五次 | 第一次双重 GDB 调试中，宿主 helper 命中并完成，但访客 `si` 后未得到可读取的停机状态。 | 记录 `sret` 前的现场，停用该断点，在 `0x800020` 设第二个访客硬件断点。继续后两端都取得了完整证据。 |

## 五、实验结果与分析

### 5.1 编译与构建

在独立 WSL 联调副本中执行 `make -j8 build-hello`，构建用户 ELF、内核 ELF 和启动镜像。通过 `readelf -lW obj/__user_hello.out` 观察到 `hello` 的 ELF 入口为 `0x800020`，代码所在 `PT_LOAD` 的文件偏移为 `0x1020`、文件大小与内存大小均为 `0x870`，权限为 R/E。`nm bin/kernel` 显示内嵌源 ELF 的 `_start`、`_end` 位于 `0xffffffffc02522f8`、`0xffffffffc025aa60`，链接器提供的 `_size` 为 `0x8768`。这组地址也对应 Challenge 2 中“内核镜像中的源文件位置”和“装载后的用户虚拟入口”两个阶段。[ELF 与链接符号日志](report/evidence/elf.log)

### 5.2 用户程序与回收测试

```sh
make -j8 build-hello
/opt/qemu/bin/qemu-system-riscv64 -machine virt -smp 1 -nographic \
  -bios default -kernel bin/ucore.img
```

`hello` 输出 `I am process 2.` 与 `hello pass.`。用户程序返回后执行退出系统调用，父线程随后打印 `all user-mode processes have quit.` 和 `init check memory pass.`。这些输出覆盖了用户入口、用户到内核的基本系统调用、子进程退出与父线程回收。init 最后进入睡眠，由 idle 接手，记录日志时用超时终止 QEMU。[hello 串口日志](report/evidence/hello.log)

用 `make -j8 build-testbss` 替换嵌入测试程序。其 RW `PT_LOAD` 从 `0x801000` 起，`p_filesz=0`，`p_memsz=0x400000`。`testbss` 完成 4 MiB 数组的零值检查和写入读回后打印 `testbss may pass.`。紧接着课程用例主动越界写入 `0xc02000`，联调异常处理记录 store page fault（`cause=15`）并结束进程。父线程再次通过空闲页数检查。[testbss ELF 日志](report/evidence/bss-elf.log) · [testbss 串口日志](report/evidence/bss.log)

### 5.3 `sret` 双重 GDB 实测

本次两端断点使用同一个入口条件。构建 `hello` 后，宿主终端运行下列第一条命令，再在访客终端运行第二条。重新编译后，应使用 `riscv64-unknown-elf-objdump -d bin/kernel` 核实 `sret` 的实际地址，并相应更新访客脚本中的断点。

```sh
gdb -nx -x report/evidence/host.gdb \
  --args /opt/qemu/bin/qemu-system-riscv64 -machine virt -accel tcg -smp 1 \
  -display none -serial file:debug-serial.log -monitor none -bios default \
  -kernel bin/ucore.img -gdb tcp:127.0.0.1:12457 -S

gdb-multiarch -nx -x report/evidence/guest.gdb bin/kernel
```

| 观察点 | 实测值 | 对应行为 |
|--------|--------|----------|
| 访客执行 `sret` 前 | `pc=0xffffffffc0200e5c`，`sepc=0x800020`，`sp=0x80000000` | 当前指令仍位于内核，用户栈和返回入口已经恢复。 |
| 访客执行 `sret` 前 | `sscratch=0xffffffffc049b000`，`satp=0x800000000008049b` | 下一次用户 Trap 有独立内核栈顶可用，当前已装载用户进程的 Sv39 根页表。 |
| 宿主进入 `helper_sret` | `priv=1`，`sepc=0x800020`，`mstatus=0xa000460a0` | TCG 调用 QEMU helper，当前特权级为 S。 |
| 宿主返回 `helper_sret` | `priv=0`，`mstatus=0xa000460a2`，返回值 `8388640`（`0x800020`） | 模拟 CPU 已进入 U 态，helper 返回用户入口给 TCG。 |
| 访客用户入口断点 | `pc=0x800020`，`sp=0x80000000`，`sstatus=0x8000000200046022` | 到达用户 ELF 的第一条指令，反汇编为 `jal 0x8000d6`。 |

宿主回溯显示 `helper_sret` 之下是 TCG 的 `code_gen_buffer` 与 `cpu_tb_exec`。访客前后两处地址、宿主返回的 PC 和 `priv` 变化对应同一次返回。`sstatus` 低位从 `0x20` 变为 `0x22`，也记录了 SPIE 恢复到 SIE 的效果。[访客 GDB 日志](report/evidence/guest.log) · [宿主 GDB 日志](report/evidence/host.log)

### 5.4 证据范围与边界

实测使用独立联调副本，其中提供了最小 `do_fork()`、`do_exit()`、用户异常和系统调用分发，以调用本模块真实的装载、等待与 Trap 恢复代码。交付源码仍保留其他成员的 Lab 5 标记，完整分工整合后再运行课程 `make grade`。以上结果覆盖 `hello`、`testbss` 和一次用户入口的双重 GDB 调试。用户提供 ELF 的拒绝分支、指定 PID 等待和不同内存压力下的失败回收，已结合代码路径分析，尚缺独立实测。

## 六、实验总结与收获

### 6.1 重要知识点与 OS 原理的联系、差异

| 实验知识点 | 对应原理 | 理解与差异 |
|-----------|----------|------------|
| VMA、PTE、ELF 程序头 | 虚拟地址空间与可执行文件装载 | VMA 表达允许访问的区间，PTE 表达某页的硬件映射，程序头为二者提供目标地址和权限。 |
| `p_filesz` 与 `p_memsz` | 静态存储初始化 | 文件字节复制到内存，额外的内存区间按 ELF 规则清零，可在文件中省去 BSS 字节。 |
| `satp`、`sfence.vma`、`fence.i` | 地址翻译与指令流同步 | 根页表选择、旧翻译失效和新代码可见性属于三个不同步骤。 |
| TrapFrame、`sret`、`sscratch` | 保护模式与用户内核切换 | 保存现场提供返回 PC、返回特权和恢复栈，内核须在切到用户栈前准备下一次 Trap 使用的内核栈。 |
| `WT_CHILD` 与 `PROC_ZOMBIE` | 父子同步与进程生命周期 | 退出方公布退出结果，等待方在子线程离开 CPU 后回收 PCB 和栈。 |

### 6.2 OS 原理中很重要、但本实验没有对应上的知识点

1. 通过 VFS、页缓存及缺页处理实现文件支持的按需装载，以及动态链接器重定位与共享库管理。
2. 完整的用户启动 ABI，例如 `argv`、`envp`、辅助向量和地址空间随机化。
3. 多核地址空间和运行队列同步，例如跨 hart TLB 失效，以及并行线程执行 `exec` 时的协调。

### 6.3 AI 协作开发的经验

Prompt 先写清现有函数的调用约定和输出证据。遇到代码不生效时，先定位是链接、固件入口、Trap 恢复、用户代码还是退出收尾发生偏差，再修改对应一层。验证报告以交叉构建、QEMU 串口和两套 GDB 各自能观测的结果为依据。

### 参考资料

- [2026 Lab 5 课程练习](http://oslab.mobisys.top/lab2026/_book/lab5/lab5_2_1_exercises.html)
- [创建第一个用户进程](http://oslab.mobisys.top/lab2026/_book/lab5/lab5_3_2_create_user_process.html)
- [课程双重 GDB 指南](http://oslab.mobisys.top/lab2026/_book/lab5/lab5_4_gdb_ecall.html)

---

## 附录：2410625-吴宇轩（成员 2）

### 四段式提示词

```text
[PROMPT]
完成 2026 ucore Lab 5 功能模块二。先查明 proc.c 的启动、创建和等待路径，
实现内置 ELF 装载及首次返回用户态。结合本次镜像的链接符号完成 Challenge 2，
使用宿主 GDB 与访客 GDB 记录 sret，按 Lab 4 报告结构整理。

[RELY]
1. Lab 4 提供 PCB、调度、物理映射和内核线程切换，Lab 5 的 Trap 入口支持用户栈交换。
2. Makefile 把用户 ELF 嵌入内核，KERNEL_EXECVE 宏取得起始符号和文件长度。
3. mm_map 创建 VMA，pgdir_alloc_page 建立实际映射，exit_mmap 负责解除映射。
4. do_fork 和 do_exit 来自其他成员，与本模块通过 parent、wait_state 和 exit_code 协同。

[GUARANTEE]
沿用现有接口、ABI 和结构体布局。装载成功发布用户页表和 TrapFrame，出错回收本次资源。
用户态不能访问内核栈，下一次用户 Trap 仍能取得正确内核栈顶。
只把实际运行证据写为实测，注明其他模块在临时联调副本提供的接口。

[SPECIFICATION]
1. PCB 清零后标记 UNINIT 与默认内核根表，内核线程的初始现场返回 S 态。
2. 内置 ELF 必须通过格式、长度、段范围和入口校验。逐页映射后只复制文件覆盖部分，
   其余字节为零。用户栈初始设为 USTACKTOP，叶项为 U/R/W。
3. 构造用户 sepc、sp、SPP/SPIE 后经 __trapret 和 sret 进入用户程序。
4. wait 支持任一直接子进程、指定子进程、有退出码和无退出码的情况，检查与睡眠之间
   保持原子，PID 无效时返回错误。
5. 记录 hello、BSS 和 sret 前后证据，区分构建嵌入、物理驻留和用户映射。
```

### 提示词追问与技术讨论

以下问答按本次源码分析和调试过程整理。

#### 第 1 轮：进入内核线程和进入用户态为何都用 `sret`？

**我：** Lab 4 已有 `forkret` 和 `sret`。我想知道同一条返回指令为什么能先启动 S 态过渡线程，再把它变成 U 态程序。我应该对比哪三个值，才能解释切换结果，而不只说执行了一条汇编？

**AI：** 对比 `sepc`、`sstatus.SPP` 与恢复后的 `sp`。内核线程现场把 `sepc` 设到内核的 `kernel_thread_entry`，`SPP=1`，栈来自该线程的内核栈。装载成功后，用户现场将三者换成 ELF 入口、`SPP=0` 和 `USTACKTOP`。

**我：** 我会在访客断点检查 `sepc`，在 QEMU helper 中再查当前与目标特权级。启动期间也会执行用于 S 态线程的 `sret`，因此必须以用户入口作为断点条件，避免把另一条返回路径误判为成功。

#### 第 2 轮：装载段遇到非页对齐地址怎么办？

**我：** 课程链接脚本把 `_start` 设到 `0x800020`。如果每次分配一页就从页首复制文件内容，第一条指令会落到 `0x800000`。我该怎样写清每页复制范围，才能同时覆盖第一段的偏移和末页 BSS？

**AI：** 每页先清零，再取当前页与文件字节对应的虚拟区间交集。拷贝目标从 `page_kva + (from - va)` 开始，源从 `binary + p_offset + (from - p_va)` 开始。跨页时按同一式子计算，不足一页的文件尾部会自然留下零。

**我：** 我把 `p_filesz <= p_memsz` 和文件边界检查提到内存申请前，因为错误偏移不能用于计算指针。验证时用 `readelf` 确认入口和段范围，再用 `testbss` 的读写循环覆盖非文件部分。

#### 第 3 轮：何时发布新页表，旧二进制又从哪里读取？

**我：** 如果从用户态调用 `exec`，源 ELF 可能来自旧地址空间。我担心先销毁旧 `mm` 后，装载器会访问已经撤销的源地址。同时若新程序格式非法，我希望进程仍可返回原程序处理错误，应当在哪里切换页表？

**AI：** 在当前 `satp` 下先验证源地址，通过物理页的内核直映地址构造新映像。在所有段、栈和入口已经准备好后再发布新 `mm`。切换后按引用计数销毁旧映像，失败路径只清理新 `mm`。

**我：** 这样发布点就落在最后一次可失败的分配之后。如果测试只覆盖内核嵌入 ELF，仍需在报告注明用户提供 ELF 的错误路径是按源码检查的。清理时也须确认一个 VMA 的结束不等于整张中间页表已空。

#### 第 4 轮：怎样让下次用户陷入切回正确的栈？

**我：** 把 `sp` 设到用户栈后，下次 `ecall` 发生时处理器仍带着用户栈指针。我查看入口第一条 `csrrw sp, sscratch, sp`，猜想提前把内核栈顶写入 `sscratch` 才能使下一次保存操作安全。这个值应该从哪里来？

**AI：** 用户返回前，以正式内核栈顶处的 TrapFrame 为基准，加上现场大小得到内核栈顶，写入 `sscratch`。如果返回 S 态，则让 `sscratch` 为零以保持异常来自内核的约定。恢复通用寄存器时最后加载原 `sp`，否则后续现场读取会使用错误基址。

**我：** 只让 `kernel_execve()` 传一个局部变量的地址，虽然可能执行一次用户代码，下一次陷入时的内核栈基准就会低于标准栈顶。我选择在最后一次不会返回 C 的汇编交接中搬运现场，随后沿统一路径恢复。

#### 第 5 轮：父进程何时回收子进程？

**我：** 如果父线程看到子进程还在运行，刚准备睡眠子进程就退出，有可能出现父线程收不到唤醒。我想把这种情况直接写进 Spec，而不只是要求最终释放内存。

**AI：** 把“检查可回收子进程、写 `PROC_SLEEPING` 与 `WT_CHILD`、进入调度”放在同一个本 hart 关中断区。退出方看到父线程等待子进程时唤醒它，父线程恢复后重新检查。取出僵尸和从链表摘除也应保持一致。

**我：** 我会把“标记退出”和“回收栈”写成两方承担的责任。子进程仍可能用着自己的内核栈，父线程拿到 CPU 后才可以释放该栈。QEMU 里用 `init check memory pass.` 核对资源账目，避免只凭问候说明生命周期完成。

#### 第 6 轮：如何用两套 GDB 建立因果关系？

**我：** 单看访客断点从 `sret` 跳到用户入口，可以观察结果，但我还想看到 QEMU 宿主的 `env->priv` 真正变化。两套断点怎样互相配合？

**AI：** 宿主断在 `helper_sret` 并检查 `env->sepc`，访客断在内核的 `sret`，使用同一个入口筛选。访客发出单步之后，宿主先在 helper 停住并记录旧特权级，继续到 helper 返回后再让访客收到单步结果。

**我：** 我会用宿主的特权级和访客的 PC、栈指针交叉说明。宿主 helper 可以解释特权级如何更新，通用寄存器和 `sscratch` 则已经由内核汇编写好，报告需要明确各自的执行位置。
