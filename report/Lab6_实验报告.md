# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab 6: 进程调度 |
| **小组成员** | 2410878-吕明诺、2410625-吴宇轩、2410849-张祖浩 |
| **完成日期** | 2026-12-19 |

### 小组分工

| 成员 | 负责的练习/模块 |
|------|----------------|
| 2410878-吕明诺（组员 1） | 功能模块一：调度器框架准备、代码更新与理解；Challenge 1：FIFO |
| 2410625-吴宇轩（组员 2） | 功能模块二：RR 时间片轮转调度；Challenge 1：SJF |
| 2410849-张祖浩（组员 3） | 功能模块三：Stride 调度；Challenge 1：HRRN |

实验报告按练习分工撰写。吕明诺负责功能模块一、调度框架理解题和 FIFO，吴宇轩负责 RR 和 SJF，张祖浩负责 Stride 和 HRRN。

---

## 一、实验目的

本实验的主要目的是：

1. 理解操作系统的进程调度管理机制，掌握进程状态转换、运行队列管理和进程上下文切换的基本原理。
2. 熟悉 ucore 的系统调度器框架，理解调度机制与调度策略相分离的设计思想。
3. 理解时钟中断、时间片和重新调度标志之间的关系，掌握抢占式进程调度的实现过程。
4. 基于 ucore 调度器框架实现 RR 和 Stride 调度算法，理解时间片轮转和基于优先级的 CPU 时间比例分配机制。
5. 扩展实现 FIFO、SJF 和 HRRN 调度算法，通过设计测试用例，对比不同调度策略的性能、优缺点及适用场景。


---

## 二、实验环境

使用的 AI 工具

| 成员 | AI 编程工具 | 底层模型 |
|------|------------|---------|
| 2410878-吕明诺 | DeepSeek Harness（终端 Agent） | DeepSeek-V4-Flash |  |
| 2410849-张祖浩 | Codex 桌面应用 | GPT 6.1 Sol |
| 2410625-吴宇轩 | codex CTL | GPT 5.6 Sol | 

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

在 Lab5 中，`schedule()` 通过遍历全局进程链表 `proc_list` 选择下一个可运行进程，调度策略与通用调度流程紧密结合，难以灵活实现和切换不同的调度算法。

Lab6 在前序实验的基础上引入了独立的运行队列和调度类，将进程管理、调度机制与具体调度策略进行分离。其中，`proc_list` 仍用于管理系统中的进程，运行队列则专门用于组织等待 CPU 的就绪进程。调度框架通过 `struct sched_class` 提供统一的调度接口，使不同算法能够采用各自的进程选择策略和数据结构，而不需要重新修改通用调度流程。

本实验按照“调度框架准备—RR 调度实现—Stride 调度实现—其他调度算法扩展—性能测试与对比”的顺序展开，逐步实现从基本进程调度到时间片轮转、比例公平调度及其他调度策略的扩展。

### 3.2 功能的逐步实现

1. **恢复前序实验代码。** 补全 Lab2～Lab5 的内存管理、中断处理、进程管理和系统调用代码，为进程的创建、运行和切换提供基础。

2. **完善调度器框架。** 在 `alloc_proc()` 中初始化调度相关字段，完善时钟中断处理逻辑，将时钟节拍传递给调度器，并通过统一调度接口实现进程的入队、出队和选择。

3. **实现 RR 调度算法。** 使用双向链表维护运行队列，通过时间片轮转实现用户进程的抢占式调度，使不同就绪进程能够相对均等地获得 CPU 时间。

4. **实现 Stride 调度算法。** 引入斜堆优先队列，根据进程优先级计算调度步长，选择 Stride 值最小的进程运行，实现按优先级权重比例分配 CPU 时间。

5. **扩展其他调度算法。** 基于统一调度框架实现 FIFO、SJF 和 HRRN 调度算法，进一步验证调度框架的灵活性和可扩展性。

6. **测试与性能分析。** 设计具有不同到达时间、运行时间和优先级的测试任务，分析不同调度算法的执行顺序、响应时间、等待时间和周转时间等指标，总结各算法的特点及适用场景。

---

## 四、实验内容与实现

### 功能模块一：调度器框架准备与代码更新

**负责人：** 2410878-吕明诺

#### 模块功能描述

**需要实现/修改的函数：**

```c
static struct proc_struct *alloc_proc(void);
void interrupt_handler(struct trapframe *tf);
void schedule(void);
```

其中 `alloc_proc()` 和 `interrupt_handler()` 是指导书明确标出的 Lab6 更新点；`schedule()` 是 Lab4 遗留的调度入口，在本实验中被改造为使用 `sched_class` 的通用调度入口。

**功能说明：**

`alloc_proc()` 负责为新进程分配 PCB。Lab5 的实现已经初始化了 `state`、`pid`、`pgdir`、`list_link`、`hash_link` 等字段，Lab6 又给 `proc_struct` 增加了 `rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride` 和 `lab6_priority`。这些字段必须在进程进入调度器之前处于确定状态，否则 RR 的链表节点或 Stride 的斜堆节点会使用未初始化内容。

`interrupt_handler()` 负责分发中断。Lab6 中 `IRQ_S_TIMER` 分支仍然需要调用 `clock_set_next_event()` 和递增 `ticks`，但时间片扣减与重新调度标记不应在中断函数里写死，而要通过 `sched_class_proc_tick(current)` 调用当前调度类的 `proc_tick()`。如果当前进程是 `idleproc`，框架会直接把 `need_resched` 置 1。

