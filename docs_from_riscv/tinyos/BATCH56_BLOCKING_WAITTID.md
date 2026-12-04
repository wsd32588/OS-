# B56 阻塞等待线程退出

2026-12-02 固定 P0 通过，三道理解题已归档。

本批目标是让 A1 调用一次等待接口就能睡下，直到 A2 退出。先用这个场景验证主动阻塞、按事件唤醒和恢复现场，再把同样的调度思路用到同步原语。 [B55 非阻塞等待](BATCH55_WAITTID.md)

## 1. 追踪 A1 等 A2

1. A1 进入 syscall，发现自己进程里的 A2 仍在运行。调度器在 A1 的任务记录里写下目标 TID，将 A1 标为 `TASK_BLOCKED`，切去执行另一个任务。
2. A2 退出。退出路径先保存 A2 的结果。调度器随后把同进程内等待这个 TID 的任务改为 `TASK_READY`。
3. A1 被选中时，从原来的 `ecall` 重试。它用自己的用户页表写回结果，成功后清掉 A2 的退出记录，回到调用点的下一条指令。 [调度切换](../../kernel/task/sched.cpp#L275) · [线程退出保存结果](../../kernel/task/user_task_exit.cpp#L140) · [B55 结果写回](../../kernel/task/sched.cpp#L558)

## 2. 接口与约定

```c
long user_waittid_blocking(long tid, TaskExitResult* result);
```

建议用 syscall 27 提供阻塞形式。26 号提供 B55 的非阻塞形式。阻塞形式成功时返回 TID，无效 TID、等待自己、记录已被其他调用取走或写回失败时返回 `-1`。目标活着时挂起调用者。两个线程可以等待同一目标，成功写回的一方消耗记录，其他调用再次查找时得到 `-1`。本批沿用单 hart 和关中断的 trap 路径，应用负责避免循环等待。 [Syscall 编号](../../include/task/syscall.h#L29)

## 3. 实现清单

1. 在 `task` 中加入 `int waiting_tid{-1};`，并在 `clear_metadata()` 恢复默认值。等待线程使用 `TASK_BLOCKED`、目标 TID 和零 `sleep_ticks`。定时器只推进有剩余 ticks 的睡眠任务。 [执行任务](../../include/task/private/task.hpp#L19) · [清理元数据](../../kernel/task/task.cpp#L3) · [定时唤醒](../../kernel/task/sched.cpp#L94)
2. 在 `sched.cpp` 接入阻塞入口，复用 B55 的 TID 校验、结果查询和写回。立即能完成时把结果写入原现场的 `a0`，返回原现场。遇到 `SYSCALL_ERR_WOULD_BLOCK` 时，保持 `a0`、`a1`、`a7` 的原值，记录目标 TID，把 `sepc` 减 4，标记当前任务阻塞，返回 `sched_reschedule(frame)` 选出的现场。分发表入口已经对 `sepc` 做过一次加 4。新 handler 直接返回阻塞入口交回的现场。 [现有 handler](../../kernel/task/syscall_dispatch.cpp#L192) · [ecall 推进](../../kernel/task/syscall_dispatch.cpp#L257)
3. 在 `finish_user_task()` 中，调用 `user_task::finish()` 后、重新调度前，扫描现有任务槽。只唤醒 `TASK_BLOCKED`、同一个 `Process`、`waiting_tid` 等于退出任务 TID 的任务，先清 `waiting_tid` 再设为 `TASK_READY`。已阻塞的等待者也属于活任务，目标退出时会沿 B55 的同进程分支保存结果。 [退出和切换边界](../../kernel/task/sched.cpp#L617) · [活任务判定](../../kernel/task/task_table.cpp#L158)
4. 新编号接分发表，在 `user_api.h` 声明，再照 `user_waittid` 增加汇编包装。 [现有声明](../../user/user_api.h#L48) · [汇编包装](../../user/syscall.S#L157)

## 4. 固定验收

**P0 由协作者验证。** 隔离 QEMU 让 A2 睡两个 timer tick 后退出，A1 调用一次阻塞等待。观察 A1 进入 `TASK_BLOCKED`，期间有定时器活动且 A1 未返回用户态，A2 保存结果后 A1 被唤醒并拿到约定的退出码。再用已退出的 TID 和无效写回地址调用，确认得到 `-1` 且合法地址可以取回结果。拒绝未知 TID，原有 26 号在目标活着时仍返回 `-2`。

基础验证使用 `make -j4`、`make test`、`make test-process`。P1 可让两条线程同时等一个 TID，确认只有一次成功消费。

### 固定 P0 结果

用户态探针调用正式的 syscall 27，等待者 TID 5 位于任务槽 4，目标 TID 3 位于任务槽 2。修复前，汇编符号拼成 `user_waitpid_blocking`，探针链接失败。只修符号后，QEMU 观察到等待者在目标退出后仍阻塞。唤醒路径随后改为按退出 TID 匹配，并扫到任务表的 `high_water()`。 [链接证据](../../.cache/b56-join-v4fptn2d/before-build.log) · [唤醒修复前](../../.cache/b56-join-v4fptn2d/before-wake-qemu.log) · [退出时的扫描](../../kernel/task/sched.cpp#L617)

复验观察到等待者跨两个 tick 保持阻塞，目标退出后才被唤醒，并拿到退出码 23。未知 TID、当前 TID、外进程 TID 和已消费的 TID 均返回 `-1`。无效地址写回失败后能合法重试，26 号在目标活着时仍返回 `-2`。`make -j4`、4 项宿主测试及 27 项进程回归通过。 [QEMU 专项](../../.cache/b56-join-v4fptn2d/after-qemu.log) · [进程回归](../../.cache/process-regression/20261202-223926-61/results.json)

## 5. 理解题

1. A1 被设为 `TASK_BLOCKED` 后，为什么下一次 timer tick 无法唤醒它？
2. 切走 A1 前把 `sepc` 减 4，为什么还要保留原来的 `a0`？
3. A2 退出后，A1 被唤醒但还没得到调度。此时 A3 先用非阻塞接口取走 A2 的结果，A1 恢复时会得到什么？

### 作者原答（2026-12-02）

> waiting_tid != exiting->task_id
>
> 留着之前的tid，等本次任务完成就继续执行退出
>
> A2退出信息

### 集中澄清

1. 定时器唤醒需要 `TASK_BLOCKED` 且 `sleep_ticks > 0`。A1 等线程退出时 `sleep_ticks == 0`，因此保持阻塞。线程退出路径比对同进程等待者的 `waiting_tid` 与退出线程的 `task_id`，相等时才唤醒。 [定时唤醒](../../kernel/task/sched.cpp#L94) · [退出唤醒](../../kernel/task/sched.cpp#L631)
2. 原 `a0` 保存要等待的 TID。A1 恢复后重新执行同一个 `ecall`，用 `a0` 里的 TID 查找退出记录，再把结果写到 `a1` 指向的用户地址。随后 A1 从等待调用返回，继续执行自己的后续代码。 [阻塞入口](../../kernel/task/sched.cpp#L595)
3. A3 成功写回时已经消费唯一一条 A2 退出记录。A1 被唤醒后重试查找，得到 `-1`。唤醒只把 A1 改为 `TASK_READY`，结果由实际收集成功的调用取得。 [查找与清槽](../../kernel/task/sched.cpp#L565)
