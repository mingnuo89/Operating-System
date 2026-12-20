#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

/*
 * Challenge 1 - FIFO (First-In, First-Out) scheduling.
 *
 * FIFO is non-preemptive: the running process keeps the CPU until it yields,
 * sleeps, or exits.  The run queue is a FIFO list; a process entering the
 * ready queue is appended at the tail and the oldest ready process is picked.
 *
 * Run python3 tools/check_fifo.py in the lab root to test an isolated copy.
 */

static void
FIFO_init(struct run_queue *rq)
{
    list_init(&(rq->run_list));
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

static void
FIFO_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(list_empty(&(proc->run_link)));
    // The list head is a sentinel; inserting before it appends at the tail.
    list_add_before(&(rq->run_list), &(proc->run_link));
    if (proc->time_slice == 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->proc_num++;
}

static void
FIFO_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(!list_empty(&(proc->run_link)) && proc->rq == rq);
    assert(rq->proc_num > 0);
    list_del_init(&(proc->run_link));
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
FIFO_pick_next(struct run_queue *rq)
{
    list_entry_t *le = list_next(&(rq->run_list));
    assert((le == &rq->run_list) == (rq->proc_num == 0));
    if (le == &(rq->run_list))
    {
        return NULL;
    }
    return le2proc(le, run_link);
}

static void
FIFO_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    /*
     * FIFO does not preempt on a timer tick.  Rescheduling still happens when
     * the process voluntarily calls yield/sleep/exit or blocks in wait.
     */
    (void)rq;
    (void)proc;
}

struct sched_class fifo_sched_class = {
    .name = "FIFO_scheduler",
    .init = FIFO_init,
    .enqueue = FIFO_enqueue,
    .dequeue = FIFO_dequeue,
    .pick_next = FIFO_pick_next,
    .proc_tick = FIFO_proc_tick,
};