在 `schedule()` 中，框架保存并关闭本地中断，清除本次调度请求。仍可运行的普通进程重新入队，`idleproc` 由包装函数过滤。框架选出下一进程并将其移出队列，队列为空时选择 `idleproc`。每次选中都会增加 `runs`，只有 `next != current` 才调用 `proc_run()`。因此，不能直接用 `runs` 统计上下文切换次数。

`alloc_proc()` 的关键初始化为：

```
proc->rq = NULL;
list_init(&proc->run_link);
proc->time_slice = 0;
skew_heap_init(&proc->lab6_run_pool);
proc->lab6_stride = 0;
proc->lab6_priority = 0;
```

这里 `time_slice = 0` 表示尚未分配时间片。链表和斜堆节点各有自己的初始化规则，不能只依靠整块内存清零。新进程初始的 `lab6_priority` 也是 0，用户程序设置优先级前就可能首次被选中。集成 Stride 时，需要在计算步长前处理这一初值。

`interrupt_handler()` 的时钟分支为：

```c
case IRQ_S_TIMER:
    clock_set_next_event();
    ticks++;
    if (current != NULL)
    {
        sched_class_proc_tick(current);
    }
    break;
```

#### 最终提示词

**提示词 1：`alloc_proc()` 调度字段初始化**

````markdown
[PROMPT]
在 ucore Lab6 的 kern/process/proc.c 中，以 Lab5 的 alloc_proc() 为基础完成 Lab6 调度字段初始化。

[RELY]
复用 Lab5 已完成的状态、PID、页目录、进程关系链和哈希链初始化；
使用 struct proc_struct 新增的 rq、run_link、time_slice、lab6_run_pool、
lab6_stride、lab6_priority 字段，以及 list_init()、skew_heap_init() 接口。

[GUARANTEE]
不能删除或改写前序实验对其他 PCB 字段的初始化；
kmalloc 失败必须返回 NULL；
不能提前把新进程加入运行队列；
初始化后进程可以安全进入 RR 链表或 Stride 斜堆。

[SPECIFICATION]
rq 置 NULL；run_link 用 list_init() 初始化；time_slice 置 0；
lab6_run_pool 用 skew_heap_init() 初始化；lab6_stride 置 0；
lab6_priority 置 0；保留 lab6 function1-1 注释，并将 YOUR CODE 替换为学号 2410878。
````

**提示词 2：`interrupt_handler()` 时钟节拍处理**

````markdown
[PROMPT]
在 ucore Lab6 的 kern/trap/trap.c 中更新 interrupt_handler() 的 IRQ_S_TIMER 分支，
使时钟中断把每个节拍交给 Lab6 调度框架。

[RELY]
保留原有中断原因分发、clock_set_next_event() 和时钟计数 ticks；
使用 sched_class_proc_tick(current)，不要在中断处理里直接实现 RR 或 Stride 的时间片策略。

[GUARANTEE]
其他中断原因的处理逻辑不能删除；
current 为 NULL 时不能解引用；
时钟事件必须持续触发；
不能在中断函数中写死某种调度算法。

[SPECIFICATION]
IRQ_S_TIMER 分支：调用 clock_set_next_event()；执行 ticks++；
若 current != NULL，调用 sched_class_proc_tick(current)；然后 break。
保留 lab6 function1-2 注释，并将 YOUR CODE 替换为学号 2410878。
````

#### 实现迭代过程

本模块的实现经历了 3 次迭代。

---

##### 第一次迭代

**遇到的问题：** Lab5 的 `schedule()` 直接扫描 `proc_list`。沿用这个实现会绕过 Lab6 的运行队列，导致新调度类的 `pick_next()` 无法生效。

**问题解决策略：** 复用前序实验的内存管理、进程创建和上下文切换代码，保留 Lab6 的 `sched_init()`、`SYS_gettime` 和 `SYS_lab6_set_priority`，通过调度类完成入队、选择和出队。

**最终结果：** 默认构建在链接阶段提示 `undefined reference to default_sched_class`。当时 RR 调度类尚未合并，阶段验证使用临时副本。

---

##### 第二次迭代

**遇到的问题：** 第一版只恢复了 Lab5 的通用 PCB 字段。清零后的 `run_link` 指针为空，无法满足空链表节点前后指针指向自身的要求。

**问题解决策略：** 在提示词中逐项列出六个新增字段，明确要求使用 `list_init()` 和 `skew_heap_init()`，并禁止在分配 PCB 时提前入队。

**最终结果：** 新进程在唤醒前完成调度字段初始化，分配失败仍返回 `NULL`。

---

##### 第三次迭代

**遇到的问题：** Lab5 每 100 个 tick 才设置一次调度请求，RR 和 Stride 需要按每个 tick 更新剩余时间片。

**问题解决策略：** 把逐次重设时钟、更新计数和检查 `current` 写入提示词，要求调用统一的 `sched_class_proc_tick()`。

**最终结果：** 普通进程由具体调度类处理节拍，空闲进程由框架设置调度标志。临时 RR 的阶段记录显示，`priority` 的五个子进程均退出，父进程完成等待。

---

### 练习：理解调度器框架的实现

**负责人：** 2410878-吕明诺

**（1）`struct sched_class` 中各函数指针的作用和调用时机**

