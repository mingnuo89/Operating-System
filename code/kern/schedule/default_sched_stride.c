#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 function3 2410849
#define BIG_STRIDE 0x7fffffffU

static int
proc_stride_comp_f(void *a, void *b)
{
    struct proc_struct *left = le2proc(a, lab6_run_pool);
    struct proc_struct *right = le2proc(b, lab6_run_pool);
    // Runnable strides stay less than half a uint32_t cycle apart.
    int32_t delta = (int32_t)(left->lab6_stride - right->lab6_stride);
    if (delta == 0)
        return (left->pid > right->pid) - (left->pid < right->pid);
    return delta < 0 ? -1 : 1;
}

static void
stride_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->lab6_run_pool = NULL;
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
    rq->stride_floor = 0;
}

static void
stride_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);
    // Only schedule() requeues current. Wakeups join at the last minimum.
    if (current != NULL && proc != current)
        proc->lab6_stride = rq->stride_floor;
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool,
                                        &proc->lab6_run_pool, proc_stride_comp_f);
    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
        proc->time_slice = rq->max_time_slice;
    proc->rq = rq;
    rq->proc_num++;
}

static void
stride_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq);
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool,
                                        &proc->lab6_run_pool, proc_stride_comp_f);
    skew_heap_init(&proc->lab6_run_pool);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
stride_pick_next(struct run_queue *rq)
{
    if (rq->lab6_run_pool == NULL)
        return NULL;

    // schedule() removes this root immediately, without comparing it again.
    struct proc_struct *proc = le2proc(rq->lab6_run_pool, lab6_run_pool);
    rq->stride_floor = proc->lab6_stride;
    uint32_t priority = proc->lab6_priority;
    uint32_t step = priority ? BIG_STRIDE / priority : BIG_STRIDE;
    proc->lab6_stride += step ? step : 1;
    return proc;
}

static void
stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->time_slice > 0)
        proc->time_slice--;
    if (proc->time_slice == 0)
        proc->need_resched = 1;
}

struct sched_class stride_sched_class = {
    .name = "stride_scheduler",
    .init = stride_init,
    .enqueue = stride_enqueue,
    .dequeue = stride_dequeue,
    .pick_next = stride_pick_next,
    .proc_tick = stride_proc_tick,
};
