# B65 让 UART 中断唤醒等待读取的任务

2026-12-06，接线完成，固定 P0 通过。

## 1. 跟一次空队列读取

用户 shell 调用 `user_read(0, &byte, 1)`，由 `ecall` 进入 S-mode。文件层通过 FD 表找到控制台对象，并尝试从输入队列取字节。这个 FD 可能是 0，也可能由 `dup2` 指向同一个控制台对象。队列暂空时，`tinyos::fs::syscall_read()` 向分派器报告 `WOULD_BLOCK`，并说明这个读者能由 UART 中断唤醒。 [文件读入口](../../kernel/fs/file_syscall.cpp) · [syscall 分派](../../kernel/task/syscall_dispatch.cpp)

分派器让 `sched_block_console_read()` 标记本次等待，复用 `block_and_retry_syscall()` 将任务置为 `TASK_BLOCKED`，把保存的 `sepc` 移回原来的 `ecall`。原有的 FD、地址和长度继续保存在寄存器现场里。调度器选择可运行任务，或者让 hart 进入 idle。单 hart 上从检查空队列到登记等待一直关闭 S-mode 中断，IRQ 无法插在这两步之间。 [阻塞与重试](../../kernel/task/sched.cpp)

主机发来一个 `A` 时，`trap_handler()` 领取 UART 的 PLIC 源，读取数据并放入控制台队列，完成 PLIC 应答后通知调度器。调度器唤醒等待控制台输入的任务，并在有任务被唤醒时立即重新调度。读者恢复后重新进入原来的 `ecall`，重新查询 FD 和缓冲区。文件层先写回用户地址，成功后才提交出队。 [中断路径](../../kernel/arch/riscv/trap.c) · [输入队列入口](../../kernel/console/console_service.cpp)

## 2. 等待边界

- IRQ 模式的控制台读取请求长度大于零且队列暂空时才能睡眠。零长度直接返回 0，错误 FD 直接返回 -1，活管道暂空仍返回 `WOULD_BLOCK`，无写端的空管道返回 EOF。
- 控制台等待标记放在当前 `task` 上。唤醒时清除，任务槽初始化和回收时也清除。输入中断只检查控制台等待标记，定时睡眠、线程收集和 mutex 使用各自的唤醒条件。 [任务标记](../../include/task/private/task.hpp) · [清理](../../kernel/task/task.cpp)
- 一个 IRQ 可入队多个字节。调度器唤醒所有控制台等待者，读者按调度顺序竞争同一个队列。如果其余读者重试时队列已空，就再次睡眠。写回失败返回 -1，字节保留到下一次合法读取。
- 文件描述符、页表与目标地址按每次 syscall 重新取用，等待期间只保存用户执行现场。调试台继续用轮询模式。

## 3. 固定 P0

- 使用隔离 QEMU 探针。发出第一个字节前，确认读者已阻塞、保存的 `sepc` 回到 `ecall`、至少一次 idle timer 后仍阻塞。发送单字节 `A` 后，确认中断先入队并唤醒，原读返回 1 和 `A`。
- 将标准输入复制到 FD 4。用坏目标地址读，发送 `B` 后应返回 -1。接着用合法地址读取，期间只发送那一个 `B`，核对重试读到原字节。
- 让两个进程同时阻塞在控制台。发送一个 `C`，确认两个读者都可重试，其中一个读到 `C`，另一个再次阻塞。再发 `D`，等待两个读取各完成一次。
- 使用普通用户 shell 执行 `/bin/worker --stdin < /etc/about`，使用 `kdbg` 执行 `cat /etc/about`。核对文本和提示符，并跑默认构建、宿主、进程、QEMU 回滚及 500 轮压力回归。

### 验收结果（2026-12-06）

串口探针确认空读保存原参数并回到 `ecall`，idle timer 发生后读者仍阻塞。发送 `A` 后，IRQ 立即从 idle 唤醒读者。FD 4 的坏地址写回失败后，合法地址读回同一个 `B`。两个读者收到一次 `C` 的通知后都重试，未读到字节的一方继续阻塞，`D` 到达时能从正在运行的任务切到该读者。零长度、无效 FD、管道暂空与 EOF 检查均通过。 [专项串口日志](../../.cache/b65-console-wait-fCZOyv/probe.log) · [夹具与运行命令](../../.cache/b65-console-wait-fCZOyv/run.py)

普通用户 shell 与 `kdbg` 均输出 `TinyOS builtin fs` 后回到提示符。专项、用户 shell 和调试台在 `-O3` 隔离构建也通过。默认构建、4 项 CTest、27 项进程检查、两套 QEMU 回滚探针和 500 轮槽位压力通过。 [用户 shell](../../.cache/b65-console-wait-fCZOyv/user-shell.log) · [调试台](../../.cache/b65-console-wait-fCZOyv/kdbg.log) · [优化构建专项](../../.cache/b65-console-wait-fCZOyv/O3/probe.log) · [进程回归](../../.cache/process-regression/20261206-211027-48/results.json)

## 4. 理解题

1. 只剩 shell 可运行，第一次空读把哪个任务的 `sepc` 往回挪？此时 UART IRQ 还未发生，调度器先选谁？
2. FD 4 的坏地址让 `B` 写回失败。第二次用合法地址为何还能读到同一个 `B`？哪一步才更新队首？
3. 两个读者只等到一个 `C`。为什么可以把两个都唤醒？没拿到字节的读者重试后进入什么状态？
