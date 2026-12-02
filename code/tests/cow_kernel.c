#include <assert.h>
#include <error.h>
#include <mmu.h>
#include <pmm.h>
#include <proc.h>
#include <riscv.h>
#include <stdio.h>
#include <string.h>
#include <vmm.h>

#define DATA UTEXT
#define TEXT (DATA + PTSIZE)

static const struct pmm_manager *real_manager;
static struct pmm_manager failing_manager;
static int allocations_left;

static struct Page *fail_alloc(size_t n)
{
    if (allocations_left == 0) return NULL;
    allocations_left--;
    return real_manager->alloc_pages(n);
}

static void fail_after(int n)
{
    real_manager = pmm_manager;
    failing_manager = *real_manager;
    failing_manager.alloc_pages = fail_alloc;
    allocations_left = n;
    pmm_manager = &failing_manager;
}

static void stop_failing(void) { pmm_manager = real_manager; }

static struct mm_struct *new_mm(void)
{
    struct mm_struct *mm = mm_create();
    struct Page *root = alloc_page();
    assert(mm != NULL && root != NULL);
    mm->pgdir = page2kva(root);
    memcpy(mm->pgdir, boot_pgdir_va, PGSIZE);
    return mm;
}

static void destroy_mm(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);
    exit_mmap(mm);
    free_page(kva2page(mm->pgdir));
    mm_destroy(mm);
}

static struct mm_struct *parent_mm(void)
{
    struct mm_struct *mm = new_mm();
    assert(mm_map(mm, DATA, 3 * PGSIZE, VM_READ | VM_WRITE, NULL) == 0);
    assert(mm_map(mm, TEXT, PGSIZE, VM_READ | VM_EXEC, NULL) == 0);
    for (int i = 0; i < 2; i++) {
        struct Page *page = pgdir_alloc_page(mm->pgdir, DATA + i * PGSIZE, PTE_U | PTE_R | PTE_W);
        assert(page != NULL);
        memset(page2kva(page), 0x31 + i, PGSIZE);
    }
    struct Page *text = pgdir_alloc_page(mm->pgdir, TEXT, PTE_U | PTE_R | PTE_X);
    assert(text != NULL);
    memset(page2kva(text), 0x55, PGSIZE);
    return mm;
}

static struct Page *mapped(struct mm_struct *mm, uintptr_t va)
{
    struct Page *page = get_page(mm->pgdir, va, NULL);
    assert(page != NULL);
    return page;
}

static void check_copy_and_faults(void)
{
    struct mm_struct *a = parent_mm(), *b = new_mm(), *eager = new_mm();
    assert(mm_map(eager, DATA, 3 * PGSIZE, VM_READ | VM_WRITE, NULL) == 0);
    assert(copy_range(eager->pgdir, a->pgdir, DATA, DATA + 3 * PGSIZE, 0) == 0);
    assert(mapped(eager, DATA) != mapped(a, DATA));
    assert(memcmp(page2kva(mapped(eager, DATA)), page2kva(mapped(a, DATA)), PGSIZE) == 0);
    assert(dup_mmap(b, a) == 0 && b->map_count == a->map_count);
    assert(find_vma(b, DATA)->vm_flags == (VM_READ | VM_WRITE));
    assert(mapped(a, DATA) == mapped(b, DATA) && page_ref(mapped(a, DATA)) == 2);
    assert((*get_pte(a->pgdir, DATA, 0) & (PTE_W | PTE_COW)) == PTE_COW);
    assert((*get_pte(b->pgdir, DATA, 0) & (PTE_W | PTE_COW)) == PTE_COW);
    assert(!(*get_pte(b->pgdir, TEXT, 0) & (PTE_W | PTE_COW)));
    assert(get_page(b->pgdir, DATA + 2 * PGSIZE, NULL) == NULL);
    cprintf("[COW] eager copy, VMA inheritance, shared PPN, permissions PASS\n");

    struct Page *old = mapped(a, DATA);
    pte_t before = *get_pte(b->pgdir, DATA, 0);
    fail_after(0);
    assert(do_pgfault(b, CAUSE_STORE_PAGE_FAULT, DATA) == -E_NO_MEM);
    stop_failing();
    assert(*get_pte(b->pgdir, DATA, 0) == before && page_ref(old) == 2);
    assert(do_pgfault(b, CAUSE_STORE_PAGE_FAULT, DATA + 17) == 0);
    assert(mapped(b, DATA) != old && page_ref(old) == 1);
    assert(memcmp(page2kva(mapped(b, DATA)), page2kva(old), PGSIZE) == 0);
    *(char *)page2kva(mapped(b, DATA)) = 0x77;
    assert(*(char *)page2kva(old) == 0x31);
    fail_after(0);
    assert(do_pgfault(a, CAUSE_STORE_PAGE_FAULT, DATA) == 0);
    stop_failing();
    assert(mapped(a, DATA) == old && (*get_pte(a->pgdir, DATA, 0) & PTE_W));
    cprintf("[COW] OOM leaves mapping intact, child split, ref=1 reuse PASS\n");

    before = *get_pte(b->pgdir, TEXT, 0);
    assert(do_pgfault(b, CAUSE_STORE_PAGE_FAULT, TEXT) == -E_INVAL);
    assert(*get_pte(b->pgdir, TEXT, 0) == before);
    assert(do_pgfault(b, CAUSE_STORE_PAGE_FAULT, USERBASE - PGSIZE) == -E_INVAL);
    assert(do_pgfault(b, CAUSE_FETCH_PAGE_FAULT, DATA + 2 * PGSIZE) == -E_INVAL);
    assert(get_page(b->pgdir, DATA + 2 * PGSIZE, NULL) == NULL);
    assert(do_pgfault(b, CAUSE_LOAD_PAGE_FAULT, DATA + 2 * PGSIZE) == 0);
    char *zero = page2kva(mapped(b, DATA + 2 * PGSIZE));
    for (int i = 0; i < PGSIZE; i++) assert(zero[i] == 0);
    assert(mm_map(b, TEXT + PTSIZE, 2 * PGSIZE, VM_READ | VM_WRITE | VM_STACK, NULL) == 0);
    assert(do_pgfault(b, CAUSE_STORE_PAGE_FAULT, TEXT + PTSIZE) == -E_INVAL);
    cprintf("[COW] read-only, invalid access, zero-fill, stack guard PASS\n");
    destroy_mm(eager);
    destroy_mm(b);
    destroy_mm(a);
}

