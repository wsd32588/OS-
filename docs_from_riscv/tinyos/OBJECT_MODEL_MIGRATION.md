# TinyOS 对象模型与迁移路线

2026-11-29。本文记录下一版设计和渐进迁移方案。共享对话后半段确定的方向是局部 `Bind`、进程与执行实体分离、显式管理资源寿命，以及需要延迟执行时再引入事件通路。对话早期提出的全局 `BindFlash` 索引已从目标模型中移除。 [设计讨论](https://chatgpt.com/share/6b0b9afe-750c-83ea-80c5-764937059f08)

## 设计目标

这次重新设计将操作、资源和执行体分开。每项状态由一个模块负责。跨模块调用传递操作所需的参数、上下文或资源引用，使其中一项发生变化时，改动尽量停在负责它的模块。

- **操作** 决定需要哪些检查、按什么顺序调用、何时提交结果。以 `tinyos::fs::syscall_read()` 为例，操作先校验 FD 和读权限，再取数、复制到用户缓冲区，最后提交读位置。 [文件读取](../../kernel/fs/file_syscall.cpp#L67)
- **资源** 保存自身数据和状态。`OpenFile` 保存读位置并提供读和提交接口，文件服务回收打开实例。在目标模型中，`Bind` 内的 FD 表保存进程持有的 `OpenFile` 引用。 [打开实例](../../include/fs/open_file.hpp#L58) · [打开对象池](../../kernel/fs/open_file.cpp#L173)
- **执行体** 保存当前线程的寄存器现场、栈和调度状态。文件入口通过线程所属进程取得用户地址空间和 FD 表。目标是将 syscall 寄存器解码集中到架构入口。当前文件分派仍会读取 `a0` 至 `a2`。 [执行现场](../../include/task/private/task.hpp#L19) · [当前文件分派](../../kernel/fs/file_syscall.cpp#L14)

用现有的 `read` 检查边界。管道接入后，文件层负责取得数据和提交消费。线程切换仍由调度器管理。模板复用规则相同的算法，已有例子是控制台和管道共享的 `ByteQueue<Capacity>`。性能优化以具体路径的测量为依据，例如对比优化前后的复制次数、临时缓冲区占用或耗时。 [共享队列](../../include/lib/byte_queue.hpp#L9)

## 1. 一次 `read(0, ...)` 把这些对象连起来

用已有的 `/bin/worker --stdin < /etc/about` 作例子。重定向完成后，worker 所在进程的 FD `0` 指向 `/etc/about` 的 `OpenFile`。worker 发起 `read(0, ...)`，内核根据**当前执行任务、它所属的进程、该进程 FD 表里的第 0 项**找到目标。实际读文件和维护文件位置的仍是文件对象。 [可运行例子与输出](PIPE_PRIMER.md#1-从已经能运行的命令出发)

```text
U 态 worker 发出 read(0, buf, n)
  → ecall 进入 S 态，内核确认当前执行者及其进程
  → 从进程的 FD 0 解析访问关系，检查是否可读
  → 调用目标 OpenFile 取得字节
  → 用该进程的页表交付字节，成功后提交读位置
```

这条同步路径就是第一个迁移样本。第 0 项已经体现了局部绑定的基本形状。它把当前进程的一个 FD 接到既有打开对象。迁移时先明确这次访问借用了什么、检查哪里做、借用何时结束，再决定局部关系需要多少字段。 [现有文件调用入口](../../kernel/task/sched.cpp#L590) · [现有读实现](../../kernel/fs/file_syscall.cpp#L67)

## 2. 各对象负责什么

| 对象 | 职责 |
| --- | --- |
| `Process` | 管理进程身份、父子关系和地址空间。每个进程拥有独立的 `Bind`，可以包含多条线程。 |
| `Thread` 与 `ThreadPool<N>` | 线程保存独立的可恢复现场、栈和调度状态，使用所属进程的 `Bind`。线程池按固定容量提供稳定槽位，可先用 `ThreadPool<1>` 验证单线程情形。回调可作为首次运行的入口，线程被抢占后通过已保存的现场恢复。 |
| `Bind` | 保存一个进程的共享资源关系，第一项是 FD 表。线程管理模块为 `Bind` 提供独立的稳定槽位，进程管理代码在创建和退出时建立和回收该关联。具体资源由所属模块管理。 |
| `EventPool` 与事件分派表 | 事件池保存待处理请求或通知，分派表按事件类型选择内核处理入口。等出现需要延迟交付或跨执行上下文的请求，再为该场景引入事件队列。 |

同步操作沿用现有调用路径。U 态提交 FD、操作和参数，S 态入口校验调用来源、权限及用户内存，再调用内核中允许的操作。内核专用函数只通过内部接口使用。事件执行也要满足同一授权规则。 [U 态 ecall 入口](../../kernel/arch/riscv/trap.c#L65) · [当前任务检查](../../kernel/task/sched.cpp#L412) · [读权限与用户复制](../../kernel/fs/file_syscall.cpp#L73)

### 进程驱动 Bind 的生命周期

`spawn` 和 `fork` 在发布新进程前准备该进程自己的 `Bind`，初始化失败时回收这次创建暂存的资源。同一进程新建线程时，把该线程挂到已有的 `Bind`。存放 `Bind` 的槽位独立于具体线程，创建它的那条线程退出后，同进程的其他线程仍能使用这份表。`exec` 在同一个进程里替换程序映像，保留该进程的 `Bind`。 [现有 spawn](../../kernel/process/spawn.cpp#L7) · [现有 fork](../../kernel/task/user_task_create.cpp#L149) · [现有 exec](../../kernel/task/user_task_exec.cpp#L313)

进程退出路径在所属线程停止使用资源后关闭它的 FD，并回收它的 `Bind`。父进程通过 `wait` 取走退出记录是独立的步骤。未来若有未完成事件，实际回收等相关借用结束。管道在最后一个写端关闭且缓冲区读空后到达 EOF，因此管道寿命可能跨越多个 `Bind`。 [当前退出与资源清理](../../kernel/task/user_task_exit.cpp#L41) · [现有退出记录回收](../../kernel/task/sched.cpp#L364)

### 文件归属以进程的 FD 表为准

每个 `Bind` 有一张能关联多个打开文件的 FD 表。FD 是这张表里的整数编号，`OpenFile` 是槽位引用的打开实例，保存当前偏移等状态。将来同进程有多条线程时，一条线程执行 `open`、`close` 或 `dup2`，其他线程也会看到表项的变化。文件系统负责文件本体，文件服务的 `OpenFilePool` 管理打开实例及其寿命。 [Bind](../../include/process/bind.hpp#L12) · [FD 表](../../include/fs/file_descriptor_table.hpp#L12) · [打开实例及偏移](../../include/fs/open_file.hpp#L58)

```text
进程 A 的线程 A1、A2 → Bind A 的 FD 表，FD 3 ─┐
进程 B 的线程 B1     → Bind B 的 FD 表，FD 3 ─┴→ 同一个 OpenFile（含当前偏移）→ 文件
```

`fork` 把 A 各槽的引用复制到 B 的独立 FD 表。B 读 FD 3 会推进共享 `OpenFile` 的偏移，B 关闭或重绑 FD 3 只修改 B 的槽。最后一个引用释放后，文件服务回收该打开实例。后续需要加锁时，FD 表的同步范围是同一份 `Bind`，共享文件偏移的同步范围是同一个 `OpenFile`。 [fork 准备 FD](../../kernel/task/user_task_create.cpp#L157) · [复制槽和引用](../../kernel/fs/file_descriptor_table.cpp#L138) · [最后释放](../../kernel/fs/open_file.cpp#L173)

### 将调用线程迁入新进程

进程 A 有 A1、A2 两条线程。A2 发起这个操作后，内核创建进程 B 和 `Bind B`，再把 A2 移入 B，作为 B 的第一条线程继续运行。A1 留在 A，继续使用 `Bind A`。B 拿到自己的 FD 表，继承的表项仍引用原来的 `OpenFile`。作为对照，普通 `fork` 会为子进程新建一条线程，发起 `fork` 的线程留在父进程。

接口实现前可以先用现有 `fork` 作为准备阶段的参考。A2 从 U 态进入 S 态后，内核为 B 准备新的进程身份、地址空间和 `Bind`，并复制 FD 表中的引用。准备成功后，内核提交 A2 的归属变更，让它回到 U 态时使用 B 的页表并从原调用点之后继续运行。准备失败时回收候选资源，A2 仍在 A 中收到失败结果。首版可以评估沿用 `fork` 的地址空间复制方式。 [现有 fork 的资源准备](../../kernel/task/user_task_create.cpp#L149)

这是待实现的设计。还需确定 A2 是旧进程最后一条线程时，旧进程如何结束并留下退出记录。若沿用多线程地址空间的整份复制，还需要定义其他线程持有的用户态锁如何处理。

### 所有权与借用

- 每项资源由一个模块负责分配和回收，可以同时关联多个使用者。`Process` 可拥有属于自己的状态，也可持有指向其他模块资源的有限期使用关系。要核对的是哪一方释放资源，以及释放之后调用者是否还可能访问它。
- 如果需要记录使用关系，可以用固定容量容器保存成员，再用 `std::span` 暂时查看其中一段。`span` 只表达借用视图。按地址保存正在使用的线程或资源时，要有稳定槽位，或通过可验证的句柄重新解析。紧凑容器删除元素时可能移动其他元素。
- `Bind` 设计暂不新增通用引用计数。现有 `OpenFilePool` 的计数先继续管理旧路径。以后若改用固定容量的关系集合，需要覆盖每个 FD 槽、`dup2` 的别名、`fork` 中尚未发布的副本，以及需要延迟完成的请求。到时用一套权威状态判断最后一次关闭。
- 延迟事件首先要定义排队时保存什么，以及错误、容量耗尽、解绑和完成分别怎么收尾。优先使用由事件拥有的必要参数和内核认可的操作编号。目标可在消费时用有效句柄重新解析，或由保证它存活的协议保留到完成。事件开始执行前要明确解绑是否取消请求、过期授权何时重验。正在运行的事件结束后，所属模块才能回收它仍需的对象。

### 定长容器与对象身份

`Process`、`Thread` 和 `Bind` 需要编译期容量和稳定槽位。分配时选一个空槽，回收时只释放这个槽。活线程的 `frame` 指向自己的内核栈，其他线程退出时它的栈地址必须保持有效。若将独立 `Bind` 槽的引用保存为句柄，可用槽号和代数标识一次分配。查找时校验槽号、占用状态和代数。同一个槽重新分配后，旧句柄就会查找失败。 [当前任务分配](../../kernel/task/task_table.cpp#L90) · [线程现场](../../include/arch/riscv/task_context.h#L8)

若后续需要按进程枚举成员线程，可用 `StaticVec<ThreadId, MaxThreadsPerProcess>` 存线程 ID。删除列表项时可以移动其他 ID，ID 对应的线程仍留在各自的执行槽。一个 `Bind` 归一个进程。线程总数受线程池的编译期容量约束，单个进程另设上限时，在创建线程时检查。FD 数由现有 `FileDescriptorTable::kCapacity` 限制，打开实例的引用由文件系统继续管理。 [FD 表容量与继承](../../include/fs/file_descriptor_table.hpp#L12)

当前 `TaskTable` 的 `task`、`Process` 和 `Bind` 槽共用 `FixedSlots<T, Capacity>`。`FixedSlots::at()` 提供带边界检查的访问，`find_if()` 支持按任务 ID、任务地址或空位条件查找。`TaskTable` 用 `TASK_UNUSED` 表示空槽，并负责初始化、资源检查和回收。 [定长槽容器](../../include/lib/fixed_slots.hpp#L6) · [任务表成员](../../include/task/private/task_table.hpp#L38)

## 3. 当前代码在哪里耦合

| 需要迁移的关系 | 当前代码和观察 |
| --- | --- |
| 调度实体和进程 | `task` 保存栈、现场、调度状态、首次执行入口及 `Process*`。`TaskTable` 分别挑选任务槽和进程槽，任务槽可以先回收，`waitpid` 按 PID 查进程池并收集退出结果。 [task](../../include/task/private/task.hpp#L19) · [任务分配](../../kernel/task/task_table.cpp#L92) · [独立回收](#11-任务槽先于进程槽回收) |
| 进程和文件资源 | `Process` 管理地址空间并引用本进程的 `Bind`。`Bind` 中的 8 槽 FD 表引用文件服务的 `OpenFilePool` 中的打开对象。进程和 `Bind` 当前按同一槽号分配，进程槽回收时解除关联。 [Process](../../include/process/process.hpp#L43) · [FD 表](../../include/fs/file_descriptor_table.hpp#L11) · [打开对象池](../../kernel/fs/file_service.cpp#L15) |
| FD 和资源寿命 | `fork` 复制 FD 表并保留共享打开对象，`dup2` 也允许两个 FD 共享一个打开对象及其偏移。`exec` 换页表和当前现场，保留 FD。退出关闭属于该进程的 FD，最后一个引用释放时由池回收槽位。 [FD 继承与 dup2](../../kernel/fs/file_descriptor_table.cpp#L140) · [exec](../../kernel/task/user_task_exec.cpp#L313) · [退出](../../kernel/task/user_task_exit.cpp#L41) · [池释放](../../kernel/fs/open_file.cpp#L173) |
| 调度与地址空间回收 | `RiscvTaskContext` 的 `frame` 指向自己的栈。当前一个用户任务退出后会释放整个进程的 FD 和地址空间。要支持同一进程的多个线程，得先定义哪个退出会关闭这些资源，以及 `exec` 怎么处理其他线程。 [上下文存储](../../include/arch/riscv/task_context.h#L8) · [当前退出顺序](../../kernel/task/user_task_exit.cpp#L41) |

## 4. 一次只切换一个调用路径

B54 已通过普通文件和管道的 FD 访问验证。进程创建、等待和孤儿收养已改用保存于 `Process` 的 PID，任务槽和进程槽已独立分配。用户任务退出后先回收任务槽，进程记录保留到父进程收集。用户地址空间的寿命由 `Process` 管理，`Bind` 从已有调用场景的资源关系开始扩展。Shell 的单管道仍列在第七章功能路线中。 [进程身份验证](#9-进程操作使用-pid) · [独立分配](#10-任务槽与进程槽独立分配) · [独立回收](#11-任务槽先于进程槽回收)

当前访问链是 `task → Process → Bind`，地址空间也由 `Process` 直接管理。第一版基础架构的目标是让同进程的真实线程引用同一个局部 `Bind`，通过它关联进程身份和共享资源容器。沿一条实际调用路径验证完归属和回收时机，再调整指针与接口。 [第一版范围](../TINYOS_EVOLUTION.md#第一版的完成范围)

1. **首个切口是同步文件读。** 沿 `sched_file_syscall → syscall_read` 核对当前执行者、页表和本地 FD 槽。先验证一个调用范围内的访问关系能把权限检查和打开对象借用说清楚，复用现有 FD 表与打开对象池。这个阶段的行为参考是 `/bin/worker --stdin < /etc/about`。还应观察已有的 `dup2` 共享偏移，以及用户复制失败后重试还能读到原字节。若已有 FD 槽就足以表达关系，优先在这个入口明确它的借用约定。
2. **拆开执行实体与进程寿命。** 先保留一进程一用户执行实体，把同槽匹配集中到进程创建和退出的边界，保留进程 ID 对外行为。用单线程情形验证各进程的 `Bind` 以及线程稳定的栈和现场。区分线程退出与进程资源回收，并明确 `wait`、`exec` 的行为后，再开放同进程的多个执行槽。将调用线程迁入新进程可作为后续独立步骤验证。
3. **把管道两端作为下一条访问关系来验。** B53 的内存缓冲区仍可独立修正和验收，随后的接线可继续沿用一进程一个执行实体。接 FD 时，要验证父子和 `dup2` 都能共享端点，也要验证最后一个写端关闭后先读完剩余字节，再收到 EOF。
4. **按实际异步请求引入事件。** 可从以后管道的可读通知着手。先用固定容量队列验证提交、满队列、取消和完成，再接调度唤醒。事件表决定处理入口，原资源仍执行自身的读写操作。

每阶段复用已有验证。基本构建是 `make -j4`，宿主回归是 `make test`，QEMU 进程回归是 `make test-process`。实际调整任务分配或生命周期时，再跑 `make test-stress TASK_STRESS_ROUNDS=500`。上面 `/etc/about` 的命令、所在终端和输出已有记录。后续用户态负载可先用已经能生成的 `matvec.elf`，`math.elf` 用于将来更完整的 MathLab 实验。 [验证入口](../../Makefile#L267) · [当前管道验收](BATCH53_PIPE_BUFFER.md) · [数学程序镜像构建](../../Makefile#L186)

本次在当前工作区执行 `make qemu CONSOLE_MODE=user`，出现 `tinyos>` 后输入 `/bin/worker --stdin < /etc/about`，实测打印 `TinyOS builtin fs` 并回到提示符。串口记录位于 `.cache/object-model-baseline.l34qtq9z/serial.bin`，供迁移时比对。

## 5. 第一步完成，同步读的 FD 边界（2026-11-29）

同步读直接使用现有 FD 槽表达局部关系。`syscall_read()` 将 RV64 调用的完整 `long` FD 经 `Process::find_open_file()` 交给 `FileDescriptorTable::get()`。表在索引前检查这个完整数值，读入口负责长度、权限和用户内存。查到的 `OpenFile` 由 FD 槽持有，读函数借用到本次返回。现有调度入口校验 U 态调用者并要求 S 态关中断，因此这个同步路径可以在同一借用内完成取数、复制和提交。 [FD 表查找](../../kernel/fs/file_descriptor_table.cpp#L58) · [同步读](../../kernel/fs/file_syscall.cpp#L67)

沿用现有宿主测试增加一个对照。FD 0 已打开时，传 `0x1'0000'0000` 返回 `-1`，目标字节保持原值。随后从 FD 0 读七字节，再通过 `dup2` 得到的 FD 1 向无效地址读十一个字节，失败后共享偏移仍是 7。换成有效地址重试，FD 1 读回原来的尾部，FD 0 随即观察到 EOF。 [宿主用例](../../test/test_process_files.cpp#L194)

`make -j4`、`make test` 的 4 项 CTest、单独执行 `make test-process` 的 27 项 QEMU 回归通过。`make qemu CONSOLE_MODE=user` 中再次输入 `/bin/worker --stdin < /etc/about`，输出 `TinyOS builtin fs` 后回到提示符。首次并行启动两项 QEMU 验证时，进程回归的源文件核对扫到了当前构建生成的 `.o.tmp`，串行复跑通过。命令和串口记录见 `.cache/object-model-read.3pFzWHQ5/`，进程回归结果见 `.cache/process-regression/20261129-120040-4/results.json`。

下一步集中现有任务槽与进程槽的一对一关联，从创建和回收入口下手，沿用现有进程 ID 和上下文布局。

### 在迁移中复用模板

优先用模板复用类型、容量或访问形式有差异、行为相同的操作。已有 `ByteQueue<Capacity>` 让控制台和管道共用入队、读取和回绕算法。`TaskTable` 最初用一个 `slot_at()` 统一四个槽查找入口的越界处理，随后将查找收进 `FixedSlots`。 [字节队列](../../include/lib/byte_queue.hpp#L8) · [槽查找](../../include/lib/fixed_slots.hpp#L17)

下一步若需要复用固定槽位容器，容器可以负责存储、容量和查找。线程的创建、调度与回收由任务模块处理，打开文件的最后一次关闭由文件模块处理。存放活动线程时需保证槽位地址稳定，因为保存的寄存器现场指向槽内的栈。 [线程现场](../../include/arch/riscv/task_context.h#L8) · [打开对象的释放](../../kernel/fs/open_file.cpp#L173)

槽查找调整后，`make -j4`、4 项 CTest、27 项 QEMU 进程回归均通过。日志见 `.cache/task-slot-template.aePJzsYN/` 和 `.cache/process-regression/20261129-120416-90/results.json`。

## 6. 系统调用分发表与退出记录查询（2026-11-29）

`syscall_handle` 移到 `kernel/task/syscall_dispatch.cpp`，保留 C ABI。入口将 `sepc` 加 4，再用完整的 `a7` 查编译期生成的只读表。未知编号返回 `-1`。普通处理函数向原现场的 `a0` 写返回值，`yield`、`sleep` 和 `exit` 交回调度挑选的现场，成功的 `exec` 保留刚安装的现场。文件系统调用通过已有的当前用户任务检查再分派。 [分发表](../../kernel/task/syscall_dispatch.cpp#L209) · [C 入口](../../kernel/task/syscall_dispatch.cpp#L238)

`sched.cpp` 的退出记录入口负责确认调用者和回收任务槽。`user_task_exit.cpp` 负责判断直属子进程、查找已退出成员及其记录，并复用这套父子判断处理孤儿收养。`waitpid` 沿用先向用户交付结果再回收任务槽的顺序。后续 `Bind` 解绑留在进程退出和资源清理路径。 [调度入口](../../kernel/task/sched.cpp#L344) · [退出记录查询](../../kernel/task/user_task_exit.cpp#L64) · [进程退出清理](../../kernel/task/user_task_exit.cpp#L41)

内核增量构建、4 项 CTest、27 项 QEMU 进程回归和 500 轮任务压力测试通过。另在隔离的用户 shell 中直接用 `ecall` 发送 `0`、`24`、`0x100000001`、`UINT64_MAX`，均得到 `-1`。同一 QEMU 从 B52 只读盘列出目录，运行 `/bin/worker --stdin < /etc/about` 和 `/disk/app dispatch-ok` 均得到预期输出，镜像字节保持一致。启动和用户命令见 `.cache/syscall-dispatch-migration.WRMvZXoI/smoke-commands.log`，回归记录见 `.cache/process-regression/20261129-123449-4/results.json` 与 `.cache/task-table-stress/20261129-123453-98/`。

## 7. 任务与进程的创建关联（2026-11-29）

`tinyos::TaskTable::allocate()` 为新任务填写 `kind`，并将用户任务的 `proc` 指向同号进程槽。`spawn` 与 `fork` 的创建路径直接通过该指针交接页表和 FD 表，并设置父进程 ID。宿主工厂检查分配成功后才验证 `kind` 与 `proc`，压力观察器通过进程槽独立核对关联和回收结果。 [分配](../../kernel/task/task_table.cpp#L90) · [用户任务创建](../../kernel/task/user_task_create.cpp#L18) · [宿主工厂](../../test/task_factory.hpp#L26) · [压力观察器](../../test/user_stress/observer.inc#L68)

当前工作区的内核构建、4 项 CTest、27 项 QEMU 进程检查及 500 轮任务槽压力通过。进程和压力记录见 `.cache/process-regression/20261129-173828-9/results.json` 与 `.cache/task-table-stress/20261129-173841-55/`。下一步将现有 FD 表迁入每进程独立的 `Bind`，继续用 `fork` 核对父子 FD 表各自独立且继承的表项共享同一个打开实例。

## 8. FD 表迁入 Bind

`tinyos::TaskTable::allocate()` 先将用户进程接到对应的 `Bind`，绑定成功后才发布 `TASK_READY`。文件系统调用通过 `Process::binding()` 查找 FD，用户地址空间仍由进程提供。`spawn` 将准备好的标准流交给新 `Bind`，`fork` 为子进程复制表项并保留 `OpenFile` 的引用。退出时关闭 FD，回收进程槽时确认资源已空再解除绑定。 [分配](../../kernel/task/task_table.cpp#L90) · [文件读取](../../kernel/fs/file_syscall.cpp#L68) · [回收检查](../../kernel/process/process.cpp#L39)

内核构建、4 项 CTest、27 项 QEMU 进程检查和 500 轮任务槽压力通过。宿主测试验证子进程关闭继承的 FD 后，父进程仍可查到同号 FD，且打开实例的引用数正确。进程和压力记录见 `.cache/process-regression/20261129-202228-3/results.json` 和 `.cache/task-table-stress/20261129-202251-55/results.json`。 [FD 关闭隔离测试](../../test/test_process_files.cpp#L108)

## 9. 进程操作使用 PID

`fork` 和 `spawn` 保存父进程的 PID，并向调用者返回子进程的 PID。reaper 从启动配置起按 PID 查找，孤儿收养把子进程的父编号改为 reaper 的 PID。`waitpid` 用 PID 匹配和回收进程。调度仍通过任务槽和 `task` 找到执行现场。 [进程创建](../../kernel/task/user_task_create.cpp#L18) · [启动时配置 reaper](../../kernel/task/sched.cpp#L482) · [孤儿收养](../../kernel/task/user_task_exit.cpp#L129)

正式构建仍给 PID 和任务号分配相同的数值。隔离构建将 PID 设为任务号加 100，改动前在 `fork` 返回值检查处失败，改动后通过 `fork`、按 PID 等待、孤儿收养和 `spawn` 测试。记录见 `.cache/pid-parent-distinct-_4ptamnj/`、`.cache/process-regression/20261130-173328-21/results.json` 和 `.cache/task-table-stress/20261130-173328-45/results.json`。

## 10. 任务槽与进程槽独立分配

内核任务只占任务槽。用户任务单独选一个空闲进程槽，按进程槽号配上 `Bind`，再用 `task.proc` 建立关联。`find_slot_by_pid()` 沿这个指针匹配 PID，返回任务槽号。`waitpid` 通过该任务的 `proc` 重置进程后再回收任务槽。 [分配](../../kernel/task/task_table.cpp#L100) · [查找](../../kernel/task/task_table.cpp#L46) · [回收](../../kernel/task/task_table.cpp#L76)

宿主用例先建内核任务，再确认任务槽 1 指向进程槽 0。新增断言复现了回收后原进程槽仍保留 PID `73`，改成通过 `target.proc` 回收后通过。内核构建、4 项 CTest、混合内核与用户任务的 27 项 QEMU 进程检查和 500 轮槽位压力通过。QEMU 记录见 `.cache/process-regression/20261130-182734-11/results.json` 和 `.cache/task-table-stress/20261130-182735-68/results.json`。 [宿主用例](../../test/test_task_table.cpp#L133)

## 11. 任务槽先于进程槽回收

用户任务退出时，`finish_user_task()` 保留旧任务槽号，完成退出记录与资源释放，再选择下一执行现场。trap 汇编切栈后，下一次 trap 在分发前回收旧任务槽。`waitpid` 从进程池查找退出记录，写回父进程成功后只重置进程槽。孤儿收养也查进程池，因此已退出的子进程仍能变更父 PID。 [退出和回收](../../kernel/task/sched.cpp#L537) · [trap 入口](../../kernel/arch/riscv/trap.c#L40) · [进程查找](../../kernel/task/user_task_exit.cpp#L103)

内核构建、4 项 CTest、27 项 QEMU 进程检查和 500 轮任务槽压力通过。隔离 QEMU 中任务 ID 1 退出后，任务 ID 2 在第一次收集前复用了任务槽 1，父进程分别收到退出码 31 和 47。reaper 还成功收集了在原父进程退出前已结束的孤儿。记录见 `.cache/deferred-task-reap-c99xklj9/qemu.log`、`.cache/process-regression/20261130-223533-12/results.json` 和 `.cache/task-table-stress/20261130-223533-45/results.json`。
