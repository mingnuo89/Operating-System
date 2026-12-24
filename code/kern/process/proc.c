#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);

// 复用 Lab 4 的线程调度与上下文交接。
void
cpu_idle(void)
{
    while (1)
    {
        if (current->need_resched)
        {
            schedule();
        }
    }
}

void
proc_run(struct proc_struct *proc)
{
    if (proc == current)
    {
        return;
    }

    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *prev = current;
    // 更新 current 前保存旧 PCB，下一步仍需向它写入旧寄存器现场。
    current = proc;

    // MODE 在 [63:60]，Sv39 为 8；PPN 是物理根页表基址右移 12 位，ASID 使用 0。
    // 两边页表都应覆盖切换代码、PCB 和切换期间使用的内核栈。
    uintptr_t satp_value = ((uintptr_t)SATP_MODE_SV39 << 60) |
                           (proc->pgdir >> RISCV_PGSHIFT);
    if (read_csr(satp) != satp_value)
    {
        write_csr(satp, satp_value);
        flush_tlb();
    }
    switch_to(&prev->context, &proc->context);
    // 到这里说明原线程再次被选中，使用它自己栈上的 intr_flag 恢复中断。
    local_intr_restore(intr_flag);
}

//lab5 function2 2410625 update alloc_proc
//lab6 function1-1 2410878 update alloc_proc
/* 新增的退出状态和亲缘链指针随整个 PCB 清零。 */
static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(*proc));
    if (proc != NULL)
    {
        memset(proc, 0, sizeof(*proc));
        proc->state = PROC_UNINIT;
        proc->pid = -1;
        proc->pgdir = boot_pgdir_pa;
        list_init(&proc->list_link);
        list_init(&proc->hash_link);

        // Lab6 调度字段必须处于确定状态，之后进程才会进入调度框架。
        proc->rq = NULL;
        list_init(&proc->run_link);
        proc->time_slice = 0;
        skew_heap_init(&proc->lab6_run_pool);
        proc->lab6_stride = 0;
        proc->lab6_priority = 0;
    }
    return proc;
}


// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}






// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}

//lab5 function2 2410625 update kernel_thread
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(struct trapframe));

    // kernel_thread_entry 从 s1 取参数、跳 s0 执行函数，所以入口和参数放在 s0/s1
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.epc = (uintptr_t)kernel_thread_entry; // 线程第一次被调度时从这里开始执行
    // 返回到 S 态、且 sret 之后开中断
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;

    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

/* 沿用 Lab 4 的首次切换入口，适配 Lab 5 直接从 TrapFrame 恢复 sp。 */
static void
copy_thread(struct proc_struct *proc, uintptr_t stack, struct trapframe *tf)
{
    static_assert(sizeof(struct trapframe) == 36 * sizeof(uintptr_t));
    static_assert((KSTACKSIZE - sizeof(struct trapframe)) % 16 == 0);
    uintptr_t top = proc->kstack + KSTACKSIZE;
    proc->tf = (struct trapframe *)top - 1;
    *proc->tf = *tf;
    proc->tf->gpr.a0 = 0;
    proc->tf->gpr.sp = stack != 0 ? stack : top;
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)proc->tf;
}

//lab5 function3 2410849
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *old = current->mm;
    if (old == NULL) return 0;
    struct mm_struct *mm = old;
    if (!(clone_flags & CLONE_VM)) {
        int ret = -E_NO_MEM;
        mm = mm_create();
        if (mm == NULL) return ret;
        if (setup_pgdir(mm) != 0) goto bad_mm;
        lock_mm(old);
        ret = dup_mmap(mm, old);
        unlock_mm(old);
        if (ret != 0) {
            exit_mmap(mm);
            put_pgdir(mm);
            goto bad_mm;
        }
        goto attach;
bad_mm:
        mm_destroy(mm);
        return ret;
    }
attach:
    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;
}



//lab5 function2 2410625

