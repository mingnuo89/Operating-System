#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <assert.h>
#include <error.h>
#include <vmm.h>
#include <console.h>
#include <clock.h>

/* =====================================================================
 * 功能模块一：用户态系统调用
 *
 * 整条调用链是：
 *   用户库 user/libs/syscall.c 把调用号和参数放进 a0~a5，执行 ecall
 *     -> 内核 trap 入口 __alltraps 保存 trapframe
 *     -> trap_dispatch 判定为异常，进入 exception_handler
 *     -> exception_handler 识别 CAUSE_USER_ECALL，epc += 4，调用 syscall()
 *     -> syscall() 从 trapframe 取参数，按下标分发到下面的 sys_*
 *     -> 各 sys_* 落到 do_* 的内核语义
 *     -> 返回值写回 tf->gpr.a0
 *     -> sret 回到用户态，用户库从 a0 取返回值
 *
 * 约定：a0 = 系统调用号，a1~a5 = 参数，返回值写回 a0。
 * ===================================================================== */

/* ---------------------------- 进程控制类 ---------------------------- */

// sys_exit - 结束当前进程。真正常驻的返回值没有意义，do_exit 不会返回
static int
sys_exit(uint64_t arg[])
{
    return do_exit((int)arg[0]);
}

// sys_fork - 复制当前进程。
// 子进程第一次被调度时，应当从“父进程 ecall 的下一条指令”继续执行，
// 所以要把父进程此刻的 trapframe 整体复制给子进程。
static int
sys_fork(uint64_t arg[])
{
    struct trapframe *tf = current->tf;
    uintptr_t stack = tf->gpr.sp;
    return do_fork(0, stack, tf);
}

// sys_wait - 等待子进程退出，退出码写回用户缓冲区
static int
sys_wait(uint64_t arg[])
{
    int pid = (int)arg[0];
    int *store = (int *)arg[1];

    // 用户传进来的指针不能直接信任：必须落在当前进程合法的用户地址区间内，
    // 而且需要写权限，否则内核会被用户代码骗去写任意地址
    if (store != NULL)
    {
        if (current->mm == NULL ||
            !user_mem_check(current->mm, (uintptr_t)store, sizeof(int), 1))
        {
            return -E_INVAL;
        }
    }
    return do_wait(pid, store);
}

// sys_exec - 装入并执行新程序。
// 本实验的用户程序是链接进内核镜像的，没有文件系统，因此无法按名字 exec，
// 这里如实返回“参数非法”，真正的切换由 kernel_execve 在内核里完成。
static int
sys_exec(uint64_t arg[])
{
    return -E_INVAL;
}

// sys_yield - 主动让出 CPU
static int
sys_yield(uint64_t arg[])
{
    return do_yield();
}

// sys_kill - 请求终止指定 pid 的进程
static int
sys_kill(uint64_t arg[])
{
    int pid = (int)arg[0];
    return do_kill(pid);
}

// sys_getpid - 取当前进程 pid
static int
sys_getpid(uint64_t arg[])
{
    return current->pid;
}

/* ---------------------------- 辅助输出类 ---------------------------- */

// sys_putc - 用户态唯一可用的输出手段：把字符交给内核控制台打印
static int
sys_putc(uint64_t arg[])
{
    cputchar((int)arg[0]);
    return 0;
}

// sys_pgdir - 打印当前进程页表，调试用
static int
sys_pgdir(uint64_t arg[])
{
    print_pgdir();
    return 0;
}

/* ---- Lab6 新增的两个系统调用 ---- */

static int
sys_gettime(uint64_t arg[])
{
    // 当前时钟节拍间隔为 10ms，返回毫秒数给用户程序。
    return (int)ticks * 10;
}

static int
sys_lab6_set_priority(uint64_t arg[])
{
    lab6_set_priority((uint32_t)arg[0]);
    return 0;
}

/* ---------------------------- 分发表 ---------------------------- */

// 下标就是 libs/unistd.h 里的系统调用号，未实现的位置保持 NULL
static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]      sys_exit,
    [SYS_fork]      sys_fork,
    [SYS_wait]      sys_wait,
    [SYS_exec]      sys_exec,
    [SYS_yield]     sys_yield,
    [SYS_kill]      sys_kill,
    [SYS_getpid]    sys_getpid,
    [SYS_putc]      sys_putc,
    [SYS_pgdir]     sys_pgdir,
    [SYS_gettime]           sys_gettime,
    [SYS_lab6_set_priority] sys_lab6_set_priority,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

//lab5 function1 2410878
/* syscall - 系统调用分发
 *
 * 1. 从当前进程的 trapframe 里取出调用号（a0）和 5 个参数（a1~a5）
 * 2. 边界检查：编号必须落在 [0, NUM_SYSCALLS)，且表项非空。
 *    未定义/越界的编号一律返回 -E_INVAL，绝不能拿野指针去跳转
 * 3. 调用对应处理函数，把返回值写回 a0，让用户态拿到结果
 */
void syscall(void)
{
    struct trapframe *tf = current->tf;
    uint64_t arg[5];
    int num = tf->gpr.a0;

    // 表项为空说明这个编号没有实现，属于非法请求
    if (num >= 0 && num < NUM_SYSCALLS && syscalls[num] != NULL)
    {
        arg[0] = tf->gpr.a1;
        arg[1] = tf->gpr.a2;
        arg[2] = tf->gpr.a3;
        arg[3] = tf->gpr.a4;
        arg[4] = tf->gpr.a5;

        tf->gpr.a0 = syscalls[num](arg);
    }
    else
    {
        cprintf("unknown syscall %d\n", num);
        tf->gpr.a0 = -E_INVAL;
    }
}