| 成员 | 作用 | 调用时机 |
|------|------|----------|
| `name` | 调度类名称 | `sched_init()` 打印；测试时检查调度类名称 |
| `init(rq)` | 初始化该调度算法的运行队列 | `sched_init()` 选定调度类之后调用一次 |
| `enqueue(rq, proc)` | 把非空闲进程放入该算法的运行队列 | `wakeup_proc()` 把非当前进程变成 RUNNABLE 时；`schedule()` 把仍可运行的当前进程重新入队时 |
| `dequeue(rq, proc)` | 把进程从运行队列移出 | `schedule()` 通过 `pick_next()` 选出下一进程之后 |
| `pick_next(rq)` | 选择下一个要运行的进程，队列为空返回 `NULL` | `schedule()` 中调用 |
| `proc_tick(rq, proc)` | 处理当前进程的一次时钟节拍 | 每个时钟中断经 `sched_class_proc_tick(current)` 调用；`idleproc` 不调用 |

这里使用函数指针而不是在 `sched.c` 中固定写死某个调度算法，是为了分离**调度机制**和**调度策略**。C 语言没有虚函数，但可以用“结构体 + 函数指针”模拟多态：通用框架只依赖 `struct sched_class` 接口，新增算法只需实现自己的五个函数并替换 `sched_class` 指针。这样可以避免在 `schedule()` 中出现大量 `if (算法 == ...)` 分支，也便于单独测试每种算法。

**（2）Lab5 与 Lab6 中 `struct run_queue` 的差异**

Lab5 没有独立的 `struct run_queue`，调度器直接扫描全局 `proc_list` 查找下一个 `PROC_RUNNABLE` 进程。Lab6 增加了：

```c
struct run_queue {
    list_entry_t run_list;
    unsigned int proc_num;
    int max_time_slice;
    skew_heap_entry_t *lab6_run_pool;
};
```

RR 和 FIFO 通过 `run_list` 进行队尾插入、队首选择和已知节点删除，这些操作均为 O(1)。Stride 要反复选取累计值最小的进程。无序链表需要 O(n) 扫描，斜堆从根节点取得最小值只需 O(1)，插入和删除堆顶的均摊复杂度为 O(log n)。

Lab6 的框架要求同一套通用代码支持多种算法，所以 `run_queue` 同时保留链表和斜堆两种结构，具体使用哪一种由调度类决定。`proc_num` 和 `max_time_slice` 是不同算法共享的公共状态。

**（3）`sched_init()`、`wakeup_proc()`、`schedule()` 的解耦作用**

- **`sched_init()`**：Lab5 没有这个函数。Lab6 在初始化时绑定当前调度类、设置 `rq` 和时间片上限，并调用 `sched_class->init(rq)`。这把“框架初始化”和“具体算法的队列初始化”分开了。
- **`wakeup_proc()`**：Lab5 只改变进程状态和等待状态；Lab6 在进程不是当前进程时调用 `sched_class_enqueue(proc)`，让新变为 RUNNABLE 的进程真正进入调度类的队列。
- **`schedule()`**：Lab5 扫描 `proc_list`；Lab6 只做通用流程：清 `need_resched`、当前普通进程仍可运行时入队、调用 `pick_next()`、调用 `dequeue()`、回退 `idleproc`、必要时调用 `proc_run()`。

这些函数只通过 `sched_class` 接口访问算法，因此 `sched.c` 不需要知道队列是链表还是斜堆，也不需要了解时间片的具体扣减策略。

**（4）调度类初始化流程**

内核启动后，`kern/init/entry.S` 的入口代码建立内核栈和启动页表，跳转到 `kern_init()`。`kern_init()` 依次完成控制台、DTB、物理内存、中断控制器、trap 入口、虚拟内存的初始化，然后调用 `sched_init()`。`sched_init()` 默认将全局 `sched_class` 指向 `stride_sched_class`，让 `rq` 指向静态运行队列 `__rq`，设置 `rq->max_time_slice = MAX_TIME_SLICE`，并调用 `sched_class->init(rq)`。之后 `proc_init()` 创建 `idleproc` 和 `initproc`，最后在 `clock_init()` 和 `intr_enable()` 后进入 `cpu_idle()`。

定义 `LAB6_HRRN` 后，`sched_init()` 将调度类切换为 `hrrn_sched_class`。

**（5）完整的进程调度流程与 `need_resched` 的作用**

下图以时钟中断为主线，展示普通用户进程、内核态中断和空闲进程的不同返回路径。主动阻塞或退出时，内核也可以直接调用 `schedule()`。