/* 校验用户 VMA 和当前实际存在的叶项，避免在内核里触发缺页。 */
static bool
exec_access(struct mm_struct *mm, const void *ptr, size_t size, bool write)
{
    uintptr_t start = (uintptr_t)ptr;
    if (!user_mem_check(mm, start, size, write))
    {
        return 0;
    }
    if (mm != NULL)
    {
        pte_t required = PTE_U | (write ? PTE_W : PTE_R);
        uintptr_t end = start + size;
        for (uintptr_t va = ROUNDDOWN(start, PGSIZE); va < end; va += PGSIZE)
        {
            pte_t *pte = get_pte(mm->pgdir, va, 0);
            if (pte == NULL || (*pte & (required | PTE_V)) != (required | PTE_V))
            {
                return 0;
            }
        }
    }
    return 1;
}

int
do_wait(int pid, int *code_store)
{
    if (pid < 0)
    {
        return -E_BAD_PROC;
    }
    if (code_store != NULL &&
        !user_mem_check(current->mm, (uintptr_t)code_store, sizeof(*code_store), 1))
    {
        return -E_INVAL;
    }

    for (;;)
    {
        bool intr_flag;
        local_intr_save(intr_flag);
        struct proc_struct *child = pid == 0 ? current->cptr : find_proc(pid);
        if (child == NULL || child->parent != current)
        {
            local_intr_restore(intr_flag);
            return -E_BAD_PROC;
        }
        if (pid == 0)
        {
            while (child != NULL && child->state != PROC_ZOMBIE)
            {
                child = child->optr;
            }
        }
        else if (child->state != PROC_ZOMBIE)
        {
            child = NULL;
        }

        if (child != NULL)
        {
            if (code_store != NULL)
            {
                if (!user_mem_check(current->mm, (uintptr_t)code_store, sizeof(*code_store), 1))
                {
                    local_intr_restore(intr_flag);
                    return -E_INVAL;
                }
                if (!copy_to_user(current->mm, code_store, &child->exit_code, sizeof(*code_store))) {
                    local_intr_restore(intr_flag);
                    return -E_INVAL;
                }
            }
            unhash_proc(child);
            remove_links(child);
            local_intr_restore(intr_flag);
            put_kstack(child);
            kfree(child);
            return 0;
        }

        /* 查找、设为睡眠和让出 CPU 属于同一临界区，避免漏掉退出通知。 */
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        local_intr_restore(intr_flag);
        if (current->flags & PF_EXITING)
        {
            do_exit(-E_KILLED);
        }
    }
}

