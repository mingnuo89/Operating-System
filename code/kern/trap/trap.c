#include <defs.h>
#include <mmu.h>
#include <memlayout.h>
#include <clock.h>
#include <trap.h>
#include <riscv.h>
#include <stdio.h>
#include <assert.h>
#include <console.h>
#include <vmm.h>
#include <kdebug.h>
#include <unistd.h>
#include <syscall.h>
#include <error.h>
#include <sched.h>
#include <sync.h>
#include <sbi.h>
#include <proc.h>

#define TICK_NUM 100

static void print_ticks()
{
    cprintf("%d ticks\n", TICK_NUM);
#ifdef DEBUG_GRADE
    cprintf("End of Test.\n");
    panic("EOT: kernel seems ok.");
#endif
}

/* idt_init - initialize IDT to each of the entry points in kern/trap/vectors.S */
void idt_init(void)
{
    extern void __alltraps(void);
    /* Set sscratch register to 0, indicating to exception vector that we are
     * presently executing in the kernel */
    write_csr(sscratch, 0);
    /* Set the exception vector address */
    write_csr(stvec, &__alltraps);
    /* Allow kernel to access user memory */
    set_csr(sstatus, SSTATUS_SUM);
}

/* trap_in_kernel - test if trap happened in kernel */
bool trap_in_kernel(struct trapframe *tf)
{
    return (tf->status & SSTATUS_SPP) != 0;
}

void print_trapframe(struct trapframe *tf)
{
    cprintf("trapframe at %p\n", tf);
    // cprintf("trapframe at 0x%x\n", tf);
    print_regs(&tf->gpr);
    cprintf("  status   0x%08x\n", tf->status);
    cprintf("  epc      0x%08x\n", tf->epc);
    cprintf("  tval 0x%08x\n", tf->tval);
    cprintf("  cause    0x%08x\n", tf->cause);
}

void print_regs(struct pushregs *gpr)
{
    cprintf("  zero     0x%08x\n", gpr->zero);
    cprintf("  ra       0x%08x\n", gpr->ra);
    cprintf("  sp       0x%08x\n", gpr->sp);
    cprintf("  gp       0x%08x\n", gpr->gp);
    cprintf("  tp       0x%08x\n", gpr->tp);
    cprintf("  t0       0x%08x\n", gpr->t0);
    cprintf("  t1       0x%08x\n", gpr->t1);
    cprintf("  t2       0x%08x\n", gpr->t2);
    cprintf("  s0       0x%08x\n", gpr->s0);
    cprintf("  s1       0x%08x\n", gpr->s1);
    cprintf("  a0       0x%08x\n", gpr->a0);
    cprintf("  a1       0x%08x\n", gpr->a1);
    cprintf("  a2       0x%08x\n", gpr->a2);
    cprintf("  a3       0x%08x\n", gpr->a3);
    cprintf("  a4       0x%08x\n", gpr->a4);
    cprintf("  a5       0x%08x\n", gpr->a5);
    cprintf("  a6       0x%08x\n", gpr->a6);
    cprintf("  a7       0x%08x\n", gpr->a7);
    cprintf("  s2       0x%08x\n", gpr->s2);
    cprintf("  s3       0x%08x\n", gpr->s3);
    cprintf("  s4       0x%08x\n", gpr->s4);
    cprintf("  s5       0x%08x\n", gpr->s5);
    cprintf("  s6       0x%08x\n", gpr->s6);
    cprintf("  s7       0x%08x\n", gpr->s7);
    cprintf("  s8       0x%08x\n", gpr->s8);
    cprintf("  s9       0x%08x\n", gpr->s9);
    cprintf("  s10      0x%08x\n", gpr->s10);
    cprintf("  s11      0x%08x\n", gpr->s11);
    cprintf("  t3       0x%08x\n", gpr->t3);
    cprintf("  t4       0x%08x\n", gpr->t4);
    cprintf("  t5       0x%08x\n", gpr->t5);
    cprintf("  t6       0x%08x\n", gpr->t6);
}

extern struct mm_struct *check_mm_struct;

