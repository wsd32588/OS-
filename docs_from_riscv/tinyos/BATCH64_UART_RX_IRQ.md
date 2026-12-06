# B64 让串口收到字符时通知内核

2026-12-06，接线完成，固定 P0 通过。

## 1. 用一个 `A` 看整条路径

B64 前，用户程序调用 `user_read(0, ...)` 后，`tinyos::fs::syscall_read()` 才调用 `poll_console_input()`，轮询 UART 并把读到的字节放到控制台输入队列。本批在 `CONSOLE_MODE=user` 把生产端移到中断入口。主机发出 `A` 时，UART 通知 PLIC，PLIC 再通知 hart 0 的 S-mode。`trap_handler()` 领取源号，读出 `A`，交给现有 `InputQueue`，然后回复 PLIC。之后 `user_read(0, ...)` 从队列取走 `A`。 [用户读入口](../../kernel/fs/file_syscall.cpp#L67) · [输入队列](../../include/console/input_queue.hpp) · [rCore 串口驱动](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter9/2device-driver-1.html)

本批的验收点是**第一次读之前，`A` 已经进队，读完一次后队列为空**。用户 `read` 的暂空返回值继续用于验证队列状态。`kdbg` 跑现有轮询回归。B64 验收后先做对象边界重构，收口后再安排阻塞式设备 I/O。 [B64 后的重构顺序](OBJECT_MODEL_MIGRATION.md#4-b64-后的重构顺序)

## 2. 先搭 PLIC 寄存器访问

本机 `qemu-system-riscv64 -machine virt -smp 1` 导出的设备树显示，UART0 的 MMIO 基址是 `0x10000000`，PLIC 的基址是 `0x0c000000`。UART 的源号是 `10`。PLIC 把 hart 0 的 M-mode 和 S-mode 依次列为 context `0` 和 `1`。CPU 收到 S-mode 外部中断时，`scause` 的低位原因码是 `9`。进入 trap 后读 PLIC 才会知道这次是哪一条设备线。 [本机设备树摘要](../../.cache/b64-uart-platform-6ISOzI/topology.json) · [PLIC 规范](https:/PLIC/github.com/riscv/riscv-plic-spec/blob/master/riscv-plic.adoc)

| 寄存器 | 地址 | 本批使用方式 |
| --- | --- | --- |
| UART 源的 priority | `0x0c000028` | 写 `1`，使源号 10 具有正优先级。 |
| S context 的 enable，第 0 个字 | `0x0c002080` | 设置 bit `10`，允许 hart 0 的 S-mode 接收 UART 中断。 |
| S context 的 threshold | `0x0c201000` | 写 `0`，让优先级 `1` 的源通过。 |
| S context 的 claim/complete | `0x0c201004` | 读出源号，处理后写回同一个非零源号。 |

从 `include/arch/riscv/plic.h` 和 `kernel/arch/riscv/plic.c` 开始。头文件放上述四个地址和 `PLIC_UART_IRQ = 10` 的常量，并声明三个函数。供 C 与 C++ 共用，参考仓库的 C 链接保护和 `<stdint.h>`。

```c
void plic_enable_uart(void);
uint32_t plic_claim(void);
void plic_complete(uint32_t source);
```

PLIC 寄存器用 `volatile uint32_t*` 读写。`plic_enable_uart()` 写优先级和阈值，enable 字用读改写设置 UART 位。`plic_claim()` 只读一次 claim 寄存器并返回源号。`plic_complete()` 由 trap 入口在处理完成后调用。把 `plic.c` 登记到架构编译清单。 [设备寄存器访问示例](../../kernel/drivers/uart.c) · [架构编译清单](../../kernel/arch/arch.mk)

在 `boot_init_kernel_vm()` 的 UART 映射附近，为用户控制台模式映射 PLIC 的三个 4 KiB 页。页首分别是 `0x0c000000`、`0x0c002000`、`0x0c201000`，可从上表中对应寄存器地址向下取整。每页用现有 `map_identity_range()` 和 `writable_flags`，失败走 `boot_fail()`。启动后验证这些地址在用户任务所借用的内核映射里可访问。 [启动映射位置](../../kernel/boot/private/boot_stages.cpp#L180) · [内核映射借用](../../kernel/mm/user_address_space/user_address_space.cpp)

## 3. 接 UART 接收和输入队列

1. **UART 只负责取字节。** 在 `include/drivers/uart.h` 声明 `void uart_enable_rx_interrupt(void);`，实现在 `kernel/drivers/uart.c`。UART IER 在基址加 `1`，bit `0` 对应接收可用中断。访问 IER 前保证 LCR 的 DLAB 位已清零，保持其他线路格式位。B64 只开启接收可用中断。现有 `uart_try_getchar()` 已经从 LSR 判断是否有数据，再从 RBR 取一个字节，可以直接复用。 [UART 源码](../../kernel/drivers/uart.c)
2. **控制台继续拥有输入队列。** 在 `ConsoleDevice` 提供 `bool enqueue_input(unsigned char byte) noexcept`，把字节交给已有的 `input_.try_push()`，设备未就绪或队列满时返回 `false`。在 `services/console.hpp` 声明 `bool tinyos::console::enable_irq_input() noexcept`，由启动代码在用户控制台已就绪时启用，控制台服务记录这一模式。给 C trap 提供 `bool console_enqueue_irq_byte(unsigned char byte)`，放在 `include/console/console_irq.h`，加 C 链接保护和 `<stdbool.h>`，在 `kernel/console/console_service.cpp` 调现有全局设备的入队函数。这个文件的宿主测试可以继续用注入的读写回调。 [设备对象](../../include/console/console_device.hpp) · [控制台服务](../../kernel/console/console_service.cpp)
3. **运行时只有一个 UART 读者。** 控制台开启 IRQ 输入后，`poll_console_input()` 返回 `0`，由 IRQ 入口读 UART。这样 `syscall_read()` 调用位置可以沿用现有结构，宿主夹具也能继续验证轮询模式。`TINYOS_CONSOLE_USER_IO` 下，`boot_create_tasks()` 启动的是 U-mode 程序，队列的消费者在 syscall trap 里，硬件进入 trap 时已清 `sstatus.SIE`。IRQ 入队和 syscall 读、提交在当前单 hart 上串行。`kdbg` 的 `task_a()` 在可抢占的 S-mode 中读写同一类队列，本批继续用轮询。 [两种启动配置](../../kernel/boot/private/boot_tasks.cpp#L9) · [为何当前队列需要串行访问](../../include/lib/byte_queue.hpp)

## 4. 把中断处理接到 `trap_handler()`

先补 `void trap_enable_external_irq(void);` 的声明和实现，位置是 `include/arch/riscv/trap.h` 和 `kernel/arch/riscv/trap.c`。照 `timer_init()` 设置 `sie` 的做法，用 `csrs sie` 置 `SEIE`，也就是 bit `9`。`sie.SEIE` 选择允许的中断种类，当前是否接受 S-mode 中断由现有 trap 与调度返回流程控制。 [时钟中断代码](../../kernel/arch/riscv/timer.c#L27)

在 `trap_handler()` 的时钟分支旁边接 `is_interrupt && code == 9`，用一个文件内部函数整理外部中断处理。按一次 `A` 的路径写：

1. 调 `plic_claim()` 得到 `source`。得到 `0` 就返回原 `frame`。这表示这次已无可领取来源。
2. 得到 `PLIC_UART_IRQ` 时，循环调用 `uart_try_getchar()`，有字节就交给 `console_enqueue_irq_byte()`，读到 `-1` 就停。可以按一次最多 32 字节来写。队列满时丢掉本次已经从 UART 读出的字节，保留已经排队的数据；先把硬件中的字节消耗掉，再对 PLIC 完成应答。
3. 每个领取的非零源号都传给 `plic_complete(source)` 一次。UART 的设备侧读取在前，PLIC 的完成写在后，可以在两者之间用已有风格的 I/O fence。直接返回入口的 `frame`，执行流沿原 `sepc` 恢复。 [trap 分派位置](../../kernel/arch/riscv/trap.c#L40) · [PLIC claim 语义](https://docs.riscv.org/reference/plic/plic-claims.html)

最后在 `boot_start_scheduler()`、`scheduler_start()` 之前为 `TINYOS_CONSOLE_USER_IO` 接一次初始化。此时页表和 trap 入口已就绪，`boot_configure_console()` 已成功，任务也已创建。依次启用控制台 IRQ 输入模式、设置 PLIC、打开 UART RX 中断、设置 `sie.SEIE`，沿现有调度入口进入用户态。 [启动顺序](../../kernel/boot/main.cpp) · [正式接线位置](../../kernel/boot/private/boot_stages.cpp#L441)

## 5. 固定 P0

由协作者在隔离副本做 QEMU 探针。用户程序输出 `[probe] ready` 后 `user_sleep(2)`，这段时间没有任何控制台 `read`。串口脚本见到标记只发送单个字节 `A`。隔离探针在 IRQ 成功入队后打印 `[probe] irq=10 queued A`，用户程序醒来后先打印 `[probe] read`，再调 `user_read(0, &byte, 1)`。核对三件事：

- `[probe] irq=10 queued A` 出现在 `[probe] read` 之前。
- 第一次读返回 `1`，字节等于 `A`，立即再读返回 `SYSCALL_ERR_WOULD_BLOCK`。发送时带换行会额外送入一个字节，所以探针发送的是原始单字节。
- 原版用户 shell 继续接收命令，时钟 tick 仍能调度，`kdbg` 能执行 `cat /etc/about`。跑 `make test` 和 `make test-process` 复核原有路径。

```sh
make -j4 CONSOLE_MODE=user
make qemu CONSOLE_MODE=user
make qemu CONSOLE_MODE=kdbg
make test
make test-process
```

### 验收结果（2026-12-06）

隔离 QEMU 单 hart 探针在收到 `ready` 后发送一个字节 `A`。串口按顺序记录如下。

```text
[probe] ready
[probe] irq=10 queued A
[probe] read
[probe] PASS first=1 byte=A second=WOULD_BLOCK
```

探针用静态字节作为用户读缓冲区，提供现有 ELF 加载器要求的可写段。用户任务执行 `user_sleep(2)` 后才首次读取，顺带验证时钟唤醒。原版用户 shell 执行 `/bin/worker --stdin < /etc/about`，调试台执行 `cat /etc/about`，两者都显示 `TinyOS builtin fs` 后回到提示符。`make test` 通过 4 项 CTest，`make test-process` 通过 27 项检查。 [IRQ 串口日志](../../.cache/b64-uart-irq-w9ty4hbz/probe.log) · [用户 shell](../../.cache/b64-uart-irq-w9ty4hbz/user-shell.log) · [内核调试台](../../.cache/b64-uart-irq-w9ty4hbz/kdbg.log) · [进程回归](../../.cache/process-regression/20261206-175222-3/results.json)
