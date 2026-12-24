#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 function2 2410625
static void RR_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

// 两种策略都按到达顺序入队，框架负责排除 idle 和保护临界区。
static void queue_push(struct run_queue *rq, struct proc_struct *proc)
{
    assert(list_empty(&proc->run_link));
    list_add_before(&rq->run_list, &proc->run_link);
    proc->rq = rq;
    rq->proc_num++;
}

static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    // 提前让出 CPU 时保留剩余时间片，耗尽后才重新分配。
    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
        proc->time_slice = rq->max_time_slice;
    queue_push(rq, proc);
}

static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq && !list_empty(&proc->run_link));
    assert(rq->proc_num > 0);
    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *RR_pick_next(struct run_queue *rq)
{
    // 只查看队首，由框架随后调用 dequeue 摘链。
    if (list_empty(&rq->run_list))
        return NULL;
    return le2proc(list_next(&rq->run_list), run_link);
}

static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->time_slice > 0)
        proc->time_slice--;
    if (proc->time_slice == 0)
        proc->need_resched = 1;
}

struct sched_class default_sched_class = {
    .name = "RR_scheduler",
    .init = RR_init,
    .enqueue = RR_enqueue,
    .dequeue = RR_dequeue,
    .pick_next = RR_pick_next,
    .proc_tick = RR_proc_tick,
};

// Lab6 Challenge 1 2410625：非抢占式 SJF，未知长度排在已知作业后面。
static struct proc_struct *SJF_pick_next(struct run_queue *rq)
{
    struct proc_struct *best = NULL;
    list_entry_t *head = &rq->run_list;
    for (list_entry_t *link = list_next(head); link != head; link = list_next(link))
    {
        struct proc_struct *candidate = le2proc(link, run_link);
        uint32_t estimate = candidate->sjf_estimate;
        // 严格更短才替换，等长作业和未知作业内部保持 FIFO。
        if (best == NULL || (estimate != 0 &&
            (best->sjf_estimate == 0 || estimate < best->sjf_estimate)))
            best = candidate;
    }
    return best;
}

static void SJF_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    // 用上一段实际占用的 CPU 时间估计下一段，保留从未测得样本的初始估值。
    if (proc->sjf_burst != 0)
        proc->sjf_estimate = proc->sjf_burst;
    proc->sjf_burst = 0;
    queue_push(rq, proc);
}

static void SJF_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    // 只统计执行时间，不触发抢占。饱和计数防止回绕到未知值。
    if (proc->sjf_burst != (uint32_t)-1)
        proc->sjf_burst++;
}

struct sched_class sjf_sched_class = {
    .name = "SJF_scheduler",
    .init = RR_init,
    .enqueue = SJF_enqueue,
    .dequeue = RR_dequeue,
    .pick_next = SJF_pick_next,
    .proc_tick = SJF_proc_tick,
};
