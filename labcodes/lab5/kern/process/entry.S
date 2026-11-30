#include <riscv.h>

.text
.globl kernel_thread_entry
kernel_thread_entry:        # void kernel_thread(void)
	move a0, s1
	jalr s0

	jal do_exit

    .globl exec_user_return
    .type exec_user_return, @function
exec_user_return:
    # a0 为临时 TrapFrame，a1 为内核栈顶的正式 TrapFrame。
    # C 栈帧不再返回。目标地址较高，因此从高到低复制可处理重叠。
    addi t0, a0, 36 * REGBYTES
    addi t1, a1, 36 * REGBYTES
1:
    addi t0, t0, -REGBYTES
    addi t1, t1, -REGBYTES
    LOAD t2, 0(t0)
    STORE t2, 0(t1)
    bne t0, a0, 1b
    mv a0, a1
    j forkrets
    .size exec_user_return, . - exec_user_return