```mermaid
flowchart TD
    A["时钟中断 → __alltraps 保存现场"] --> B["trap → trap_dispatch → interrupt_handler"]
    B --> C["设置下一次时钟事件，ticks 加一"]
    C --> D{"current 有效？"}
    D -->|否| E["恢复被中断的现场"]
    D -->|是| F["sched_class_proc_tick"]
    F --> G{"当前为 idleproc？"}
    G -->|是| H["设置 need_resched，返回内核态"]
    H --> I["cpu_idle 循环检查标志"]
    I --> S["schedule 关闭本地中断，清除调度请求"]
    G -->|否| J{"调度类的 proc_tick"}
    J -->|RR 或 Stride| K["消耗时间片，耗尽时设置 need_resched"]
    J -->|FIFO| L["保持原有调度标志"]
    K --> M{"被中断时在用户态？"}
    L --> M
    M -->|否| N["恢复内核执行，保留调度请求"]
    M -->|是| O{"已标记退出？"}
    O -->|是| P["do_exit 置为僵尸态"] --> S
    O -->|否| Q{"need_resched 已置位？"}
    Q -->|否| R["恢复现场，sret 返回用户态"]
    Q -->|是| S
    S --> T{"仍可运行且不是 idleproc？"}
    T -->|是| U["enqueue 将当前进程重新入队"] --> V["pick_next 选择进程"]
    T -->|否| V
    V --> W{"选中进程？"}
    W -->|是| X["dequeue 移出选中进程"] --> Z["增加 next 的 runs"]
    W -->|否| Y["选择 idleproc"] --> Z
    Z --> AA{"next 与 current 不同？"}
    AA -->|否| AB["恢复中断状态，返回调用点"]
    AA -->|是| AC["proc_run 按需切换页表，再调用 switch_to"]
    AC --> AD["从目标进程的内核上下文继续执行"]
```

**为什么要有 `need_resched`？** 时钟中断可能发生在内核正在处理系统调用时。此时可以记下请求，等外层 `trap()` 即将返回用户态再检查。主动调用 `yield()` 时，`sys_yield()` 经 `do_yield()` 设置同一标志。两个事件来源不同，最终共用调度入口。

**调用一次 `schedule()` 一定会切换进程吗？** 假设只有 A 可运行，A 主动让出 CPU 后会先进入空队列，再被选中并出队。此时 `next == current`，无需调用 `switch_to()`。这也解释了为什么单进程的 `yield pass.` 不能证明多个进程按 FIFO 顺序执行。

**切换后从哪里继续？** `trapframe` 记录被中断的寄存器和返回地址，`context` 保存内核调用链中的 `ra`、`sp` 和 `s0～s11`。若 B 曾在 `schedule()` 中切出，恢复 B 后会沿 B 的调用链继续；首次运行的进程则通过预设的 `forkret` 入口启动。

**（6）添加新调度算法需要修改哪些代码**

以 Stride 为例：

1. 在 `kern/schedule/default_sched_stride.c` 中实现 `proc_stride_comp_f()`、`stride_init()`、`stride_enqueue()`、`stride_dequeue()`、`stride_pick_next()`、`stride_proc_tick()` 和 `stride_sched_class`；
2. 当前 `default_sched.h` 已声明 `stride_sched_class`。加入其他新算法时，按同样的方式声明调度类，并确保源文件位于 Makefile 收集的 `kern/schedule/` 目录中。
3. 在 `sched_init()` 中通过 `sched_class = &stride_sched_class;` 绑定 Stride。

`trap.c` 的时钟处理、`sched.c` 的通用调度流程、`proc.c` 的 PCB 初始化和 `wakeup_proc()` 都不需要针对 Stride 增加特殊分支。FIFO 的实现也采用同样方式：新增 `default_sched_fifo.c`，在 `default_sched.h` 声明，测试时临时切换 `sched_init()` 中的指针，测试后切回默认类。

---

### 功能模块三：Stride 调度

**负责人　2410849 张祖浩**

#### 模块功能描述

优先级为 3 的进程和优先级为 1 的进程，每次最多都能运行 5 个 tick。Stride 让前者更频繁地被选中。两个进程每次都用完整个时间片时，前者长期获得的 CPU 时间约为后者的三倍。

`kern/schedule/default_sched_stride.c` 中的比较函数和五个调度接口如下。

```c
static int proc_stride_comp_f(void *a, void *b);
static void stride_init(struct run_queue *rq);
static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *stride_pick_next(struct run_queue *rq);
static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);
```

就绪进程按累计值 `lab6_stride` 排成斜堆。每次取堆顶，把选中进程的累计值加上 `BIG_STRIDE / priority`。权重越大，步长越小，这个进程就越早有机会再次排到堆顶。

#### 累计值回绕后怎样比较

假设 A 的累计值是 `0xfffffff0`，B 刚越过 32 位边界，累计值是 `0x00000010`。直接比大小会选中 B，实际却是 A 落后了 32。用无符号数做 A 减 B，结果为 `0xffffffe0`，转成 `int32_t` 后是 −32，因此先选 A。

![图 1　斜堆比较函数中的 32 位减法](images/member3/01-compare.png)

*图 1　斜堆比较函数中的 32 位减法*

这样比较有个条件，两个累计值之间的实际距离要小于 2³¹。设当前最小值为 m，最大步长 B 取 2³¹−1。开始时所有进程的累计值相同。如果某一轮开始时所有值都落在 [m, m+B] 内，这一轮只给最小值加上至多 B，其余值不变，更新后仍在这个区间内。下一轮最小值只会向前移，所以最大差距始终不超过 B。

进程睡眠期间，其他进程的累计值还在增长。为避免唤醒后带回很早以前的值，`stride_pick_next()` 先用 `stride_floor` 记下本轮最小值。`stride_enqueue()` 给新建和唤醒的进程分配这个起点。当前进程因时间片耗尽重新入队时，保留上一次增加的步长。

![图 2　选取堆顶、累加步长和扣减时间片](images/member3/02-pick.png)

*图 2　选取堆顶、累加步长和扣减时间片*