static void check_copyout_and_nested_fork(void)
{
    struct mm_struct *a = parent_mm(), *b = new_mm(), *c = new_mm();
    assert(dup_mmap(b, a) == 0 && dup_mmap(c, b) == 0);
    struct Page *shared = mapped(a, DATA);
    assert(page_ref(shared) == 3 && mapped(c, DATA) == shared);
    // Deliberately reproduce a stale physical-alias write in this test only.
    *(char *)page2kva(shared) = 0x66;
    assert(*(char *)page2kva(mapped(b, DATA)) == 0x66);
    *(char *)page2kva(shared) = 0x31;
    char value[2] = {0x11, 0x22};
    assert(!copy_to_user(b, (void *)TEXT, value, 1));
    assert(*(char *)page2kva(mapped(a, TEXT)) == 0x55);
    assert(copy_to_user(b, (void *)(DATA + PGSIZE - 1), value, sizeof(value)));
    assert(((char *)page2kva(mapped(a, DATA)))[PGSIZE - 1] == 0x31);
    assert(((char *)page2kva(mapped(b, DATA)))[PGSIZE - 1] == 0x11);
    assert(*(char *)page2kva(mapped(a, DATA + PGSIZE)) == 0x32);
    assert(*(char *)page2kva(mapped(b, DATA + PGSIZE)) == 0x22);
    assert(page_ref(shared) == 2);
    assert(do_pgfault(a, CAUSE_STORE_PAGE_FAULT, DATA) == 0);
    *(char *)page2kva(mapped(a, DATA)) = 0x44;
    assert(*(char *)page2kva(mapped(c, DATA)) == 0x31);
    assert(copy_to_user(b, (void *)(DATA + 2 * PGSIZE), value, 1));
    assert(*(char *)page2kva(mapped(b, DATA + 2 * PGSIZE)) == 0x11);
    assert(!copy_to_user(b, (void *)(USERTOP - 1), value, sizeof(value)));
    cprintf("[COW] nested fork, parent-first write, cross-page kernel copyout PASS\n");
    cprintf("[COW] unsafe-alias reproduction and guarded copyout PASS\n");
    destroy_mm(a);
    destroy_mm(c);
    destroy_mm(b);
}

static void check_dup_rollback(void)
{
    struct mm_struct *a = parent_mm();
    for (int budget = 0; budget <= 2; budget++) {
        size_t free_before = nr_free_pages();
        struct mm_struct *b = new_mm();
        fail_after(budget);
        assert(dup_mmap(b, a) == -E_NO_MEM);
        stop_failing();
        destroy_mm(b);
        assert(page_ref(mapped(a, DATA)) == 1);
        assert(nr_free_pages() == free_before);
    }
    destroy_mm(a);
    cprintf("[COW] partial page-table allocation and dup_mmap rollback PASS\n");
}

void check_cow(void)
{
    size_t free_before = nr_free_pages();
    check_copy_and_faults();
    check_copyout_and_nested_fork();
    check_dup_rollback();
    assert(nr_free_pages() == free_before);
    cprintf("[COW] all kernel checks PASS, no physical-page leak\n");
}

void check_fork_rollback(void)
{
    struct mm_struct *mm = parent_mm();
    struct mm_struct *saved = current->mm;
    current->mm = mm;
    mm_count_inc(mm);
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    struct proc_struct *child_before = current->cptr;
    for (int budget = 0; budget <= 4; budget++) {
        size_t free_before = nr_free_pages();
        fail_after(budget);
        assert(do_fork(0, USTACKTOP, &tf) == -E_NO_MEM);
        stop_failing();
        assert(current->cptr == child_before && nr_free_pages() == free_before);
        assert(page_ref(mapped(mm, DATA)) == 1 && mm_count(mm) == 1);
    }
    current->mm = saved;
    mm_count_dec(mm);
    destroy_mm(mm);
    cprintf("[COW] do_fork allocation failures roll back PCB, stack, mm and links PASS\n");
}
