#include <assert.h>
#include <clock.h>
#include <default_sched.h>
#include <proc.h>
#include <stdarg.h>
#include <stdio.h>

extern int puts(const char *);
extern int vprintf(const char *, va_list);
extern int printf(const char *, ...);
extern void abort(void) __attribute__((noreturn));
void test_lab6_stride_scheduler(void);

volatile size_t ticks;
struct proc_struct *current;

void __panic(const char *file, int line, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    printf("%s:%d: ", file, line);
    vprintf(fmt, args);
    va_end(args);
    puts("");
    abort();
}

int cprintf(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    int written = vprintf(fmt, args);
    va_end(args);
    return written;
}

static void test_stride_wrap(void)
{
    struct sched_class *sched = &stride_sched_class;
    struct run_queue rq = {0};
    struct proc_struct first = {.pid = 1, .lab6_stride = 0xfffffff0U};
    struct proc_struct second = {.pid = 2, .lab6_stride = 0x10U};
    sched->init(&rq);
    assert(sched->pick_next(&rq) == NULL);
    sched->enqueue(&rq, &first);
    sched->enqueue(&rq, &second);
    assert(sched->pick_next(&rq) == &first);
    assert(first.lab6_stride == 0x7fffffefU);
    sched->dequeue(&rq, &first);
    sched->enqueue(&rq, &first);
    assert(sched->pick_next(&rq) == &second);
    sched->dequeue(&rq, &second);
    sched->dequeue(&rq, &first);
    assert(rq.proc_num == 0 && rq.lab6_run_pool == NULL);
}

static void test_stride_shares(void)
{
    struct sched_class *sched = &stride_sched_class;
    struct run_queue rq = {0};
    struct proc_struct jobs[] = {
        {.pid = 1, .lab6_priority = 1},
        {.pid = 2, .lab6_priority = 2},
        {.pid = 3, .lab6_priority = 3},
    };
    sched->init(&rq);
    for (int i = 0; i < 3; i++)
        sched->enqueue(&rq, &jobs[i]);
    for (int i = 0; i < 600; i++) {
        struct proc_struct *proc = sched->pick_next(&rq);
        assert(proc != NULL);
        sched->dequeue(&rq, proc);
        proc->runs++;
        sched->enqueue(&rq, proc);
    }
    for (int i = 0; i < 3; i++)
        assert(jobs[i].runs == 100 * (i + 1));
}

static void test_hrrn(void)
{
    struct sched_class *sched = &hrrn_sched_class;
    struct run_queue rq = {0};
    struct proc_struct long_job = {.hrrn_burst = 8};
    struct proc_struct short_job = {.hrrn_burst = 2};
    struct proc_struct new_job = {0};
    list_init(&long_job.run_link);
    list_init(&short_job.run_link);
    list_init(&new_job.run_link);
    sched->init(&rq);
    assert(sched->pick_next(&rq) == NULL);
    ticks = 100;
    sched->enqueue(&rq, &long_job);
    ticks = 102;
    sched->enqueue(&rq, &short_job);
    ticks = 106;
    sched->enqueue(&rq, &new_job);
    assert(new_job.hrrn_estimate == MAX_TIME_SLICE);
    assert(sched->pick_next(&rq) == &short_job);
    sched->dequeue(&rq, &short_job);
    assert(short_job.rq == NULL && list_empty(&short_job.run_link));
    for (int i = 0; i < 9; i++)
        sched->proc_tick(&rq, &short_job);
    assert(short_job.hrrn_burst == 9 && short_job.need_resched == 0);
    ticks += 9;
    sched->enqueue(&rq, &short_job);
    assert(short_job.hrrn_estimate == 9 && short_job.hrrn_burst == 0);
    assert(sched->pick_next(&rq) == &long_job);
    sched->dequeue(&rq, &long_job);
    assert(sched->pick_next(&rq) == &new_job);
    sched->dequeue(&rq, &new_job);
    sched->dequeue(&rq, &short_job);

    sched->enqueue(&rq, &new_job);
    sched->enqueue(&rq, &short_job);
    assert(sched->pick_next(&rq) == &new_job);
    sched->dequeue(&rq, &new_job);
    sched->dequeue(&rq, &short_job);
    assert(rq.proc_num == 0 && sched->pick_next(&rq) == NULL);
}

static void test_stride_wakeup(void)
{
    struct sched_class *sched = &stride_sched_class;
    struct run_queue rq = {0};
    struct proc_struct running = {.pid = 1, .lab6_stride = 42};
    struct proc_struct sleeper = {.pid = 2, .lab6_stride = 0};

    sched->init(&rq);
    current = &running;
    sched->enqueue(&rq, current);
    assert(sched->pick_next(&rq) == current);
    sched->dequeue(&rq, current);
    sched->enqueue(&rq, &sleeper);
    assert(sleeper.lab6_stride == 42);
    sched->enqueue(&rq, current);
    assert(sched->pick_next(&rq) == &sleeper);
    sched->dequeue(&rq, &sleeper);
    sched->dequeue(&rq, current);
    current = NULL;
}

int main(void)
{
    test_lab6_stride_scheduler();
    test_stride_wrap();
    puts("[Test Stride Wrap] PASS");
    test_stride_wakeup();
    puts("[Test Stride Wakeup] PASS");
    test_stride_shares();
    puts("[Test Stride Shares 100:200:300] PASS");
    test_hrrn();
    puts("[Test HRRN Scheduler] PASS");
    return 0;
}
