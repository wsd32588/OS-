# B57 进程内阻塞互斥锁

本批为每个 `Process` 提供一把锁。A1 持锁修改共享数据时可以被抢占，A2 尝试获取同一把锁时进入阻塞，等 A1 解锁后再尝试。沿用 B56 的挂起、唤醒和 `ecall` 重试。加锁、解锁和持锁退出已通过固定 P0。 [B56 验收](BATCH56_BLOCKING_WAITTID.md#固定-p0-结果)

## 1. 先跟一趟临界区

A1 获取锁，读到共享计数 `10`，准备写 `11`。它写入前让出 CPU。A2 调用加锁，内核看到锁属于 A1，就挂起 A2。A1 恢复后写入 `11` 并解锁。A2 醒来重试加锁，成功后读到 `11`，再加成 `12`。共享计数由用户程序保存，内核记录锁的持有者和等待中的任务。 [用户态阻塞入口示例](../../kernel/task/sched.cpp#L595)

## 2. 接口和语义

```c
long user_mutex_lock(void);
long user_mutex_unlock(void);
```

加锁用 syscall 29，解锁用 syscall 30。两者成功返回 `0`。加锁遇到别的持有者时阻塞，同一线程重复加锁返回 `-1`，解锁仅允许持有者。持锁线程退出或因用户态异常结束时，把锁标为已遗弃，唤醒等待者，后续加锁返回 `-1`。持锁者可能在共享数据写到一半时退出，等待者据此可以报告失败。本批沿用单 hart、关中断的 syscall 路径，唤醒后由调度顺序决定谁先重新取得锁。 [系统调用编号](../../include/task/syscall.h#L33)

## 3. 实现顺序

1. 在 `Process` 表达锁的三个状态。私有字段 `mutex_owner_tid` 用 `kMutexUnlocked`、`kMutexAbandoned` 表示空闲和已遗弃，非负值存持有者 TID。尝试加锁返回内部三态，分别表示取得锁、由另一线程持有、当前请求无效。解锁时比较调用者 TID。退出时只有持有者能把锁转成已遗弃。进程槽重置时恢复空闲。成功 `exec` 在新映像提交时把锁恢复为空闲，失败路径保留状态。子进程使用自己新分配的锁。 [Process 声明](../../include/process/process.hpp#L24) · [进程重置](../../kernel/process/process.cpp#L217) · [exec 提交](../../kernel/task/user_task_exec.cpp#L323)
2. 在 `task` 加一个 `bool waiting_for_mutex{}`，并在 `clear_metadata()` 中清理。加锁入口通过 `current_user_task_for_syscall()` 取得当前任务，并用它的 TID 尝试取得锁。遇到其他持有者就设置等待标记和 `TASK_BLOCKED`，将 `sepc` 减 4，再返回下一个任务的现场。重试成功后把 `0` 写入调用者的 `a0`。 [任务结构](../../include/task/private/task.hpp#L19) · [任务槽清理](../../kernel/task/task.cpp#L3) · [现有阻塞入口](../../kernel/task/sched.cpp#L595)
3. 在 `sched.cpp` 写一个局部唤醒函数，扫描到 `high_water()`。对同一 `Process` 中带互斥锁等待标记的阻塞任务，清标记并设为 `TASK_READY`。解锁成功或持锁者退出后调用这个函数。正常解锁先释放锁，等待者恢复后重试。退出时先标为已遗弃，等待者恢复后看到错误。 [退出路径和现有唤醒扫描](../../kernel/task/sched.cpp#L617)
4. 接入分发表、`user_api.h` 和 `syscall.S`。两个 handler 分别用 `MUTEX_LOCK` 和 `MUTEX_UNLOCK` 调 `sched_mutex()`，都直接返回调度入口交回的现场。 [互斥锁 handler](../../kernel/task/syscall_dispatch.cpp#L202) · [用户包装](../../user/syscall.S#L169)

## 4. 固定验收

**P0 由协作者验证。** 隔离 QEMU 中 A1 获取锁，主动让出 CPU，把 A2 留在等待状态。确认 A2 在 A1 解锁前未进入临界区，解锁后拿到锁、读到 A1 提交的数据。验证重复加锁和非持有者解锁返回 `-1`。再让一条持锁线程直接退出，确认等待者醒来并收到 `-1`。用 `make -j4`、`make test`、`make test-process` 复验原功能。P1 可补成功 `exec` 重置锁及失败 `exec` 保留锁状态。

### 加锁与解锁复验

统一入口后，隔离 QEMU 确认 A2 在 A1 持锁时阻塞，A1 解锁后 A2 重试成功，共享计数由 10 增至 12。重复加锁与非持有者解锁返回 `-1`。修正了空闲初值和解锁汇编符号。 [专项日志](../../.cache/b57-mutex-entry-wp019atk/qemu.log)

持锁退出也已通过隔离 QEMU 验证。同进程等待者阻塞后，持锁线程以 42 退出，内核标记锁已遗弃并唤醒等待者。等待者的加锁调用返回 `-1`，随后成功收集退出码 42，再次加锁仍返回 `-1`。本次内核构建、4 项宿主测试和进程回归均通过。 [持锁退出日志](../../.cache/b57-owner-exit-jatuhuy6/qemu.log) · [进程回归](../../.cache/process-regression/20261203-182955-113/results.json)

### 进程槽复用与 exec（2026-12-03）

隔离 QEMU 中，PID 1 持锁退出，父进程收集后，PID 2 复用同一个进程槽 1，首次加锁成功。PID 2 持锁执行无效程序编号，`exec` 返回 `-1`，原线程仍能解锁。它重新持锁并成功执行有效程序，新映像首次加锁成功。本轮内核构建、4 项宿主测试及进程回归均通过。 [专项日志](../../.cache/b57-reset-kkphn4sc/qemu.log) · [进程回归](../../.cache/process-regression/20261203-205219-3/results.json)

## 5. 理解题

1. A1 拿到锁后调用 `user_yield()`。内核通过哪个值判断随后运行的 A2 应该阻塞？
2. A1 解锁把 A2 标成 `TASK_READY`。从被唤醒到进入临界区，A2 在哪一步真正取得锁？
3. A1 更新了共享数据的前一半，然后持锁退出。A2 恢复时会收到什么，为什么？

### 作者原答（2026-12-03）

> 内核只看Process::mutex_owner_tid里面存着的锁到底是谁，里面是A1的tid
>
> A1解锁之后A2切换，这时候A2才刚变为准备状态，此时锁是没人人持有，等到了A2做mutex lock的时候锁才归A2
>
> 返回-2，因为锁被人持有并且挂起，返回成功，A2会看到错误的内容，比如owner_mutex_tid调用返回就不是A2的内容，更改情况会算到A1头上

### 集中澄清

1. A1 让出 CPU 后，进程的 `mutex_owner_tid` 仍保存 A1 的 TID。A2 加锁时，`Process::mutex()` 发现另一线程持锁，返回内部结果 `-2`。调度器据此挂起 A2。 [加锁分支](../../kernel/process/process.cpp#L103)
2. A1 解锁时先把锁设为空闲，唤醒函数再把 A2 标成可运行。A2 获得 CPU 后重试原来的 `ecall`，若锁仍空闲，执行 `mutex_owner_tid = tid` 才取得锁。 [唤醒](../../kernel/task/sched.cpp#L617) · [取得锁](../../kernel/process/process.cpp#L110)
3. A1 持锁退出时，内核先把锁标为 `kMutexAbandoned`，再唤醒 A2。A2 重试后，用户态的 `user_mutex_lock()` 返回 `-1`。互斥锁记录持有者，用户对共享内存的写入直接生效。例如 A1 从一个余额扣了 10，给另一个余额加 10 前退出，A2 若继续计算总额就会少算 10。 [持锁退出](../../kernel/task/sched.cpp#L642) · [重试结果](../../kernel/process/process.cpp#L104)
