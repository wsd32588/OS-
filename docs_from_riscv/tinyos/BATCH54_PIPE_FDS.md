# BATCH54 给管道接上一对 FD

2026-11-29 开始。目标是让 U 态程序通过 `user_pipe()` 得到读端和写端，再用已有的 `user_write_fd()`、`user_read()` 和 `user_close()` 传递字节。本批验收做到父子进程共享管道端点。Shell 的 `|` 和阻塞式唤醒排在后续。 [第七章路线](PIPE_PRIMER.md#5-第七章目前走哪几步)

## 1. 一次 `user_pipe()` 创建什么

假设进程已经占用了 FD 0、1、2。程序传入 `int fds[2]` 的用户地址。成功后 `fds[0] == 3`、`fds[1] == 4`，因为这时 3 和 4 是最靠前的两个空槽。

```text
进程的 Bind
  FD 3 → OpenFile（只读） ─┐
  FD 4 → OpenFile（只写） ─┴→ PipeBuffer（共同的 256 字节缓冲区）
```

U 态包装把数组地址放在 `a0`，把系统调用号放在 `a7` 后执行 `ecall`。S 态文件系统调用入口拿到当前进程，通过这个进程的 `Bind` 安装 FD，再用它的用户页表把两个编号写回。随后用户调用 `write(4, "ABC", 3)`，写端的 `OpenFile` 把三个字节交给 `PipeBuffer`。`read(3, buf, 3)` 经读端取出字节，内核完成用户复制后才提交消费。 [文件调用入口](../../kernel/task/sched.cpp#L590) · [现有 read 提交顺序](../../kernel/fs/file_syscall.cpp#L101) · [PipeBuffer](../../include/fs/pipe_buffer.hpp#L11)

`fork` 会给子进程复制一张 FD 表。父子的 FD 4 都引用同一个**写端 `OpenFile`**，所以父进程关闭自己的写端时，只减少这个对象的引用数。写端 `OpenFile` 的最后一个引用释放，缓冲区才进入写端已关的状态。读端先把剩余字节读完，下一次正长度读取才返回 EOF。 [现有 FD 继承](../../kernel/fs/file_descriptor_table.cpp#L138) · [打开对象最后释放](../../kernel/fs/open_file.cpp#L173)

## 2. 从 `OpenFile` 开始实现

### 第一步让打开对象能代表管道两端

在 `include/fs/open_file.hpp` 和 `kernel/fs/open_file.cpp` 给 `tinyos::fs::OpenFileKind` 加 `Pipe`，在 `OpenFile` 保存指向共享管道槽的指针。建议由 `OpenFilePool` 提供小容量的固定管道槽，每槽放一个 `PipeBuffer` 和存活端点对象数。首版容量建议为 4，代码用常量表达。每条管道成功创建时有两个端点对象，槽地址在它们存活期间固定。

共享管道槽可使用 `ResourceSlots<PipeSlot, PipeTag, 4>`。容器负责分配空槽和校验句柄，`OpenFilePool` 负责取得槽后复位 `PipeBuffer` 并初始化端点数。槽对象常驻，`release()` 只释放占用并改变代数。需要从 `OpenFile` 释放共享管道槽时，可以让两个端点保存同一个管道槽句柄，再由所属池按句柄查找及回收。 [定长资源槽](../../include/lib/resource_slots.hpp#L19)

给 `tinyos::fs::OpenFilePool` 加一个成对创建入口，例如 `bool acquire_pipe(OpenFile*& reader, OpenFile*& writer) noexcept`。先找齐一个空管道槽和两个不同的空 `OpenFile` 槽，再初始化它们。成功时两个对象各有一个引用，访问模式分别为 `ReadOnly` 和 `WriteOnly`。资源不足时返回 `false`，池及两个输出指针保持原状。复用的管道槽需要恢复空队列和两端打开状态。

| 位置 | 管道分支做什么 |
| --- | --- |
| `OpenFile::read_current()` | 权限检查后调用 `PipeBuffer::read_current()`，取得队首前缀。 |
| `OpenFile::commit_read()` | 调用 `PipeBuffer::commit_read()` 消费已交付的字节。 |
| `OpenFile::write()` | 权限检查后调用 `PipeBuffer::write()`，放在现有的磁盘文件判断前。 |
| `OpenFilePool::release()` | 引用从 1 降到 0 时，趁访问模式和管道指针仍然有效，关闭对应端点并减少存活端点对象数。两个端点对象都释放后，这个管道槽可以复用。 |

管道的数据位置由队列管理。`fork`、`dup2`、进程退出和 `close` 继续走现有 `retain()`、`release()`。复制 FD 只增加那个端点对象的引用数。 [打开对象实现](../../kernel/fs/open_file.cpp#L27) · [dup2](../../kernel/fs/file_descriptor_table.cpp#L163)

### 第二步把一对端点装进现有 FD 表

在 `include/fs/file_descriptor_table.hpp` 和 `kernel/fs/file_descriptor_table.cpp` 增加 `tinyos::fs::FileDescriptorTable::open_pipe(OpenFilePool& pool, int (&out_fds)[2])`。按编号从小到大找两个**不同的**空位，找齐后向池申请两个打开对象，成功后再写两个 `entries_` 槽及 `out_fds`。返回 `0` 表示成功，表或池容量不足返回 `-1`。这里要在已经装有标准流的表里插入两项。用于接收整张表的 `adopt()` 要求目标表为空。 [现有空槽查找](../../kernel/fs/file_descriptor_table.cpp#L202) · [整表交接](../../kernel/fs/file_descriptor_table.cpp#L125)

沿原有文件服务接入 `tinyos::fs::open_pipe()`，使用 `kernel/fs/file_service.cpp` 里已有的 `g_open_files`。接着给 `tinyos::Bind` 加 `open_pipe(int (&out_fds)[2])`，把本进程的 `files` 交给文件服务。普通文件和两个管道端点因此由同一个打开对象池处理关闭。 [文件服务](../../kernel/fs/file_service.cpp#L15) · [现有 Bind 文件接口](../../kernel/process/bind.cpp#L13)

### 第三步把两个编号交给用户程序

在 `include/task/syscall.h` 分配 `SYSCALL_PIPE = 24`。`kernel/task/syscall_dispatch.cpp` 的表要扩到 `SYSCALL_PIPE + 1`，把新编号接到 `handle_file_syscall`。在 `kernel/fs/file_syscall.cpp` 的 `tinyos::fs::dispatch_file_syscall()` 加对应分支，把 `frame.a0` 传给 `tinyos::fs::syscall_pipe(Process&, uintptr_t)`。新函数在 `include/fs/file_syscall.hpp` 声明。用户入口按 `user_close` 的写法，在 `user/syscall.S` 加 `user_pipe`，在 `user/user_api.h` 声明 `long user_pipe(int out_fds[2]);`。 [系统调用表](../../kernel/task/syscall_dispatch.cpp#L209) · [用户汇编包装](../../user/syscall.S#L103)

`syscall_pipe()` 用内核局部 `int fds[2]` 接收编号，创建成功后用一次 `user_copy_to()` 写回两个 `int`（RV64 当前 ABI 中共 8 字节）。输出地址无效或写回失败时，用普通关闭路径归还本次安装的两个 FD，返回 `-1`。跨页写回可能已复制合法前缀，用户程序只在返回 `0` 时使用结果。系统调用返回失败后，两个新 FD 都应查不到，原有 FD 和池资源不受影响。 [用户内存写回实现](../../kernel/mm/user_access.cpp#L58)

```text
找齐两个 FD → 创建一对端点 → 装表 → 写回两个编号 → 返回 0
                                    写回失败 → 关闭两端 → 返回 -1
```

## 3. 固定 P0

验收由协作者负责，QEMU 用户探针使用隔离副本。以下场景走同一套 `Bind`、FD 表和打开对象池。

| 场景 | 可观察结果 |
| --- | --- |
| 用户态来回传三个字节 | `user_pipe()` 成功，新的空管道正长度读返回 `-2`。用写端写 `ABC` 返回 `3`，用读端读回 `ABC` 返回 `3`，反向使用读端写或写端读返回 `-1`。 |
| 最后一个写端与 EOF | 宿主从父表继承到子表后关闭父表的写端，空读仍返回 `-2`。QEMU 用户探针 `fork` 后让子进程写 `ABC` 并退出，父进程关闭自己的写端并收集子进程，随后先读到 `ABC`，再读到 `0`。 |
| 失败可以重试 | FD 表仅剩一个空位时创建失败，原 FD 和空位保持。用户结果地址无效时返回 `-1`，两个候选 FD 都可被下次成功创建复用。 |
| 基线 | `make -j4`、`make test`、`make test-process` 通过。 |

用户探针收集子进程时，如果 `user_waitpid()` 返回 `-2`，先 `user_yield()` 再重试。等子进程写完并退出后再读，测试结果就与父子谁先被调度无关。 [当前 waitpid 返回值](../../kernel/task/syscall_dispatch.cpp#L55)

P1 可选验证打开对象池只剩一个槽、管道池全满的情况，以及 `dup2` 保留写端引用时的 EOF。P2 可选把用户结果数组放到页边界，前一页可写、后一页缺映射，核对失败后两端均已回收。

```bash
make -j4
make test
make test-process
```

开批基线已通过内核构建、4 项 CTest 和 27 项 QEMU 进程检查。管道 FD 的专用场景待实现后验证。进程基线见 `.cache/process-regression/20261129-203532-9/results.json`。

### 首轮检查与修正（2026-11-30）

作者已接通 `user_pipe()`、文件分派、`Bind` 和两端 FD 的分配。首次宿主回归有 3 项因空指针崩溃，QEMU 进程回归也触发了内核 trap。`OpenFile::commit_read()` 的内置文件分支多调用了一次 `pipe_->commit_read()`。协作者移除该调用，内置文件按原有逻辑推进文件偏移，管道在自己的分支提交队列消费。修正后内核构建、4 项 CTest 和 27 项 QEMU 进程检查通过。前后记录见 `.cache/process-regression/20261130-013500-18/` 和 `.cache/process-regression/20261130-013550-11/results.json`。 [提交读实现](../../kernel/fs/open_file.cpp#L108)

### 固定 P0 通过（2026-11-30）

- 宿主探针通过 6 个场景。覆盖双向权限、`ABC` 读写和提交、父子 FD 表继承、最后一个写端关闭后的排空及 EOF。仅剩一个 FD 或一个 `OpenFile` 槽时分配失败，释放资源后重试成功。另验证满管道、短写和四个管道槽的复用。日志见 `.cache/batch54-host.uEzOzM/probe.log`。
- QEMU 在隔离副本运行真实的 U 态调用，10 项检查通过。父子通过第二条管道同步，确认子进程仍持有第一条管道的写端时父进程空读返回 `-2`。子进程写入 `ABC` 并退出后，父进程收集状态，先读到三个字节，再读到 `0`。连续 12 次向未映射的结果地址写回均返回 `-1`，两端 FD 均已归还，随后重试拿到原来两个编号。仅剩一个空 FD 时，创建失败并保留已有描述符和输出哨兵。结果见 `.cache/b54-pipe-qemu-hamat90_/retry/results.json` 和同目录 `qemu.log`。
- 首次 QEMU 专项探针没有可写的 ELF 加载段，启动检查在用户程序运行前拒绝了该镜像。为探针加入有初值的数据后复跑通过。正式内核和用户源码的字节保持一致。
- 500 轮任务槽压力测试通过，记录见 `.cache/task-table-stress/20261130-013640-45/results.json`。

## 4. 验收后的理解题

1. 父进程用 FD 4 指向写端，子进程继承 FD 4。父进程 `close(4)` 会改哪张表，哪个对象的计数会变？
2. 子进程写了 `ABC` 后关闭最后一个写端。父进程用长度为 2 的缓冲区读三次，按顺序返回什么？
3. 一对 FD 已装表，`user_copy_to()` 因目标第二页不可写而失败。内核要收回哪两条引用，用户程序该怎么处理结果数组？

### 作者原答（2026-11-30）

> 父进程会关闭自己那张bind里的FD表的文件，对应OpenFile的reference_coun数量会变
>
> 不知道commit_read了没有，不过没说我当没有了，那就是3次都读到AB
>
> read writer？

### 集中澄清

1. 父进程只清掉自己 `Bind` 的 FD 4。假设父子各持有一个写端 FD，同一个写端 `OpenFile` 的引用数从 `2` 变为 `1`，所以写端保持打开，子进程的 FD 4 仍可写。 [关闭 FD](../../kernel/fs/file_descriptor_table.cpp#L26) · [最后一个引用](../../kernel/fs/open_file.cpp#L200)
2. 题面没有写明读接口。连续三次调用 `read_current()` 且从未提交，每次都会得到 `AB`。按本批验收里的 `user_read()` 理解，且用户缓冲区有效时，每次成功复制后 `syscall_read()` 都会提交相应字节，结果依次是 `2`（`AB`）、`1`（`C`）、`0`（EOF）。 [读系统调用的复制与提交](../../kernel/fs/file_syscall.cpp#L104)
3. 两条分别是新装入当前进程 FD 表的读端和写端引用。内核关闭两个 FD，最后释放管道槽。跨页失败可能已经写入用户数组的一部分，所以用户看到 `-1` 时丢弃整个结果数组。 [系统调用回滚](../../kernel/fs/file_syscall.cpp#L190) · [逐页写回](../../kernel/mm/user_access.cpp#L81)