/* 将当前 ELF 装到一个新地址空间，所有检查通过后才发布给 PCB。 */
static int
load_icode(unsigned char *binary, size_t size)
{
    struct elfhdr elf;
    if (size < sizeof(elf))
    {
        return -E_INVAL_ELF;
    }
    memcpy(&elf, binary, sizeof(elf));
    if (elf.e_magic != ELF_MAGIC || elf.e_elf[0] != 2 || elf.e_elf[1] != 1 ||
        elf.e_elf[2] != 1 || elf.e_machine != 243 || elf.e_type != 2 ||
        elf.e_phentsize != sizeof(struct proghdr) || elf.e_phnum == 0 ||
        elf.e_phoff > size || elf.e_phnum > (size - elf.e_phoff) / sizeof(struct proghdr))
    {
        return -E_INVAL_ELF;
    }

    struct mm_struct *mm = mm_create();
    if (mm == NULL)
    {
        return -E_NO_MEM;
    }
    int ret = setup_pgdir(mm);
    if (ret != 0)
    {
        mm_destroy(mm);
        return ret;
    }

    const uintptr_t stack_base = USTACKTOP - USTACKSIZE;
    bool entry_mapped = 0;
    for (size_t i = 0; i < elf.e_phnum; i++)
    {
        struct proghdr ph;
        memcpy(&ph, binary + elf.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type != ELF_PT_LOAD)
        {
            continue;
        }
        if (ph.p_filesz > ph.p_memsz || ph.p_offset > size ||
            ph.p_filesz > size - ph.p_offset)
        {
            ret = -E_INVAL_ELF;
            goto failed;
        }
        if (ph.p_memsz == 0)
        {
            continue;
        }
        if (ph.p_va < USERBASE || ph.p_va >= stack_base ||
            ph.p_memsz > stack_base - ph.p_va ||
            !(ph.p_flags & (ELF_PF_R | ELF_PF_W | ELF_PF_X)))
        {
            ret = -E_INVAL_ELF;
            goto failed;
        }

        uint32_t vm_flags = 0, perm = PTE_U;
        if (ph.p_flags & ELF_PF_R)
        {
            vm_flags |= VM_READ;
            perm |= PTE_R;
        }
        if (ph.p_flags & ELF_PF_W)
        {
            vm_flags |= VM_READ | VM_WRITE;
            perm |= PTE_R | PTE_W;  // Sv39 不允许只写叶项。
        }
        if (ph.p_flags & ELF_PF_X)
        {
            vm_flags |= VM_EXEC;
            perm |= PTE_X;
            entry_mapped |= ph.p_va <= elf.e_entry && elf.e_entry < ph.p_va + ph.p_memsz;
        }

        uintptr_t first = ROUNDDOWN(ph.p_va, PGSIZE);
        uintptr_t end = ROUNDUP(ph.p_va + ph.p_memsz, PGSIZE);
        list_entry_t *head = &mm->mmap_list;
        for (list_entry_t *le = list_next(head); le != head; le = list_next(le))
        {
            struct vma_struct *vma = le2vma(le, list_link);
            if (first < vma->vm_end && vma->vm_start < end)
            {
                ret = -E_INVAL_ELF;
                goto failed;
            }
        }
        ret = mm_map(mm, first, end - first, vm_flags, NULL);
        if (ret != 0)
        {
            goto failed;
        }

        uintptr_t file_end = ph.p_va + ph.p_filesz;
        for (uintptr_t va = first; va < end; va += PGSIZE)
        {
            struct Page *page = pgdir_alloc_page(mm->pgdir, va, perm);
            if (page == NULL)
            {
                ret = -E_NO_MEM;
                goto failed;
            }
            unsigned char *kva = page2kva(page);
            memset(kva, 0, PGSIZE);
            uintptr_t from = va < ph.p_va ? ph.p_va : va;
            uintptr_t to = va + PGSIZE < file_end ? va + PGSIZE : file_end;
            if (from < to)
            {
                memcpy(kva + (from - va), binary + ph.p_offset + (from - ph.p_va), to - from);
            }
        }
    }
    if (!entry_mapped || (elf.e_entry & 1))
    {
        ret = -E_INVAL_ELF;
        goto failed;
    }

    ret = mm_map(mm, stack_base, USTACKSIZE, VM_READ | VM_WRITE | VM_STACK, NULL);
    if (ret != 0)
    {
        goto failed;
    }
    for (size_t i = 1; i <= 4; i++)
    {
        struct Page *page = pgdir_alloc_page(mm->pgdir, USTACKTOP - i * PGSIZE,
                                            PTE_U | PTE_R | PTE_W);
        if (page == NULL)
        {
            ret = -E_NO_MEM;
            goto failed;
        }
        memset(page2kva(page), 0, PGSIZE);
    }

    struct mm_struct *old_mm = current->mm;
    bool intr_flag;
    local_intr_save(intr_flag);
    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    lsatp(current->pgdir);
    flush_tlb();
    /* 基础编译选项可能未声明 Zifencei，本处显式启用这一条指令。 */
    asm volatile(".option push\n\t.option arch, +zifencei\n\t"
                 "fence.i\n\t.option pop" ::: "memory");
    if (old_mm != NULL && mm_count_dec(old_mm) == 0)
    {
        exit_mmap(old_mm);
        put_pgdir(old_mm);
        mm_destroy(old_mm);
    }

    struct trapframe *tf = current->tf;
    memset(tf, 0, sizeof(*tf));
    tf->gpr.sp = USTACKTOP;
    tf->epc = elf.e_entry;
    tf->status = (read_csr(sstatus) & ~(SSTATUS_SPP | SSTATUS_SIE)) | SSTATUS_SPIE;
    local_intr_restore(intr_flag);
    return 0;

failed:
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    return ret;
}