堆顶加完步长后，可能已经大于它的子节点。`schedule()` 紧接着就把它出队，删除堆顶只需合并左右子堆。出队时清空 `proc->rq` 和堆节点，队列计数减一。下次入队时，剩余时间片在有效范围内就继续使用。

#### 最终提示词

```text
[PROMPT]
请在 ucore Lab 6 的 kern/schedule/default_sched_stride.c 中完成
功能模块三，实现基于斜堆的 Stride 调度器，并在 sched_init 中启用它。

[RELY]
以 sched.h 中的 sched_class、run_queue 和 proc.h 中的 proc_struct 为准。
使用 libs/skew_heap.h 提供的插入和删除操作，用 le2proc 取得所属进程。
schedule 在 pick_next 返回后立即调用 dequeue，时钟中断通过
sched_class_proc_tick 将节拍交给当前调度类。

[GUARANTEE]
通过 stride_sched_class 导出五个调度接口，名称为 stride_scheduler。
保持队列元素数、进程的 rq 指针和斜堆节点一致。空队列返回 NULL。
保留现有调度接口和官方测试，避免重复出队。处理首次运行、阻塞后唤醒、
优先级为零、步长取整为零以及 32 位无符号累计值回绕的情况。

[SPECIFICATION]
1. 初始化空斜堆、进程数和时间片上限。进程入队时保留有效的剩余时间片。
2. 实现 proc_stride_comp_f。以 2^31-1 为最大步长，先做无符号减法，
   再按有符号差值判断先后。说明该比较成立的条件及唤醒时如何维持它。
3. 每次选中堆顶后只累加一次步长。按 BIG_STRIDE / priority 计算，
   优先级为 0 时按 1 处理，步长至少为 1。时间片到期时置 need_resched。
4. 调用官方 Stride 单项测试，再验证跨越 0xffffffff 的比较顺序。
   让三个持续就绪的进程以 1、2、3 的固定权重参与 600 次选择，
   检查选中次数。运行 user/priority.c，解释循环计数与调度次数的关系。
```

#### 实现迭代过程

最初用 `priority.c` 测试时，五个进程的优先级依次为 1 到 5，程序打印的却是 `1 2 2 3 3`。查到 `sched result` 的计算式后，我加了一组固定权重的测试，直接统计 `pick_next()` 选中每个进程的次数。即使连续两次选中同一个进程、没有发生上下文切换，也分别计数。

另一组测试用 `0xfffffff0` 和 `0x10` 检查回绕顺序。随后又补测了唤醒和重新入队两条路径。测试让当前进程从 42 开始，选中后增加步长，再唤醒一个累计值为 0 的进程。唤醒的进程从 42 开始，当前进程保留增加后的值，下一次选中刚唤醒的进程。

#### 调度次数为什么与优先级近似成正比

把步长常量简化为 6，A、B 的优先级分别取 1 和 3，步长就是 6 和 2。两者从 0 开始，同分时先选 PID 较小的 A。

| 调度轮次 | 选中进程 | A 的累计值 | B 的累计值 |
|---:|:---:|---:|---:|
| 1 | A | 6 | 0 |
| 2 | B | 6 | 2 |
| 3 | B | 6 | 4 |
| 4 | B | 6 | 6 |

四轮之后，两个累计值又相等了。A 运行一次，B 运行三次。

设进程 i 的步长为 sᵢ，选中 nᵢ 次后，累计值增加 nᵢsᵢ。对于持续就绪、权重固定的两个进程，累计值之差有上限。随着调度次数增加，nᵢ/nⱼ 就趋近于 sⱼ/sᵢ。代入 sᵢ ≈ BIG_STRIDE/pᵢ，得到 nᵢ/nⱼ ≈ pᵢ/pⱼ。这里的近似来自整数除法。各进程每次都用完等长的时间片时，CPU 时间也符合这个比例。

---

### Challenge：扩展练习 1 · FIFO 先来先服务调度

**负责人：** 2410878-吕明诺

FIFO（先来先服务）使用双向链表维护就绪进程，按照进程变为可运行的先后顺序选择下一个进程。本实验将 FIFO 实现为**非抢占**调度：

- `FIFO_init()`：初始化 `run_list`，设置 `proc_num = 0` 和 `max_time_slice`；
- `FIFO_enqueue()`：把进程插入队尾，初始化或调整 `time_slice`，维护 `proc->rq` 和 `proc_num`；
- `FIFO_dequeue()`：确认节点已入队、所属队列匹配且计数大于零，再用 `list_del_init()` 移除节点，清空 `proc->rq` 并递减计数。
- `FIFO_pick_next()`：取队首进程，队列为空时返回 `NULL`；
- `FIFO_proc_tick()`：不按时间片抢占，进程在 `yield`、睡眠、等待或退出时才让出 CPU。

与 RR 的区别如下：

| 对比项 | RR | FIFO |
|------|----|------|
| 时间片耗尽 | 设置 `need_resched`，进程重新入队 | 不抢占，继续运行 |
| 就绪顺序 | 时间片轮转 | 先进入就绪队列的进程先运行 |
| 适用场景 | 交互式、分时系统 | 批处理或会主动让出 CPU 的简单场景 |
| 主要问题 | 时间片大小影响响应时间与切换开销 | 长进程会造成 convoy effect，不让出 CPU 的进程会饿死其他进程 |

