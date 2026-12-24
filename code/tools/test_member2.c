// 在 lab6 根目录运行报告中的宿主测试命令。使用课程 PCB、链表和调度类。
#include <proc.h>
#include <default_sched.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <test_lab6.h>

void __panic(const char *file, int line, const char *fmt, ...)
{
    cprintf("FAIL %s:%d\n", file, line);
    __builtin_trap();
}

static void check_order(struct sched_class *policy, const int expected[])
{
    struct run_queue rq = {0};
    struct proc_struct jobs[4] = {0};
    const unsigned lengths[] = {0, 8, 2, 2};
    policy->init(&rq);
    assert(policy->pick_next(&rq) == NULL);
    for (int i = 0; i < 4; i++) {
        list_init(&jobs[i].run_link);
        jobs[i].pid = i + 1;
        jobs[i].sjf_estimate = lengths[i];
        policy->enqueue(&rq, &jobs[i]);
    }
    cprintf("%s:", policy->name);
    for (int i = 0; i < 4; i++) {
        struct proc_struct *p = policy->pick_next(&rq);
        assert(p == &jobs[expected[i] - 1]);
        assert(policy->pick_next(&rq) == p && rq.proc_num == 4 - i);
        cprintf(" %d", p->pid);
        policy->dequeue(&rq, p);
        assert(!p->rq && list_empty(&p->run_link));
    }
    assert(!rq.proc_num && !policy->pick_next(&rq));
    cprintf("\n");
}

int main(void)
{
    test_lab6_rr_scheduler();
    check_order(&default_sched_class, (int[]){1, 2, 3, 4});
    check_order(&sjf_sched_class, (int[]){3, 4, 2, 1});
    struct run_queue rq = {0};
    struct proc_struct a = {0}, b = {0};
    list_init(&a.run_link);
    list_init(&b.run_link);
    struct sched_class *rr = &default_sched_class;
    rr->init(&rq);
    a.time_slice = 2;
    rr->enqueue(&rq, &a);
    rr->enqueue(&rq, &b);
    rr->dequeue(&rq, &a);
    rr->proc_tick(&rq, &a);
    assert(a.time_slice == 1 && !a.need_resched);
    rr->proc_tick(&rq, &a);
    rr->proc_tick(&rq, &a);
    assert(a.need_resched && !a.time_slice);
    rr->enqueue(&rq, &a);
    assert(a.time_slice == MAX_TIME_SLICE && rr->pick_next(&rq) == &b);
    rr->dequeue(&rq, &b);
    b.time_slice = 1;
    sjf_sched_class.proc_tick(&rq, &b);
    assert(!b.need_resched && b.time_slice == 1);
    b.need_resched = 1;
    sjf_sched_class.proc_tick(&rq, &b);
    assert(b.need_resched && b.sjf_burst == 2);
    sjf_sched_class.enqueue(&rq, &b);
    assert(b.sjf_estimate == 2 && b.sjf_burst == 0);
    return cprintf("rotation and tick checks PASS\n") < 0;
}