int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    char local_name[PROC_NAME_LEN + 1] = {0};
    if (len > PROC_NAME_LEN)
    {
        len = PROC_NAME_LEN;
    }
    if ((len != 0 && !exec_access(current->mm, name, len, 0)) ||
        size == 0 || !exec_access(current->mm, binary, size, 0))
    {
        return -E_INVAL;
    }
    if (len != 0)
    {
        memcpy(local_name, name, len);
    }

    int ret = load_icode(binary, size);
    if (ret == 0)
    {
        set_proc_name(current, local_name);
    }
    return ret;
}

static int
kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    struct trapframe tf;
    struct trapframe *previous = current->tf;
    bool intr_flag;
    local_intr_save(intr_flag);
    current->tf = &tf;
    int ret = do_execve(name, strlen(name), binary, size);
    if (ret != 0)
    {
        current->tf = previous;
        local_intr_restore(intr_flag);
        return ret;
    }

    static_assert(sizeof(struct trapframe) == 36 * sizeof(uintptr_t));
    struct trapframe *stack_tf = (struct trapframe *)(current->kstack + KSTACKSIZE) - 1;
    current->tf = stack_tf;
    extern void exec_user_return(struct trapframe *src, struct trapframe *dst)
        __attribute__((noreturn));
    exec_user_return(&tf, stack_tf);
}


//lab5 function3 2410849
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    if (nr_process >= MAX_PROCESS) return -E_NO_FREE_PROC;
    struct proc_struct *proc = alloc_proc();
    if (proc == NULL) return -E_NO_MEM;
    proc->parent = current;
    int ret = setup_kstack(proc);
    if (ret != 0) goto bad_proc;
    ret = copy_mm(clone_flags, proc);
    if (ret != 0) goto bad_stack;
    copy_thread(proc, stack, tf);
    bool intr_flag;
    local_intr_save(intr_flag);
    proc->pid = get_pid();
    hash_proc(proc);
    set_links(proc);
    wakeup_proc(proc);
    local_intr_restore(intr_flag);
    return proc->pid;
bad_stack:
    put_kstack(proc);
bad_proc:
    kfree(proc);
    return ret;
}


//lab5 function4 2410878（组员1：进程退出与控制）
int do_exit(int error_code)
{
    // idleproc 和 initproc 是系统的基础，不允许退出
    if (current == idleproc)
    {
        panic("idleproc exit.\n");
    }
    if (current == initproc)
    {
        panic("initproc exit.\n");
    }

    struct mm_struct *mm = current->mm;
    if (mm != NULL)
    {
        // 先切到内核页表，再释放用户页表：顺序反了会导致 CPU 用一张
        // 已经被回收的页表继续取指
        lsatp(boot_pgdir_pa);
        // mm 可能被多个进程共享（CLONE_VM），引用计数归零才真正释放
        if (mm_count_dec(mm) == 0)
        {
            exit_mmap(mm);  // 解除所有 vma 的映射并回收物理页
            put_pgdir(mm);  // 释放页表本身
            mm_destroy(mm); // 释放 mm 结构和 vma
        }
        current->mm = NULL;
    }

    current->state = PROC_ZOMBIE;
    current->exit_code = error_code;

    bool intr_flag;
    struct proc_struct *proc;
    local_intr_save(intr_flag);
    {
        // 父进程可能正睡在 do_wait 里等我退出，叫醒它来收尸
        proc = current->parent;
        if (proc->wait_state == WT_CHILD)
        {
            wakeup_proc(proc);
        }

        // 把剩下的子进程过继给 initproc
        while (current->cptr != NULL)
        {
            proc = current->cptr;
            current->cptr = proc->optr;

            proc->yptr = NULL;
            if ((proc->optr = initproc->cptr) != NULL)
            {
                initproc->cptr->yptr = proc;
            }
            proc->parent = initproc;
            initproc->cptr = proc;

            // 如果这个孩子已经是僵尸，initproc 得立刻知道去回收它
            if (proc->state == PROC_ZOMBIE)
            {
                if (initproc->wait_state == WT_CHILD)
                {
                    wakeup_proc(initproc);
                }
            }
        }
    }
    local_intr_restore(intr_flag);

    // 自己已经是僵尸，继续占用 CPU 没有意义，交给调度器
    schedule();
    panic("do_exit will not return!! %d.\n", current->pid);
}