**用一次主动让出检查队列。** 假设 A 正在运行，队列从头到尾为 B、C。A 调用 `yield()` 后仍可运行，框架将其追加到队尾，得到 B、C、A。随后选出 B 并出队，队列剩下 C、A。如果 A 改为等待子进程而阻塞，就不会进入队尾，直到被唤醒才重新排队。

```c
// FIFO_enqueue
assert(list_empty(&(proc->run_link)));
list_add_before(&(rq->run_list), &(proc->run_link));

// FIFO_dequeue
assert(!list_empty(&(proc->run_link)) && proc->rq == rq);
assert(rq->proc_num > 0);
list_del_init(&(proc->run_link));
proc->rq = NULL;
rq->proc_num--;
```

以上摘录来自 `kern/schedule/default_sched_fifo.c`。链表头是哨兵，在它前面插入就是追加到队尾。`FIFO_pick_next()` 还会检查链表为空与计数为零是否一致。即使入队时补足了 `time_slice`，FIFO 的 `proc_tick()` 也不会扣减它。

**最终提示词：** 以下为 FIFO 初版实现所用的提示词，末行对测试程序的误判在迭代中修正。

````markdown
[PROMPT]
在 ucore Lab6 调度框架下实现非抢占 FIFO 调度类，作为 Challenge 1 的对比算法。

[RELY]
复用 struct sched_class 的五个接口、run_queue 的 run_list/proc_num/max_time_slice 字段，
以及 list_init()、list_add_before()、list_del_init()、le2proc() 和 alloc_proc() 中已经初始化的 run_link。

[GUARANTEE]
不修改 RR/Stride 文件；通过切换 sched_init() 中的调度类指针启用；
只在进程 yield、sleep、wait 或 exit 时让出 CPU，不按时间片抢占；
队列为空时 pick_next() 返回 NULL。

[SPECIFICATION]
FIFO_init() 初始化 run_list 和 proc_num；
FIFO_enqueue() 把进程插入队尾并维护 rq/time_slice/proc_num；
FIFO_dequeue() 校验后从队列移除；
FIFO_pick_next() 返回队首；
FIFO_proc_tick() 为空操作；
调度类名为 FIFO_scheduler；
用 yield、forktree 验证 FIFO 顺序，并说明 priority 类死循环进程在 FIFO 下的饥饿问题。
````

**遇到的问题：** `yield` 只有一个用户进程，`forktree` 在创建后代之前打印分支名，两者都不能证明多任务的退出顺序。原提示词还将 `priority` 误判为死循环。实际上，子进程每累计 4000 次就检查全局时间，超过 2000 ms 后退出。

**问题解决策略：** 在 `user/fifotest.c` 中分别记录开始、结束、主动让出和恢复事件。用 `tools/check_fifo.py` 核对事件顺序，并统计前两组的平均响应时间和周转时间。

| 组别 | 三个任务的行为 | 预期观察 |
| --- | --- | --- |
| 0 · 等长 | 各忙等 100 ms | 依次出现 0、1、2 的开始和结束事件。每个任务跨越多个 tick，后一个任务的开始应晚于前一个任务的结束 |
| 1 · 长任务在前 | 依次忙等 200、40、80 ms | 第二个任务自身只需约 40 ms，却要等第一个长任务完成后才能开始 |
| 2 · 主动让出 | 各调用一次 `yield()` | 先依次出现 `yield 0、1、2`，再依次出现 `resume 0、1、2` |

**计量方法。** 父进程在每次 `fork()` 前记录提交时间，子进程在进入子分支时记录首次运行时间，忙等结束后记录完成时间。`FIFO end` 后的四列依次为组号、任务编号、响应时间和周转时间，单位为毫秒。

- 响应时间约为首次运行时间减去提交时间，包含创建进程的开销。
- 周转时间约为忙等结束时间减去提交时间，不包含后续退出和父进程回收的时间。
- `sys_gettime()` 按 `ticks × 10` 返回毫秒数，因此时间分辨率为 10 ms。三次 `fork()` 依次执行，打印和时钟取整也会造成偏差。忙等以经过的时间为准，跨抢占式算法比较时应另用固定计算量的负载。

**理论对照，非 QEMU 实测。** 假设三个任务同时就绪，按编号入队，忽略创建、输出与切换开销。组 1 的时间轴为 `0 → 200 → 240 → 320 ms`。FIFO 下任务在开始后不阻塞，因此该模型中的等待时间等于响应时间。

| 工作负载 | 各任务首次运行时刻（ms） | 各任务完成时刻（ms） | 平均响应（ms） | 平均周转（ms） |
| --- | --- | --- | ---: | ---: |
| FIFO，100 / 100 / 100 | 0、100、200 | 100、200、300 | 100.00 | 200.00 |
| FIFO，200 / 40 / 80 | 0、200、240 | 200、240、320 | 146.67 | 253.33 |
| 同一组长短任务按短作业优先排列，40 / 80 / 200 | 0、40、120 | 40、120、320 | 53.33 | 160.00 |

后两行的总服务时间都是 320 ms，区别在于短任务要等多久。把 200 ms 的任务放在最前面时，两个短任务一起等待，平均周转时间增加约 93.33 ms。这就是 FIFO 的护航效应。FIFO 适合执行时间接近、强调到达顺序的批处理。短作业优先需要估计服务时间，在短任务持续到来时还可能延迟长任务。

**最终结果：** 已完成 FIFO 实现和专项测试程序。上述计算是理论对照，新增测试尚无 QEMU 实测数据。

---

