# B55 按 TID 收集同进程线程的退出结果

状态：2026-12-02 固定 P0 通过，三道理解题已归档。

## 1. 先追踪一次退出

A1、A2 共用一个 `tinyos::Process`。假设 A2 的 TID 是 `12`，它占 `TaskTable` 的第 `4` 槽，调用 `user_exit(-2)`。`tinyos::user_task::finish()` 标记 A2 为 `TASK_DEAD`，归还其独立用户栈。调度器切走后，下一次 trap 回收第 `4` 槽。A3 随即可以用同一个槽和同一个栈地址启动，并得到新的 TID。 [线程退出](../../kernel/task/user_task_exit.cpp#L124) · [延后回收](../../kernel/task/sched.cpp#L555) · [trap 入口](../../kernel/arch/riscv/trap.c#L41)

A1 此时只握有 `12`。为了让 `waittid(12, &result)` 仍然有效，在 `Process` 里给 `12` 留一份小记录。它能表示线程仍在运行，也能在退出后保存 `TaskExitInfo`。`waittid` 已知道调用者属于哪个 `Process`，因此只查本进程的记录表。槽号只用于调度器管理执行现场。内核同样用独立于任务槽的记录支持 `waitpid`，但进程退出记录由父进程按 PID 收集。 [现有进程退出查询](../../kernel/task/user_task_exit.cpp#L61)

## 2. 接口与状态

```c
long user_waittid(long tid, TaskExitResult* result);
```

| 返回值 | 含义 |
| --- | --- |
| `tid` | 已写回 `TaskExitResult`，本次收集消耗该记录。`user_exit(-2)` 的 `-2` 放在 `result->status`。 |
| `SYSCALL_ERR_WOULD_BLOCK` (`-2`) | 同进程目标线程仍活着。调用方可 `user_yield()` 后重试。 |
| `-1` | TID 越界、等待自身、进程内没有该记录（包括已收集）、或写回失败。写回失败保留记录供重试。 |

本批采用单 hart、syscall 和退出路径中断关闭的前提。每个进程试用 **4 条**记录，活跃线程与退出后尚未收集的线程都占一条。记录用 `tid` 和已有 `TaskExitInfo` 即可。`tid == -1` 表示空槽，有 TID 且 `reason == TASK_EXIT_NONE` 表示活跃，有 TID 且 `reason` 是 `TASK_EXIT_REQUESTED` 或 `TASK_EXIT_FAULT` 表示已退出。只为 `user_create_thread()` 成功创建的线程登记。新进程的首个执行体走既有的进程生命周期。 [内核退出信息](../../include/task/task_exit_info.h) · [用户结果布局](../../include/task/task_exit_result.h)

## 3. 实现顺序

1. 在 `tinyos::Process` 里加 4 条定长记录。可用已有 `FixedSlots` 的 `find_if()` 查空槽和 TID，或直接用数组循环。两个查找分别返回空槽和匹配槽的指针，失败返回 `nullptr`。例如记录类型可以写成下面这样。`Process::reset()` 清记录，让回收后的进程槽以空表开始。`fork` 只沿现有路径复制用户空间、现场和 FD，子进程用自己的空表。单线程 `exec` 沿用当前 `Process`、TID 和结果表。 [Process 声明](../../include/process/process.hpp) · [重置路径](../../kernel/process/process.cpp#L150) · [定长槽](../../include/lib/fixed_slots.hpp)

   ```cpp
   struct ThreadExitRecord {
       int tid{-1};
       TaskExitInfo info{};
   };
   ```

2. 在 `tinyos::user_task::create_thread()` 里检查有没有空记录，再分配栈和任务。查到空槽时只借用该槽地址。拿到 `table.allocate()` 返回的真实 TID、初始化线程现场后，再给记录写 TID。记录表满时直接返回 `-1`，不先分配栈。任务分配失败走现有栈回滚，空记录仍可使用。中断关闭期间同进程其他线程无法抢占这段创建过程。 [创建路径](../../kernel/task/user_task_create.cpp#L56)
3. 在 `tinyos::user_task::finish()` 的「还有同进程活任务」分支，按 `current.task_id` 找记录。独立栈处理完后，把与进程退出同口径的 `TaskExitInfo` 写进匹配槽，再返回给调度器。当前任务若是进程首个执行体，可以没有记录。最后一个执行体结束时，直接走已有的进程退出路径，由父进程收集整进程结果。`waittid` 执行时可以只取结果，因为独立栈和调度槽已由各自路径处理。 [退出路径](../../kernel/task/user_task_exit.cpp#L124)
4. 在 `kernel/task/sched.cpp` 中加 `sched_waittid(frame, tid, result_address)`，用 `current_user_task_for_syscall()` 一次取得调用任务，并在把 `long tid` 转为 `int` 前检查 `0 <= tid <= INT_MAX`。拒绝自身后，只按 TID 查 `current->proc` 的记录。活跃返回 `-2`。已退出时按 `syscall_waitpid()` 的规则构造 `TaskExitResult`，用 `user_copy_to()` 写到调用者的用户页表。整个结果写回成功后，才用 `*record = {}` 清空记录并返回 TID。这一个 syscall 内用同一条记录完成查询和提交。 [调度上下文检查](../../kernel/task/sched.cpp#L419) · [结果转换和写回示例](../../kernel/task/syscall_dispatch.cpp#L56)
5. 用空闲编号 `26` 注册 `SYSCALL_WAITTID`，扩大分发表。处理函数用 `return_result(frame, sched_waittid(...))`，从 `a0` 收 `long tid`、从 `a1` 收用户结果地址。用户侧把 `user_waittid` 声明放在 `user_api.h`，`syscall.S` 参照 `user_create_thread` 装载 `a7` 后 `ecall`、`ret`。 [编号](../../include/task/syscall.h#L25) · [分发表](../../kernel/task/syscall_dispatch.cpp#L213) · [用户包装](../../user/syscall.S#L151) · [用户声明](../../user/user_api.h#L26)

## 4. 验收

**P0 由协作者复验。** 小用户程序从真实 U-mode 调用 syscall，按下面的顺序运行。可以复用上一批线程专项的启动方式，用隔离副本替换 `user/main.c`。

- A1 等仍活着的 A2，得到 `-2`。A2 以 `-2` 退出。A1 创建 A3，沿用 A2 的栈地址，核对内核实际复用了 A2 的任务槽。此时 A1 才开始收集 A2。
- A1 先传一个不可写的结果地址，得到 `-1`。再传有效地址，返回 A2 的 TID，结果中 `reason == TASK_RESULT_REQUESTED`、`status == -2`。再次等 A2 得到 `-1`，A3 仍可按自己的 TID 独立收集。
- 串行创建并退出 4 个线程，留下 4 份未收集结果。再创建应返回 `-1`。收集一份后，可以用同一栈地址继续创建。用另一进程的 TID 调用时应得到 `-1`。

在仓库根目录使用 `make -j4`、`make test` 与 `make test-process` 检查构建、宿主和原进程回归。专项用户程序准备后，可在副本用 `timeout 20s make qemu KERNEL_TRACE=1` 看串口输出。P1 可补一个真实用户 fault，核对 `reason` 和 `fault_scause`；P2 可补两条同进程线程争收同一 TID，核对成功次数恰为一。

### 固定 P0 结果

隔离 QEMU 中 A2、A3 分别取得 TID 2、3，先后使用任务槽 2 和同一个用户栈地址。A2 活着时返回 `-2`。A2 退出后，首次写回到无效地址失败，改用有效地址后按旧 TID 收集到状态 `-2`。A3 的状态 `23` 也独立收集成功，两条记录都只能收集一次。另验证了拒绝越界 TID 和另一进程的 TID，以及四条未收集记录占满后，收集一条即可继续创建。 [专项串口日志](../../.cache/b55-waittid-ehtf3cnl/after-qemu.log)

复现进程槽复用时继承四条旧记录，导致新进程的第一次线程创建失败。在 `Process::reset()` 中清表后，同一探针通过。线程登记现在检查目标槽有效且为空，并在创建路径处理登记失败。内核构建、4 项 CTest、进程回归、500 轮任务槽压力均通过。 [修复前日志](../../.cache/b55-waittid-ehtf3cnl/before-qemu.log) · [进程回归](../../.cache/process-regression/20261202-210355-32/results.json) · [压力回归](../../.cache/task-table-stress/20261202-210413-2/results.json)

## 5. 理解题

1. A3 已在原任务槽运行时，`waittid(A2)` 到哪一层查找？它用哪个值区分两者？
2. A2 已退出，第一次结果写回失败。A1 重试前，用户栈、任务槽和退出记录各处于什么状态？
3. 四个动态线程都退出后，为什么 `create_thread()` 仍可能返回 `-1`？成功收集一条记录会释放什么？

### 作者原答（2026-12-02）

> 在process的函数里查？用tid区分
>
> 用户栈尚未清除，任务槽未退出，退出状态没有从result写入到result_address的地方
>
> 没有把tid改为0导致找不到slot？当前进程没有在使用？

### 集中澄清

1. `sched_waittid()` 调用 A1 所属 `Process` 的 `thread_exit_record()`，在该进程的记录表里按 A2 原来的 TID 查找。A3 复用调度任务槽，创建时取得自己的 TID。 [TID 查询](../../kernel/process/process.cpp#L44) · [等待入口](../../kernel/task/sched.cpp#L558)
2. A2 退出时已释放它独占的用户栈。调度器切走，下一次 trap 会先回收 A2 的任务槽，再处理包括 `waittid` 在内的 syscall。写回失败时，A1 没有收到完整结果，A2 的内核退出记录仍可供重试。 [退出清理](../../kernel/task/user_task_exit.cpp#L140) · [trap 入口](../../kernel/arch/riscv/trap.c#L40) · [写回后提交](../../kernel/task/sched.cpp#L586)
3. 四条未收集结果占满了 `Process` 的记录表，创建路径找不到空记录就返回 `-1`。收集成功后执行 `*record = {}`，把该记录的 TID 恢复为默认值 `-1`，释放一个记录槽。任务槽和栈有各自的回收时机。 [空记录判定](../../kernel/process/process.cpp#L59) · [TID 默认值](../../include/process/process.hpp#L8)
