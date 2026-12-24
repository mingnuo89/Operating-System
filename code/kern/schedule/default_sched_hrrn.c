#include <proc.h>
#include <assert.h>
#include <clock.h>
#include <default_sched.h>

//lab6 Challenge 1 HRRN 2410849
static void
hrrn_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

static void
hrrn_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);
    if (proc->hrrn_burst > 0)
        proc->hrrn_estimate = proc->hrrn_burst;
    if (proc->hrrn_estimate == 0)
        proc->hrrn_estimate = rq->max_time_slice;
    proc->hrrn_burst = 0;
    proc->hrrn_ready_since = ticks;
    list_add_before(&rq->run_list, &proc->run_link);
    proc->rq = rq;
    rq->proc_num++;
}

static void
hrrn_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq);
    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
hrrn_pick_next(struct run_queue *rq)
{
    struct proc_struct *best = NULL;
    size_t now = ticks;
    list_entry_t *head = &rq->run_list;
    for (list_entry_t *entry = list_next(head); entry != head; entry = list_next(entry)) {
        struct proc_struct *proc = le2proc(entry, run_link);
        // Compare W/S exactly and retain FIFO on a tie.
        if (best == NULL ||
            (__uint128_t)(now - proc->hrrn_ready_since) * best->hrrn_estimate >
            (__uint128_t)(now - best->hrrn_ready_since) * proc->hrrn_estimate)
            best = proc;
    }
    return best;
}

static void
hrrn_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    proc->hrrn_burst++;
}

struct sched_class hrrn_sched_class = {
    .name = "hrrn_scheduler",
    .init = hrrn_init,
    .enqueue = hrrn_enqueue,
    .dequeue = hrrn_dequeue,
    .pick_next = hrrn_pick_next,
    .proc_tick = hrrn_proc_tick,
};