### Challenge 1：最高响应比优先调度（HRRN）

**负责人　2410849 张祖浩**

#### 服务时间怎样估计

课本上的 HRRN 例题通常给出了作业的服务时间。进程刚进入就绪队列时，内核还不知道它下一次会连续运行多久。这里用上一次连续运行的时长来估计，第一次入队先取 5 tick。

![图 3　HRRN 入队时记录等待起点，更新服务时间估计](images/member3/03-estimate.png)

*图 3　HRRN 入队时记录等待起点，更新服务时间估计*

`hrrn_ready_since` 记录本次入队时刻，`hrrn_burst` 统计连续运行期间经历的 tick 数。重新入队时，用这段时长更新 `hrrn_estimate`，然后把计数清零。若进程在两次时钟中断之间就让出了 CPU，计数为 0，继续沿用上次的估计。

#### 按响应比选择进程

设等待时间为 W，预计服务时间为 S，响应比 R = (W + S) / S = 1 + W/S。直接用整数除法，1/2 和 1/3 都会得到 0。于是遍历就绪链表时，先统一读取一次 `ticks`，再用 128 位整数比较 W₁S₂ 和 W₂S₁。只有新候选者的响应比严格更高时才替换原来的进程，同分时先入队的进程先运行。

![图 4　HRRN 选择下一进程和统计连续运行时长](images/member3/04-ratio.png)

*图 4　HRRN 选择下一进程和统计连续运行时长*

等待时间一直在变化，每次调度需要重新扫描就绪链表，耗时为 O(n)。HRRN 采用非抢占方式，时钟中断只累加运行时长。即使已经运行了 5 tick，也要等当前进程退出、阻塞或主动让出 CPU，才会重新比较响应比。

#### 最终提示词

```text
[PROMPT]
在 ucore Lab 6 中新增非抢占式最高响应比优先调度器 hrrn_sched_class，
通过编译宏 LAB6_HRRN 切换，默认仍使用 Stride。

[RELY]
复用 sched_class 的五个接口、run_queue.run_list、proc_struct.run_link
和全局时钟 ticks。允许在进程控制块中增加记录等待时间和运行时长所需的字段。
用户程序不会预先声明服务时间。

[GUARANTEE]
空队列返回 NULL，响应比相同按入队先后选择。保证服务时间估计始终大于 0。
时钟节拍只累计运行时长，进程运行超过 5 tick 时也不能因此被抢占。
入队、出队时同步维护链表、rq 和 proc_num。

[SPECIFICATION]
1. 入队时记录当前 tick。用最近一次非零的连续运行时长估计服务时间 S，
   尚无有效样本时取 5 tick。每次重新入队后清零本次运行计数。
2. 选进程时只读取一次 ticks，计算每个候选者的等待时间 W。
   选取 (W + S) / S 最大者，用足够宽的整数交叉相乘，避免整数除法截断。
3. 令 A、B、C 在第 100、102、106 tick 入队，预计服务时间为 8、2、5。
   检查第 106 tick 选中 B。让 B 运行 9 tick 后主动让出 CPU，
   验证其估计值已更新为 9，且第 115 tick 选中 A。另测空队列与同分顺序。
4. 用同一份 priority.c 对比两种调度器，记录子进程的执行顺序和循环计数，
   结合全局截止时间说明非抢占调度对后续进程的影响。
```

---

## 五、测试与验证

### Stride 和 HRRN 的测试结果

#### 编译内核

在 `code` 目录下执行 `make clean` 和 `make qemu`，默认运行 Stride。切换到 HRRN 时，先清理上一次的编译结果，再执行 `make DEFS=-DLAB6_HRRN qemu`。两个版本运行的用户程序都是 `priority`。

![图 5　默认配置下的内核编译和链接](images/member3/build.png)

*图 5　默认配置下的内核编译和链接*

![图 6　启用 LAB6_HRRN 后重新生成内核镜像](images/member3/build-hrrn.png)

*图 6　启用 LAB6_HRRN 后重新生成内核镜像*

#### 固定权重下的 600 次调度

三个进程同时入队，优先级依次为 1、2、3。每一轮取出选中的进程，给它的 `runs` 加一，再放回队列。600 轮结束后，三个进程分别被选中 100、200、300 次，正好符合 1∶2∶3 的比例。

![图 7　固定权重下的调度计数和断言](images/member3/05-shares.png)

*图 7　固定权重下的调度计数和断言*

#### HRRN 的两次选择

给三个进程安排不同的入队时刻，到第 106 tick 时分别计算响应比。

| 进程 | 入队时刻（tick） | 已等待（tick） | 预计服务时间（tick） | 响应比 |
|---|---:|---:|---:|---:|
| A | 100 | 6 | 8 | 1.75 |
| B | 102 | 4 | 2 | 3.00 |
| C | 106 | 0 | 5 | 1.00 |

B 比 A 晚到 2 tick，却因为预计运行时间短而先被选中。接着让 B 连续运行 9 tick，检查 `need_resched` 仍为 0，再让它主动让出 CPU。

到第 115 tick，A 的响应比为 1 + 15/8 = 2.875，C 为 1 + 9/5 = 2.8。B 刚重新入队，预计服务时间更新为 9，响应比为 1。这次选中了 A。A 和 C 的响应比只差 0.075，直接做整数除法就会把两者算成平局。

![图 8　第 106 tick 选中 B，第 115 tick 选中 A](images/member3/06-hrrn-test.png)

