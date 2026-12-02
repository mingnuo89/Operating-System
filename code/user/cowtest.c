#include <stdio.h>
#include <ulib.h>

static volatile unsigned char pages[3][4096] __attribute__((aligned(4096)));
static volatile int status __attribute__((aligned(4096)));
static const volatile int read_only = 0x2468;

int main(void)
{
    for (int p = 0; p < 3; p++)
        for (int i = 0; i < 4096; i++) pages[p][i] = p + 1;
    status = -123;
    int observer = fork();
    assert(observer >= 0);
    if (observer == 0) {
        for (int i = 0; i < 32; i++) yield();
        assert(status == -123);
        exit(0);
    }
    int child = fork();
    assert(child >= 0);
    if (child == 0) {
        assert(status == -123);
        for (int p = 0; p < 3; p++) {
            assert(pages[p][0] == p + 1 && pages[p][4095] == p + 1);
            pages[p][0] = 10 + p;
        }
        yield();
        for (int p = 0; p < 3; p++) assert(pages[p][4095] == p + 1);
        exit(73);
    }
    for (int p = 0; p < 3; p++) pages[p][4095] = 20 + p;
    assert(waitpid(child, (int *)&status) == 0 && status == 73);
    assert(waitpid(observer, NULL) == 0);
    for (int p = 0; p < 3; p++) {
        assert(pages[p][0] == p + 1);
        assert(pages[p][4095] == 20 + p);
    }
    cprintf("cowtest: parent and child writes isolated, wait copyout passed.\n");

    child = fork();
    assert(child >= 0);
    if (child == 0) {
        int grandchild = fork();
        assert(grandchild >= 0);
        if (grandchild == 0) { pages[0][1] = 99; exit(9); }
        assert(waitpid(grandchild, (int *)&status) == 0 && status == 9);
        assert(pages[0][1] == 1);
        exit(17);
    }
    assert(waitpid(child, (int *)&status) == 0 && status == 17);
    assert(pages[0][1] == 1);
    cprintf("cowtest: nested fork and exit references passed.\n");

    child = fork();
    assert(child >= 0);
    if (child == 0) {
        *(volatile unsigned char *)(uintptr_t)main = 0;
        exit(0);
    }
    assert(waitpid(child, (int *)&status) == 0 && status != 0);
    assert(read_only == 0x2468);
    cprintf("cowtest: read-only text write rejected.\n");
    cprintf("cowtest pass.\n");
    return 0;
}
