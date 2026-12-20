// Lab6 Challenge 1, 2410878. Run with tools/check_fifo.py.
#include <ulib.h>
#include <stdio.h>

static void run_group(int group, const unsigned int *duration)
{
    int pid[3], status;
    for (int i = 0; i < 3; ++i) {
        // fork creates a private copy of this timestamp in the child.
        unsigned int submitted = gettime_msec();
        pid[i] = fork();
        assert(pid[i] >= 0);
        if (pid[i] == 0) {
            unsigned int start = gettime_msec();
            if (duration == NULL) {
                cprintf("FIFO yield %d\n", i);
                yield();
                cprintf("FIFO resume %d\n", i);
            } else {
                cprintf("FIFO begin %d %d\n", group, i);
                // Keep competing runnable children waiting across multiple ticks.
                unsigned int t = gettime_msec();
                while (gettime_msec() - t < duration[i]) {
                    for (volatile int j = 0; j < 10000; ++j) {}
                }
                unsigned int end = gettime_msec();
                cprintf("FIFO end %d %d %d %d\n", group, i,
                        (int)(start - submitted), (int)(end - submitted));
            }
            exit(0);
        }
    }
    for (int i = 0; i < 3; ++i) {
        assert(waitpid(pid[i], &status) == 0 && status == 0);
    }
}

int main(void)
{
    const unsigned int equal[] = {100, 100, 100};
    const unsigned int mixed[] = {200, 40, 80};
    run_group(0, equal);
    run_group(1, mixed);
    run_group(2, NULL);
    cprintf("FIFO done\n");
    return 0;
}