*图 8　第 106 tick 选中 B，第 115 tick 选中 A*

在课程容器中运行 `./tests/check-schedulers.sh`，官方 Stride 单项测试和补充的四项测试均通过。

![图 9　调度器自检结果](images/member3/07-tests.png)

*图 9　调度器自检结果*

#### 同一份 priority 在两种调度器下的表现

`priority.c` 每完成 4000 次循环才读取一次系统时间。五个子进程共用 2000 ms 的截止时间，后启动的进程能用来计算的时间更短。

![图 10　子进程设置优先级并检查退出条件](images/member3/08-priority.png)

*图 10　子进程设置优先级并检查退出条件*

![图 11　Stride 下五个子进程的运行结果](images/member3/09-stride.png)

*图 11　Stride 下五个子进程的运行结果*

![图 12　HRRN 下五个子进程的运行结果](images/member3/10-hrrn.png)

*图 12　HRRN 下五个子进程的运行结果*

| PID | 优先级 | Stride 循环次数 | HRRN 循环次数 |
|---:|---:|---:|---:|
| 3 | 1 | 232,000 | 2,416,000 |
| 4 | 2 | 360,000 | 4,000 |
| 5 | 3 | 472,000 | 4,000 |
| 6 | 4 | 604,000 | 4,000 |
| 7 | 5 | 732,000 | 4,000 |

Stride 下，PID 7 完成的循环次数约为 PID 3 的 3.16 倍。程序用各进程的计数除以 PID 3 的计数，四舍五入后打印 `1 2 2 3 3`。图 7 的三个进程从入队起就有固定权重，而图 10 中的子进程要等第一次被选中后才能设置优先级。这时内核已经按默认步长给它记过一次。2000 ms 只够运行约 40 个完整时间片，启动阶段就占了其中一部分。

HRRN 下，PID 3 一直运行到 2010 ms。它退出后，PID 4 才开始设置优先级。后四个进程第一次检查时间时都已经超过截止时间，因此各自只完成了 4000 次循环。4000 除以 2416000 约为 0.00166，取整后就出现了 `1 0 0 0 0` 中的四个 0。

如果多个计算任务都需要在短时间内取得进展，Stride 可以按权重轮流分配 CPU。对于会主动阻塞或结束、连续运行时长比较稳定的批处理任务，HRRN 能让短任务先完成，等待较久的长任务也会逐渐获得更高的响应比。图 12 中第一个进程运行期间，其他进程只能等它退出，这正是非抢占调度的限制。

---

## 六、实验总结与收获

### 对操作系统的理解

| 实验中的实现 | 对应的 OS 原理 |
|-------------|----------------|
| `sched_class` 和函数指针 | 调度策略与调度机制分离；C 语言中用结构体函数指针模拟多态 |
| `run_queue` 和 `run_list` | 就绪队列；FIFO/RR 用链表维护就绪顺序 |
| `lab6_run_pool` 和斜堆 | 以累计 stride 为排序依据。插入和删除堆顶均摊 O(log n)，读取最小值 O(1) |
| 时钟中断与时间片 | 抢占式调度；时钟中断是分时系统的驱动源 |
| `need_resched` | 延迟调度标志；将请求调度与实际上下文切换分开，在安全出口统一处理 |
| `alloc_proc()` 的字段初始化 | PCB 生命周期；队列节点在入队前必须处于确定状态 |
| FIFO 非抢占 | 先来先服务；会主动让出的场景下保持顺序，长进程会造成 convoy effect，死循环进程会导致饥饿 |
| Stride 与 RR 的设计目标 | Stride 用权重调节长期 CPU 份额，RR 按时间片轮转。两者的实测结果由相应模块的集成验证给出 |

本实验没有直接实现的 OS 原理包括多处理器负载均衡、实时调度、优先级继承和多级反馈队列。

### AI 协作开发的经验

这次最容易漏掉的是“调用成功”和“调度顺序符合预期”之间的差别。一个用户进程调用五次 `yield()` 后输出成功，可能五次都选回自己。后来我把验证条件写成可以逐行检查的事件顺序：先观察谁开始、谁结束，再单独观察主动让出后谁先恢复。这样即使所有子进程最终都退出，脚本也能发现顺序不符合预期的情况。

另一个教训来自 `priority.c`。只看循环头会误判程序永远不会退出，沿着计数条件继续读到 `gettime_msec()` 和 `exit()`，才能看清它使用的是全局截止时间。以后设计测试提示词时，我会同时写明负载如何终止、观测哪几个事件，以及哪些结论不能仅凭一条成功输出得出。

### 组员 3 的实验体会

做 Stride 时，最容易混淆的是选中次数、上下文切换次数和用户程序的循环次数。连续两次选中同一个进程，`runs` 会增加两次，第二次却可以省去 `proc_run()`。如果进程提前让出 CPU，即使选中次数相同，完成的循环次数也会有差别。

HRRN 的例子里，B 预计运行 2 tick，实际运行了 9 tick。下一次入队能把估计值修正为 9，已经在队列里的 A 和 C 却多等了 7 tick。前一次运行时长能否代表下一次，对这种非抢占调度影响很大。

让 AI 写 HRRN 测试时，我把预期的选择顺序写进了提示词。第 106 tick 应选 B，第 115 tick 应选 A。只要有一次选错，断言就会指出是哪一步出了问题。

---