int do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

int do_kill(int pid)
{
    struct proc_struct *proc;
    if ((proc = find_proc(pid)) != NULL)
    {
        if (!(proc->flags & PF_EXITING))
        {
            proc->flags |= PF_EXITING;
            // 睡着的进程不会自己进内核，需要先叫醒它
            if (proc->state == PROC_SLEEPING)
            {
                wakeup_proc(proc);
            }
            return 0;
        }
        // 已经在退出流程里，直接返回成功
        return 0;
    }
    return -E_INVAL;
}


#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 function2 2410625

static int
user_main(void *arg)
{
#ifdef TEST
    return KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    return KERNEL_EXECVE(priority);
#endif
}

static int
init_main(void *arg)
{
    size_t refs_before = 0;
    for (size_t i = 0; i < npage - nbase; i++)
        if (!PageReserved(pages + i)) refs_before += page_ref(pages + i);
    int pid = kernel_thread(user_main, NULL, 0);
    if (pid < 0)
    {
        panic("create user_main failed: %e", pid);
    }

    while (do_wait(0, NULL) == 0)
    {
        schedule();
    }

    cprintf("all user-mode processes have quit.\n");
    assert(initproc->cptr == NULL && nr_process == 2);
    assert(list_next(&proc_list) == &initproc->list_link);
    assert(list_next(list_next(&proc_list)) == &proc_list);
    size_t refs_after = 0;
    for (size_t i = 0; i < npage - nbase; i++)
        if (!PageReserved(pages + i)) refs_after += page_ref(pages + i);
    // SLOB caches free heap pages; verify mapping references separately.
    assert(refs_after == refs_before);
    cprintf("init check memory pass.\n");
#ifdef DEBUG_GRADE
    extern void kmonitor(struct trapframe *tf);
    kmonitor(NULL);
#endif

    /* init 始终保留。所有用户进程收束后阻塞自己，将 CPU 交给 idle。 */
    bool intr_flag;
    local_intr_save(intr_flag);
    current->state = PROC_SLEEPING;
    schedule();
    panic("initproc woke up without children");
}

void proc_init(void)
{
    int i;

    list_init(&proc_list);
    for (i = 0; i < HASH_LIST_SIZE; i++)
    {
        list_init(hash_list + i);
    }

    if ((idleproc = alloc_proc()) == NULL)
    {
        panic("cannot alloc idleproc.\n");
    }

    // idleproc 不是 fork 出来的线程，而是直接复用当前执行现场：
    // 内核栈就是 boot 栈，pid 固定为 0，并且它是唯一持有 current 的初始线程
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1; // 让它在 cpu_idle 里立刻交出 CPU 去跑 initproc
    set_proc_name(idleproc, "idle");
    nr_process++;

    current = idleproc;

    int pid = kernel_thread(init_main, "Hello world!!", 0);
    if (pid <= 0)
    {
        panic("create init_main failed.\n");
    }

    initproc = find_proc(pid);
    if (initproc == NULL)
    {
        panic("find_proc(init_main) failed.\n");
    }
    set_proc_name(initproc, "init");
}

// For lab6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}