//lab6 function1-2 2410878 update interrupt_handler
// 复用 Lab 3 的中断分发，并把每个时钟节拍交给当前调度类处理。
void interrupt_handler(struct trapframe *tf)
{
    const uintptr_t interrupt_bit = (uintptr_t)1 << (sizeof(uintptr_t) * 8 - 1);
    const uintptr_t cause = tf->cause & ~interrupt_bit;

    switch (cause)
    {
    case IRQ_U_SOFT:  cprintf("User software interrupt\n"); break;
    case IRQ_S_SOFT:  cprintf("Supervisor software interrupt\n"); break;
    case IRQ_H_SOFT:  cprintf("Hypervisor software interrupt\n"); break;
    case IRQ_M_SOFT:  cprintf("Machine software interrupt\n"); break;
    case IRQ_U_TIMER: cprintf("User timer interrupt\n"); break;
    case IRQ_S_TIMER:
        clock_set_next_event();
        ticks++;
        if (current != NULL)
        {
            // 由 RR/Stride 调度类决定如何更新 time_slice 和 need_resched。
            sched_class_proc_tick(current);
        }
        break;
    case IRQ_H_TIMER: cprintf("Hypervisor timer interrupt\n"); break;
    case IRQ_M_TIMER: cprintf("Machine timer interrupt\n"); break;
    case IRQ_U_EXT:   cprintf("User external interrupt\n"); break;
    case IRQ_S_EXT:   cprintf("Supervisor external interrupt\n"); break;
    case IRQ_H_EXT:   cprintf("Hypervisor external interrupt\n"); break;
    case IRQ_M_EXT:   cprintf("Machine external interrupt\n"); break;
    default:
        cprintf("Unknown interrupt: cause %lu\n", (unsigned long)cause);
        print_trapframe(tf);
        break;
    }
}

//lab5 function1 2410878（组员1：系统调用入口；缺页分支配合组员3 的 COW）
/* ================= 模块一：系统调用入口（组员 1） =================
 * 用户态 ecall 的处理、内核态异常的 panic 策略来自组员 1 的实现；
 * 缺页分支保留组员 3 的 do_pgfault 调用，COW 的写时复制就发生在那里。
 * ================================================================ */
void exception_handler(struct trapframe *tf)
{
    switch (tf->cause)
    {
    case CAUSE_USER_ECALL:
        // ecall 是 4 字节指令，返回前必须把 sepc 前移，
        // 否则 sret 回来会再次执行同一条 ecall，形成死循环
        tf->epc += 4;
        syscall();
        return;

    case CAUSE_FETCH_PAGE_FAULT:
    case CAUSE_LOAD_PAGE_FAULT:
    case CAUSE_STORE_PAGE_FAULT:
        // 缺页交给 do_pgfault：合法的访问由它补映射（COW 时复制页面），
        // 非法的访问返回非 0，落到下面按"未处理异常"结束进程
        if (current != NULL && current->mm != NULL &&
            do_pgfault(current->mm, tf->cause, tf->tval) == 0)
        {
            return;
        }
        break;

    default:
        break;
    }

    if (!trap_in_kernel(tf))
    {
        // 用户态非法访问：只打标记，由 trap() 在离开异常上下文后统一 do_exit，
        // 避免在异常处理中途直接切走进程
        if (current != NULL)
        {
            current->flags |= PF_EXITING;
        }
        return;
    }

    // 内核态异常说明内核自己写错了，直接 panic，避免静默死循环
    print_trapframe(tf);
    panic("unexpected exception in kernel.\n");
}



static inline void trap_dispatch(struct trapframe *tf)
{
    if ((intptr_t)tf->cause < 0)
    {
        // interrupts
        interrupt_handler(tf);
    }
    else
    {
        // exceptions
        exception_handler(tf);
    }
}

/* *
 * trap - handles or dispatches an exception/interrupt. if and when trap() returns,
 * the code in kern/trap/trapentry.S restores the old CPU state saved in the
 * trapframe and then uses the iret instruction to return from the exception.
 * */
void trap(struct trapframe *tf)
{
    // dispatch based on what type of trap occurred
    //    cputs("some trap");
    if (current == NULL)
    {
        trap_dispatch(tf);
    }
    else
    {
        struct trapframe *otf = current->tf;
        current->tf = tf;

        bool in_kernel = trap_in_kernel(tf);

        trap_dispatch(tf);

        current->tf = otf;
        if (!in_kernel)
        {
            if (current->flags & PF_EXITING)
            {
                do_exit(-E_KILLED);
            }
            if (current->need_resched)
            {
                schedule();
            }
        }
    }
}
