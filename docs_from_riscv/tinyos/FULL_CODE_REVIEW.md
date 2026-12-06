# TinyOS 全量代码审查与 B64 后设计取舍

审查日期：2026-12-06
审查基线：`a82644e Checkpoint klib and glib foundation` + 当前未提交工作树
工作目录：`/home/asus/tinyos`
审查性质：只读审查和设计讨论；本文件是唯一新增源码树文件，未执行 clean、提交或推送。

证据标记：

- **[S]**：直接阅读当前源码、头文件、汇编、构建规则或测试脚本。
- **[I]**：由已读源码和调用关系推断，尚未用专门测量或测试验证。
- **[T]**：本次审查或当前工作树中实际执行过的测试结果。

---

## 0. 最值得优先处理的五项

1. **先修 Bind/执行项的访问方向和所有权。** 当前仍是 `Task -> Process -> Bind* -> FileDescriptorTable`，而目标文档是执行项直接持有 `BindHandle`，由 Bind 关联进程身份、任务表、FD 表和地址空间。见第 2、3 节。[S]
2. **拆 `sched.cpp` 的业务规则。** 当前 777 行文件同时承担调度核心、用户上下文校验、wait/reap、sleep、mutex、exec/fork 适配和退出通知。应只保留 current/ready/context switch，其他按 owner 拆出。[S]
3. **把 Bind 的内部布局真正隐藏起来。** 当前 `Bind::files` 是公开成员，`Bind` 的方法大量只是 `fs::*` 转发；同时 `Process::bind_` 是裸指针且与 TaskTable 同槽绑定。应先建立窄行为接口，再允许改内部字段。[S]
4. **不要用通用 kmalloc 一次性解决所有“上限”。** 用户地址空间、文件大小、挂载数量和内核对象数量是四种不同机制：VMA/页映射、磁盘 extent/块分配、MountTable、内核堆/池。见第 7 节。[S][I]
5. **先冻结 B64 的未完成边界和测试引用。** UART RX 中断仍未实现；`test/verify_syscall_write.py` 仍引用旧 `kernel/boot/main.c`。在修核心对象之前，先把这些已知红线和当前绿色测试固定下来。[S]

### 动手前必须先定的设计决定

| 决定 | 为什么不能边写边猜 |
|---|---|
| `BindHandle` 是稳定槽句柄，还是已解析的 `Bind* + generation` | 决定热路径是直接访问还是每次查表；也决定进程槽复用后旧句柄如何失效。 |
| Bind 是内嵌 Process、独立稳定槽，还是 Process 拥有独立对象 | 当前同槽 `binds_` 只是伪独立；不同选择会改变创建、exec、退出和测试夹具。 |
| 进程内任务表槽 0 的“主执行项”是否可以被回收/迁移 | 当前任务槽 0 没有特殊语义；B64 目标要求槽 0 稳定代表主执行项。 |
| exec 时 Bind 缓存的地址空间如何更新 | 当前地址空间由 `Process` 持有，Bind 还没有地址空间引用；如果缓存旧指针会在 exec 后悬空。 |
| 最后一个线程退出到 waitpid 收取之间保留哪些对象 | 当前任务槽先换出后回收，Process 记录保留到 waitpid；Bind/任务表若提前释放，旧句柄和退出记录语义会冲突。 |
| EventPool 是异步事件队列还是同步操作入口缓存 | 两者生命周期、取消、回调和性能评价完全不同。 |
| 文件大小扩容采用哪种磁盘格式 | 不是 kmalloc 能解决的；需要多 extent/间接块和磁盘块分配策略。 |

---

## 1. 审查范围、方法和仓库基线

### 1.1 清单

- `git ls-files`：506 个 tracked 文件。
- tracked 顶层分布：`experiments/` 106、`docs_from_riscv/` 91、`test/` 76、`include/` 71、`kernel/` 70、`tools/` 33、`user/` 23、`freestanding/` 8、`mk/` 5、`lib/` 4。
- 当前未提交源码相关改动包括 heap/Bind/console 直接构造、B64 文档和若干 loader/迁移改动；`.auth_backup_20261113.json`、`.idea/`、`kernel/fs/#builtin_fs.cpp#`、`test/net_queue_fixed.c`、`user/net_queue.h` 不属于本报告建议提交的项目源码。
- 本次检查了 `Makefile`、`mk/*.mk`、`lib/*.mk`、`user/*.mk`、`kernel/*/*.mk`、核心头文件和实现、汇编入口/链接脚本、用户 runtime/glib、测试 CMake 和主要 Python 验证脚本。

### 1.2 实际测试

本次审查阶段实际执行：

```text
make test CTEST='ctest --verbose'
  4/4 CTest，183 条 [PASS]，无新增 warning

make test-process
  27/27 checks，all_passed=True，build_warnings=[]
```

在本报告编写前的当前工作树中实际执行过：

```text
make -j4                 通过
make test-qemu           两个回滚探针通过
make test-stress         500 rounds，2000 workers
                         all_passed=True
```

本报告没有重新运行 QEMU、test-qemu 或 stress，因此后三项属于“当前工作树的已有实际运行”，不是本次报告阶段的全新证据。[T]

---

## 2. 当前架构地图

### 2.1 启动、trap 和用户入口

```text
OpenSBI
  -> kernel/arch/riscv/entry.S
  -> kernel/boot/main.cpp:kernel_main
  -> boot_init_pmm / boot_init_kernel_vm / boot_enable_paging
  -> initialize_heap
  -> boot mount/probe
  -> boot_start_user
  -> scheduler_start
  -> task_enter
```

关键事实：

- `kernel/boot/main.cpp:16-40` 初始化 PMM、Sv39、heap、磁盘/探针和用户任务，然后进入调度器。
- `kernel/arch/riscv/trap.c:40-68` 在每次 trap 入口先调用 `sched_recycle_pending_task()`，再处理 timer 或 U `ecall`；U fault 也送调度器退出路径。
- `kernel/arch/riscv/trap_entry.S` 在 U/S trap 间交换 `sp/sscratch`，保存 `trap_frame`，调用 `trap_handler`，恢复现场并 `sret`。
- 调度器启动后的正常“返回”路径不存在；`scheduler_start()` 进入第一个任务上下文。

### 2.2 task / Process / Bind / syscall

当前实际访问方向：

```text
task.proc
  -> Process
       -> Process::user_space_
       -> Process::bind_
            -> Bind::files
                 -> OpenFile*
```

`TaskTable` 当前同时持有：

```cpp
FixedSlots<task, 5> tasks_;
FixedSlots<Process, 5> process_;
FixedSlots<Bind, 5> binds_;
```

`TaskTable::allocate()` 在创建用户主执行项时选择 process 槽，并把同号 Bind 通过 `Process::bind_to()` 挂到进程上：

```text
kernel/task/task_table.cpp:181-205
kernel/process/process.cpp:260-269
```

因此当前的 Bind 不是“执行项侧通过 BindHandle 访问的热中心”，而是：

```text
Process 槽的一个同号附属对象 + FD 表的转发器
```

这正是与 B64 目标最大的结构差异。[S]

### 2.3 mm、FS、驱动和用户库

- `UserMemory` 固定 16 个 `UserMemoryPage`，是当前用户地址空间/线程栈/数据页的总记录上限：`include/mm/user_address_space/user_memory.h:9-21`。
- `FileDescriptorTable` 固定 8 个槽：`include/fs/file_descriptor_table.hpp:14,44`。
- `OpenFilePool` 固定 40 个对象，管道资源槽固定 4：`include/fs/open_file.hpp:74-95`。
- `Bind`、`Process`、`TaskTable` 固定 5 项，`Process` 线程退出记录固定 4：`include/task/private/task_table.hpp:10,48-50`、`include/process/process.hpp:22,72`。
- 磁盘 inode 只有一个连续 `data_sector` 和 32 位 `size_bytes`：`include/storage/disk_inode.hpp:51-54`；当前写入路径只接受空文件且最多 512 字节：`kernel/storage/disk_file.cpp` 的 `write_empty_disk_file`。
- 文件服务只有一组全局 disk cache/layout/io，未形成 MountTable：`kernel/fs/file_service.cpp:15-20`。
- UART 目前只有轮询 `uart_try_getchar()`：`kernel/drivers/uart.c:39-48`；trap 只识别 S timer IRQ：`kernel/arch/riscv/trap.c:18,51-64`。B64 UART RX IRQ 仍未实现。[S]

---

## 3. 三条真实路径的调用关系和资源寿命

### 3.1 同步 read

当前路径：

```text
U ecall
  -> trap_entry.S
  -> trap_handler (kernel/arch/riscv/trap.c:66-69)
  -> syscall_handle (kernel/task/syscall_dispatch.cpp:302-317)
  -> handle_read_fd (:190-193)
  -> handle_process_file (:184-188)
  -> current_user_process_for_syscall (sched.cpp:430-433)
  -> fs::syscall_read (kernel/fs/file_syscall.cpp:46-102)
       -> Process::root() (:52)
       -> Process::binding() -> Bind::find_open_file (:61)
       -> FileDescriptorTable::get (:58-63)
       -> OpenFile::read_current (:81-82)
       -> user_copy_to (:91-95)
       -> OpenFile::commit_read (:97-99)
```

对象寿命：

| 对象 | 创建者/所有者 | 本次调用中的状态 |
|---|---|---|
| Task/执行槽 | `TaskTable::allocate` | 当前 `TASK_RUNNING`，由 `current_task` 选中 |
| Process | TaskTable process 槽 | 借用 `Process&`，`root()` 和 `bind_` 必须有效 |
| Bind | TaskTable binds 槽，Process 只存裸指针 | 借用，生命周期与进程槽绑定 |
| FD 表 | Bind 内嵌 | 借用并读取槽 |
| OpenFile | `OpenFilePool` | FD 槽借用一个 `OpenFile*`，没有额外 retain |
| 用户页表 | Process 的 `UserAddressSpace` | 借用 `root`，`user_copy_to` 期间必须保持活动根/映射 |

关键语义：

- `user_copy_to` 成功后，才调用 `commit_read`。用户在写回失败时仍可重试并读到原字节；这是现有测试保护的行为，不能因为简化代码提前消费。
- `commit_read` 失败走 `PANIC_KERNEL`，因为已经向用户交付字节，无法安全地假装未读。
- 这条路径没有 yield、没有引用计数 retain；安全性依赖“syscall 期间关中断、当前进程/Bind/FD/页表不被并发修改”的单 hart 假设。该假设在 `current_user_process_for_syscall()` 的 SIE 检查中体现。[S][I]
- `Process::binding()` 没有空检查，`syscall_read` 直接解引用；生产路径靠 TaskTable 分配时先 `bind_to` 保证。这是一个隐含前置条件，应该在接口上写成不变量或明确检查。[S]

### 3.2 创建线程

当前路径：

```text
U ecall 25
  -> syscall_handle
  -> handle_create_thread (syscall_dispatch.cpp:261-264)
  -> sched_create_thread (sched.cpp:547-560)
  -> current_user_task_for_syscall
  -> user_task::create_thread (user_task_create.cpp:57-107)
       -> Process::find_empty_thread
       -> 校验 root/entry/stack
       -> Process::allocate_thread_stack
            -> pmm_alloc_page
            -> sv39_map_page
            -> UserMemory.pages[page_count++]
       -> TaskTable::allocate(TASK_KIND_USER, ..., existing_process)
            -> task.proc = process
            -> task.state = TASK_READY
       -> 初始化 trap_frame
       -> Process::set_tid(slot, thread_id)
```

资源寿命：

| 资源 | 所有者 | 失败后的处理 |
|---|---|---|
| Task 槽 | TaskTable | 任务槽分配失败时释放刚分配的栈 |
| Process | 既有进程槽 | 不新建 Bind |
| ThreadExitRecord | `Process::thread_exit_` 固定 4 槽 | `set_tid` 失败直接 PANIC |
| 用户栈物理页/页表 | Process 的 `UserAddressSpace` 记录 | `allocate_thread_stack` 在 map 失败时归还页并回收空中间表 |
| Bind/FD 表 | 既有 Bind | 新线程直接共享 |

当前缺口：

- 线程没有 `BindHandle`，只通过 `task.proc->binding()` 找共享资源。
- 任务槽没有“Process 槽 0/额外线程槽”的本地归属；全局任务槽被同进程线程和其他进程共用。
- `find_empty_thread()` 的结果、TaskTable 分配结果、`set_tid()` 之间存在三段状态更新；`set_tid` 失败被当作内部不变量 PANIC，而不是可回滚错误。[S][I]
- 该路径新增任务后，`has_other_live_task()` 会全局扫描同一 `Process*`；当前最多 5 个任务，因此实现可接受，但不是 B64 的本地任务表模型。[S]

### 3.3 退出、waittid 和 waitpid

退出路径：

```text
U ecall EXIT 或 U fault
  -> sched_on_exit / sched_on_user_fault
  -> finish_user_task (sched.cpp:632-662)
  -> user_task::finish (user_task_exit.cpp:51-137)
       -> current.state = TASK_DEAD
       -> has_other_live_task?
            是：释放当前线程栈，写 ThreadExitRecord，返回
            否：reaper/孤儿处理，record_exit，
                release_process_resources
                  -> close_files
                  -> release_address_space
  -> abandon_mutex / wake_mutex_waiters
  -> 扫描 waiting_tid 并置 READY
  -> sched_reschedule(frame)
  -> g_pending_recycle_slot = exited_slot
  -> 下一次 trap: sched_recycle_pending_task()
       -> TaskTable::recycle_dead_slot()
```

waittid：

```text
SYSCALL_WAITTID 26
  -> sched_waittid (sched.cpp:562-597)
       -> current user
       -> Process::thread_exit_record(tid)
       -> 构造 TaskExitResult
       -> user_copy_to
       -> 成功后清空 ThreadExitRecord
```

阻塞 waittid：

```text
SYSCALL_WAITTID_BLOCKING 27
  -> sched_waittid
       -2 => current->waiting_tid = tid; state = BLOCKED
             sepc -= 4
             sched_reschedule
```

waitpid：

```text
SYSCALL_WAITPID 11
  -> task_peek_exit (sched.cpp:348-365)
       -> TaskTable::peek_child_exit
  -> user_copy_to
  -> task_reap(match_id) (sched.cpp:368-385)
       -> TaskTable::find_exited_child
       -> Process::reset()
```

关键顺序和真实语义：

- 任务槽不是退出时立刻释放，而是先换走旧帧，下一次 trap 才回收 `g_pending_recycle_slot`；旧内核栈/现场在切走后才能安全复用。[S]
- 非最后线程退出先释放线程私有用户栈并保留退出记录；只有最后一个活线程才关闭 FD、释放地址空间并记录 Process 退出信息。[S]
- `waitpid` 先写回用户结果，再 `reap` Process 记录；写回失败时进程资源仍保留，允许重试。[S]
- `waittid` 写回结果成功后才清空记录；写回失败时记录保留。[S]
- 这三处是本项目里最容易被“简化掉”但绝不能提前删的语义。[S]

### 3.4 改一个字段为什么会牵动很多文件

以 `Process` 或 `task` 字段为例：

```text
task.state / task.proc / task.task_id
  -> sched.cpp 的 ready/block/current 选择
  -> task_table.cpp 的查找、回收、成员扫描
  -> user_task_exit.cpp 的退出判断
  -> user_task_create.cpp 的线程创建
  -> syscall_dispatch.cpp 的分派条件和测试夹具

Process.bind_ / binding()
  -> sched.cpp 的当前用户查找
  -> file_syscall.cpp 的所有 FD 操作
  -> user_task_create.cpp 的 fork/create
  -> user_task_exit.cpp 的资源释放
  -> test/process_files、console_fd、task_table fixtures
```

根因不是函数多，而是：

| 重复状态/关系 | 位置 |
|---|---|
| 当前执行槽 | `sched.cpp:current_task` 与 `TaskTable.high_water_` |
| 任务身份 | `task.task_id` 与 `Process.pid`（生产路径当前常同值） |
| Bind 关联 | `Process.bind_`、`TaskTable.binds_`、`Bind.files` 三处 |
| 退出状态 | `task.state`、`Process.exit_info_`、`ThreadExitRecord.info` |
| 用户栈 | `task.user_stack_base` 与 `UserMemory.pages` |
| 活动根 | `Process.user_space_.root`、`task.proc->root()`、sched 的 `g_kernel_root` |
| 等待关系 | task 的 `waiting_tid`、`waiting_for_mutex`、`sleep_ticks`、TaskTable 全局扫描 |

只改其中一个字段而不改接口，必然让多个模块通过结构体直接同步状态。B64 的 BindHandle/本地任务表是在把这些重复关系收回 owner。

---

## 4. 删减、合并和搬迁清单

| 位置 | 当前职责与真实调用者 | 建议动作 | 收益与风险 | 验证方法 |
|---|---|---|---|---|
| `include/process/spawn.hpp:10` `configure_builtin_spawn` | 只有声明；`rg` 未找到定义或调用，`nm build/kernel.elf` 也没有该符号 | 删除该声明；若 `spawn.hpp` 随后无其他用途，整文件删除 | 去掉无效公共接口；风险接近零 | `rg configure_builtin_spawn`、`make -j4`、`nm` |
| `include/task/private/task_table.hpp:39,41` `find_slot`、`slot_of` | 生产无调用者，只有 `test/test_task_table.cpp`、`test/task_factory.hpp` 使用 | 保留到测试夹具改写；之后移入测试观测接口或删除生产 API | 减少生产测试钩子；风险是测试需要新的观察入口 | `make test`、`test/test_task_table.cpp` |
| `include/task/private/task_table.hpp:28-29` `process_at` | 生产无调用者，测试/压力观测使用 | 同 `find_slot`：把观测能力移到 test fixture | 防止测试逻辑进入内核接口 | `make test`、`make test-stress` |
| `include/process/bind.hpp:13` `files` 公开字段 | 外部代码主要通过 `Process::binding()->...`，没有找到直接 `.files` 调用；内部转发使用 | 改为 private，只暴露 `file(fd)`、`open/close/dup` 等窄接口 | 防止 FD 表布局泄漏；风险是测试和 fs 调用要迁移到接口 | 文件/管道/console FD 回归 |
| `kernel/process/bind.cpp:5-54` 转发函数 | 被 `file_syscall.cpp`、create/exit、测试使用 | 保留一个有语义的操作接口；把纯 `fs::*` 转发改为 Bind 内部实现或直接资源调用 | 减少多层跳转；风险是调用方需要逐个迁移 | `make test`、`test-process`、B58 |
| `kernel/task/task_table.cpp:85-133` 父子/退出扫描 | 真实调用者是 `user_task_exit.cpp` 和 `sched.cpp` | 把进程父子/退出记录扫描移到 Process/Parent 模块；TaskTable 只管理执行槽 | 让 TaskTable 不再承担进程树业务；风险是顺序/收养语义 | 进程回归、孤儿/等待用例 |
| `TaskTable::has_other_live_task` (`task_table.cpp:218-229`) | 真实调用者：exec 三处、user_task_exit 一处；全局扫描 | 由 Bind 的本地任务表提供成员查询；先保留全局扫描作为兼容实现 | 去掉每次退出/exec 的全局扫描；风险是任务表迁移期间双状态 | B55/B56/B57、exec 多线程拒绝 |
| `sched.cpp:445-488` 三个 exec wrapper | 每个都重复当前用户校验和 `has_other_live_task` | 合并成一个 `exec_current(source...)`，把路径/参数解析留给 `user_task::exec_*` | 少重复检查和三个相似入口；风险是 ABI 保留，必须保留旧调度符号 | syscall 10/13/19/20、shell |
| `sched.cpp:547-619` create_thread/waittid | 当前在调度器中处理线程业务和等待重试 | 移到线程管理/等待模块；保留调度 API `block_current/reschedule` | 缩小 sched；风险是 `sepc -= 4` 时序 | B55/B56/B57、thread/waittid QEMU |
| `sched.cpp:621-730` sleep/mutex/退出通知 | 调度器直接扫描全任务表并改等待字段 | 移到 `sched_sync.cpp`；调度器只提供 block/wake/schedule | 明确等待 owner；风险是唤醒顺序和锁释放 | B57、stress |
| `sched.cpp:348-385` peek/reap | 查询/写回/重置 Process 在调度器中 | 移到 `sched_wait.cpp` 或进程退出模块 | 缩小调度核心；风险是写回失败保留顺序 | 进程回归、waitpid |
| `kernel/task/syscall_dispatch.cpp:184-221` `handle_process_file` | 当前所有 FD syscall 都先取 `Process*` | B64 第一步替换为从当前执行项取 `BindHandle`；完成迁移后删除该模板 | 去掉 Process 条件跳转；风险是所有文件 syscall | B58、FD/pipe/exec 回归 |
| `kernel/fs/file_syscall.cpp:22-28,52-61,108-130,155-163` 及 `FileDescriptorTable` 内部检查 | FD/容量/root/服务 check 在 syscall、Bind、FD 表三层重复 | 保留信任边界检查，删除调用者能明确依赖的重复检查；建立一次 `Bind` 操作契约 | 少分支；风险是错误码/拒绝顺序变化 | 文件 syscall 宿主、进程回归、B58 |
| `kernel/fs/file_syscall.cpp:215-268` `fs_syscall_read_file` | syscall 14 + `user_read_file` 实际使用；旧式按路径读，无 FD/Bind | 作为 ABI 保留到明确迁移；不要因“看起来像重复 read”删除 | 避免破坏旧用户接口；风险是长期并存两套读语义 | `user_read_file` 测试、B20/B58 |
| `kernel/task/user/user_task_create.cpp:57-107` `create_thread` | 当前真实线程创建入口 | 改由 Bind 本地任务表分配成员槽；保留失败回滚 | 让槽 0/额外线程关系显式；风险是地址空间/栈寿命 | B55 线程 QEMU、stress |
| `kernel/task/user/user_task_exit.cpp:51-137` `finish` | 真实退出/资源释放入口 | 拆出“线程记录提交”“进程资源回收”“退出通知”三个 helper；保留现有顺序 | 让最后一个线程规则显式；风险是提前释放 FD/地址空间 | B55、孤儿、waitpid |
| `kernel/boot/main.cpp:7-20` `Test` 类和启动 `D1` | 启动时构造演示对象并打印；实际参与串口输出 | 不属于生产调度；移到 boot/test probe 或删除，先确认日志消费者 | 去启动噪音/全局构造；风险是验证脚本依赖 `D1` 前缀 | QEMU 回归所有启动日志 |
| `test/verify_syscall_write.py:5,168,363,370` | 覆盖 `kernel/loader/user_entry.S` 但入口准备仍读 `kernel/boot/main.c` | 把 `main.c` 适配改为 `kernel/boot/main.cpp` 或删除该失效场景 | 修复已有测试失效；不影响产品 | `python3 -m py_compile`，再实际运行脚本 |
| `kernel/fs/#builtin_fs.cpp#`、`.auth_backup_20261113.json`、`.idea/`、`test/net_queue_fixed.c`、`user/net_queue.h` | 编辑器备份/IDE/敏感文件/其他实验临时文件 | 留在工作树但不要纳入 TinyOS 构建或提交；由作者决定清理 | 防止误提交；无代码影响 | `git status`、构建清单排除检查 |
| `test/task_factory.hpp:20-58`、`test/user_stress/observer.inc` | 测试直接观察 `TaskTable` 内部槽和 `Process*` | B64 后改观察 Bind 本地任务表和稳定 handle | 测试能验证新模型，而不是固化旧布局 | host/process/stress |

### 4.1 真正可以优先删的

1. `configure_builtin_spawn` 声明：无定义、无调用、无符号。[S]
2. `test/verify_syscall_write.py` 的 `kernel/boot/main.c` 旧路径：已知失效，属于测试代码迁移残留。[S]
3. 不入构建的临时/备份文件不应进入任何提交。[S]
4. `TaskTable::find_slot`、`slot_of`、`process_at` 若没有测试观察需求，可从生产 API 删除；目前仍有测试使用者，所以**不能直接删**，先改测试 fixture。[S]

### 4.2 看起来像转发，但实际有语义、不能盲删的

- `Bind::open_file/close_file/duplicate_file/open_pipe` 目前虽是转发，但它们把“进程资源关系”和文件服务分开；迁移期间应保留为 Bind 的窄接口，而不是直接让调用者拿 `files` 字段。
- `handle_process_file` 当前固定了“文件 syscall 是当前用户 Process 的操作”这一授权边界；迁移到 Bind 时不能只删模板，必须保留当前用户校验和用户页表校验。
- `fs_syscall_read_file` 不是死代码，syscall 14 和 `user_read_file` 仍用。
- `sched_current_user_root` 不是单纯 getter：它借由 current user task 校验返回活动根，供用户复制使用。
- `Process::resources_empty` 同时检查 Bind FD 表和地址空间，不是只检查一个数组；B64 后如果 Bind 有 EventPool，必须重新定义它。
- `FileDescriptorTable::duplicate_to` 先 `retain(source)` 再替换目标并释放旧目标，保证失败不破坏目标表。
- `UserMemory::release` 先解映射、flush、释放物理页、回收中间表；物理页指针逐个清空，允许部分失败后重试，不能合并成一次无状态清理。
- `task::user_stack_base`、`TaskTable` pending recycle、`sepc += 4/-= 4` 都是现场/时序语义，不是冗余字段。

---

## 5. B64 后迁移方案评估

### 5.1 目标与当前实现差异

**文档目标**：

```text
执行项 -> BindHandle -> Bind -> {Process identity, 本地任务表, FD 表, AddressSpace, 受限操作入口}
执行项 -> 自己的 ResourceSlot
Process 与 Bind 生命周期绑定
任务表槽 0 = 主执行项，后续槽 = 额外真实线程
调度器只管理可运行执行状态和切换
```

**当前实现**：

```text
Task -> Process -> Bind* -> FileDescriptorTable
TaskTable 同槽持有 task/Process/Bind
Process.bind_ 裸指针
Task.proc 裸指针
Bind.files 公开字段
无 EventPool
```

结论：B64 文档的方向能直接消除第 3.4 节的重复关系，但当前实现尚未开始完成第一阶段；不能把 `Bind` 当作已经实现的对象模型。[S]

### 5.2 分步收益、成本和破坏点

| 步骤 | 收益 | 成本/风险 | 需要保留的行为 | 建议 |
|---|---|---|---|---|
| 1. 同步 read 走 BindHandle | 去掉 `Process` 对 FD 访问的中间角色；文件操作接收 Bind/文件表/页表；为后续所有文件 syscall 建立句柄契约 | 需要稳定 Bind 槽或已解析 handle；exec 后地址空间指针更新；borrow 生命周期到 read 返回；测试夹具仍用 Process/Bind 旧接口 | `user_copy_to` 成功后 commit；失败保留可重试；console/pipe 的 would-block | 先加兼容入口，不改 ABI；B58/FD 回归 |
| 2. 建立进程内任务表 | 槽 0/额外线程显式；`has_other_live_task` 由本地成员表回答，不再扫描全局 | 全局调度器仍需要可运行集合；任务槽稳定地址；当前 `TaskTable` 的 process/exit 查询和测试断言依赖全局槽 | 任务槽换栈后才回收；waitpid 退出记录晚于执行槽回收 | 先让本地表存现有执行槽引用，保留全局任务槽；再加 ready queue |
| 3. 从 sched 抽等待/睡眠/mutex | sched 回到调度状态机；等待者只操作自己关系 | 阻塞/唤醒需要公开窄 API；`sepc -= 4` 时序、退出唤醒的扫描顺序容易变 | B55 写回失败重试、B56 按 TID 唤醒、B57 锁释放/持锁退出 | 抽出后先保持全局扫描实现，再逐步替换 |
| 4. Bind 随进程资源退出 | 进程退出和 Bind 失效同边界；进程槽复用不会留下旧资源关系 | 最后线程退出、父进程 waitpid、退出记录、任务槽 pending recycle 的时序；不能提前释放父进程仍需读的退出信息 | 关闭 FD 后才释放地址空间；waitpid 仍能收退出记录；旧 handle 失效 | 先记录资源释放，再释放 Bind；Process 退出记录独立于 Bind |
| 5. EventPool | 热路径缓存已解析操作/回调；为异步事件提供统一槽 | 回调失效、取消、资源变化、槽复用、进程退出；同步 read 直接调用可能比一层函数指针更快 | close/dup2/exec/exit 后旧入口拒绝；异步请求完成前不能释放资源 | 先用真实 `read` 计数/测量，不先写空框架 |
| 6. 线程迁入新进程 | 支持长期迁移实验；线程成为新表槽 0 | 地址空间、用户栈、PC、TID、FD、waittid 等待者、旧进程最后线程、失败回滚；成本最高 | A2 失败仍在 A；B 准备好才发布；A2 用 B 的根继续；旧 A 最后线程规则 | 最后独立做，首版限制共享地址空间或内核线程 |

### 5.3 exec 专项

当前实现：

- `exec_impl` 在 `user_task_exec.cpp:314-334` 先切内核根、释放旧地址空间、`Process::adopt(candidate)`、写新 frame、切新根、清 mutex。
- 当前 `Bind` 只保存 FD 表，地址空间仍在 `Process`；所以当前 exec 保留 Bind 的指针自然仍然有效。
- B64 目标让 `Bind` 关联 AddressSpace；如果 Bind 缓存 `UserAddressSpace*` 或 root，exec **必须更新或重新绑定**，否则旧指针失效。这是 B64 计划必须写清的具体破坏点。[S]
- 当前 `sched_exec_current/path/path_args` 都在执行前拒绝同进程其他活任务（`sched.cpp:450-454,464-468,480-484`）。本地任务表迁移后这条限制必须保留，或改成明确的“多线程 exec 规则”；不能因为成员查询变成本地表就忘了。

### 5.4 最后一个线程退出和 waitpid

当前既有顺序：

```text
最后线程退出
  -> Process::record_exit
  -> close files
  -> release address space
  -> sched_reschedule
  -> 下一次 trap 回收 task 槽
  -> waitpid 从 Process 记录读 exit_info
  -> Process::reset
```

B64 后建议改成：

```text
最后线程退出
  -> 记录 exit_info（与 Bind 分离的 Process 退出记录）
  -> 关闭 Bind 关系中的 FD
  -> 释放地址空间
  -> 通知等待者
  -> 撤销 Bind/本地任务表
  -> 切走旧帧
  -> 下一次 trap 回收执行槽
  -> waitpid 只读取 Process 退出记录并 reset Process 身份
```

风险：如果 `Bind` 就是 Process 模板/所有关系，撤销后父进程仍可能需要退出记录；因此 **退出记录不能存在 Bind 内**，必须是独立退出记录。当前 `Process::exit_info_` 已经满足这一点，迁移时应保留这个分离。

### 5.5 线程迁移的代价

文档中的迁移是：A 的槽 1 -> B 的槽 0，使用 B 的页表、Bind、FD 表，从保存现场继续。真正代价不在指针改成 handle，而在：

- 用户栈/PC 是否属于 B 的地址空间；
- 旧的 `Task.user_stack_base` 与 `UserMemory.pages` 是否仍有效；
- TID/waittid 的等待者如何从旧进程收尾；
- FD 继承是否复制引用；
- A2 是 A 最后执行项时 A 的退出记录何时生成；
- B 准备失败如何回滚，A2 仍能在 A 继续。

首版最安全的限制是：**目标 B 共享 A 的地址空间，或迁移仅用于内核线程**。否则不能只换 BindHandle。[S][I]

---

## 6. EventPool 专项复核

### 6.1 当前不存在 EventPool 实现

`rg` 只找到文档、VirtIO 的 `used_event/available_event` 字段，没有内核 `EventPool` 类型、事件槽、登记或分发代码。当前 B64 目标是“先实现 UART RX IRQ”，但 UART 仍只有轮询。

### 6.2 以同步 read 对比

当前直接路径的关键间接/查找：

```text
Task -> Process
Process -> Bind*
Bind::find_open_file
FileDescriptorTable::get(fd)
OpenFile::can_read
OpenFile::read_current
user_copy_to
OpenFile::commit_read
```

在 `-O0` 默认构建中，`handle_process_file` 的模板实例、`Bind::find_open_file`、`FileDescriptorTable::get` 都不会跨翻译单元内联；在更高优化级别编译器可能内联部分静态调用。

如果 EventPool 在 Bind 中缓存“read 操作入口”：

```text
Task -> BindHandle
Bind 查 event slot
function pointer call
read handler still needs FD table lookup / current FD state
```

它可能省掉 `Process` 和 `Bind` 字段导航，但增加：

- event slot 查找；
- 一次函数指针间接调用（当前 syscall 分发表已经有一次）；
- close/dup2/exec 后的失效更新；
- EventPool 槽复用和 generation 校验。

因此：**当前同步 read 没有足够证据证明 EventPool 更快；未测量前应标为推断**。[I]

### 6.3 什么时候值得登记

| 条件 | 建议 |
|---|---|
| 同一资源、同一操作被高频调用，入口稳定 | 可缓存 handler；同时仍按 FD 表验证 |
| 设备等待/异步完成，需要跨执行上下文稍后执行 | EventPool 是合适的待处理请求容器 |
| open/close/dup2/exec 频繁改变资源关系 | 只缓存操作函数，不缓存裸 `OpenFile*`；或每次就地失效 |
| 一次同步调用本来就只走 3-5 次分支 | 直接调用更简单，EventPool 可能多一层 |

### 6.4 事件/回调必须定义的语义

1. **事件类型**：同步操作入口缓存 vs 延迟请求；不能混用同一个 slot 而不写状态机。
2. **上下文寿命**：事件保存 Bind/资源 handle，不保存无保证的裸指针；句柄至少有 generation。
3. **资源变化**：open/close/dup2/exec/退出时更新或失效。
4. **取消**：排队后解绑/退出时是否取消；运行中事件的资源借用何时结束。
5. **槽复用**：释放时清零 callback/context/generation；旧事件不能调用新对象。
6. **失败**：池满、回调返回失败、回调后资源已释放；必须显式状态，不靠 `void*` 默认。
7. **并发**：同 Bind 多线程提交/取事件时的锁或关中断范围。
8. **测量**：至少记录直接路径和 event 路径的调用次数/指令或 cycle；当前无测量证据。

如果没有异步路径，建议只定义 `Bind` 的窄操作接口，不现在实现 EventPool；否则会增加一个无法用行为验收的中间层。

---

## 7. 固定容量、动态资源和未来扩容

| 当前限制 | 位置 | 问题类型 | 不能靠 kmalloc 单独解决 |
|---|---|---|---|
| 每用户地址空间 16 页 | `user_memory.h:9-21` | 用户页记录/VMA | 需要每进程页记录动态容器、页表映射和 `brk/mmap` |
| 用户线程 4 条记录 | `process.hpp:22,72` | 进程内成员 | 需要本地任务表和退出记录动态/池 |
| 任务/Process/Bind 各 5 | `task_table.hpp:10,48-50` | 内核对象数量 | 需要独立对象池/句柄和调度器 ready queue |
| FD 8、OpenFile 40、pipe 4 | FD/OpenFile | 资源关系/对象池 | 需要资源池和稳定的 fd/引用寿命 |
| inode 单 `data_sector`、写入最多 512 | `disk_inode.hpp:51-54`、`disk_file.cpp` | 文件大小/磁盘分配 | 需要多 extent/间接块和磁盘块分配 |
| 单套 disk cache/layout/io | `file_service.cpp:15-20` | 挂载数量 | 需要 MountTable 和每 mount 资源句柄 |
| exec argv 4 项/每项 64 字节 | `user_task_exec.cpp:35-48` | 用户参数/栈 | 需要用户栈布局/参数容量策略 |
| shell 行 128、token 9 | `user/shell/shell.h:8-12` | 用户 buffer | 用户 heap 或受控 VMA |
| kernel heap 单页 | `mm/heap` | 内核元数据 | 需要多 arena/页映射/大块分配 |

建议顺序：先做用户页记录/任务表需要的“动态元数据”与内核堆；文件大小单独做磁盘 extent；MountTable 单独做资源注册；不要把这些都塞进一个 `kmalloc` 改造。

---

## 8. 建议的重构顺序

### 阶段 A：冻结行为、建立 BindHandle 访问（先新增，后删旧路径）

1. 定义 `BindTag`、`BindHandle`/`BindId`，决定稳定槽或已解析指针方案。
2. 在 `Bind` 中暴露最小操作接口：`file(fd)`、文件操作、地址空间借用；暂不改变 `Process::binding()`。
3. 把 `handle_read_fd` 改为从当前执行项取 `BindHandle`，调用新的 `fs::read`；旧 `handle_process_file` 保留为临时适配。
4. 验证 `read` 的成功、用户写回失败不消费、console/pipe would-block、dup2 共享偏移。

**这一步解决的问题**：先证明 BindHandle 的授权、借用和失败语义，不是一次性改完所有文件 syscall。
**可退掉的旧路径**：目前还没有；只有新入口稳定后，下一步才退 `handle_process_file`/`Process::binding()` 的 READ 分支。

### 阶段 B：扩到文件 syscall 和本地任务表

1. OPEN/CLOSE/WRITE/PIPE/READ_DISK_DIR/DUP2 都接收 Bind 所需资源。
2. 添加进程内任务表槽 0/额外槽；先存现有全局执行槽引用，不改调度算法。
3. `has_other_live_task` 改为查本地成员表；保留全局表作为兼容。
4. 测试：文件入口宿主、B58、线程创建/退出、exec 多线程拒绝。

**这一步解决的问题**：把“同进程线程共享关系”变成显式成员表，而不是全局 `Process*` 扫描。
**这一步可删**：完成调用者迁移后删除 `handle_process_file`、`TaskTable::binds_`、`Process::bind_`/`bind_to` 的旧路径；在此之前不要删。

### 阶段 C：抽出 sched 业务

1. `sched_context.cpp`：当前用户判断、root、SIE/SPP 校验。
2. `sched_wait.cpp`：peek/reap/waittid/waitpid 结果写回。
3. `sched_sync.cpp`：sleep、mutex、等待唤醒。
4. `user_task_*`：fork/exec/create_thread/exit 业务和薄 trap adapter。
5. `sched.cpp` 只剩 idle、ready、current、reschedule、timer/yield、start。

**验收**：B55 写回失败重试、B56 按 TID 唤醒、B57 锁、孤儿、任务槽 deferred recycle。
**保留语义**：`sepc += 4` 在 syscall 入口，`sepc -= 4` 在阻塞重试；任务槽必须换栈后回收；退出结果晚于执行槽回收。

### 阶段 D：Bind 生命周期和 exec

1. 最后线程退出时，先记录 Process exit_info，再关闭 FD、释放地址空间、撤销 Bind/本地任务表。
2. waitpid 只读取独立 Process 退出记录，`Process::reset` 不依赖 Bind 仍活。
3. exec 更新 Bind 关联的 AddressSpace/root，或明确 Bind 不缓存 root，只持有 `Process` 身份/地址空间对象。
4. 验证普通退出、故障退出、延后 waitpid、创建失败、复用槽后旧 handle 失效。

### 阶段 E：真实操作驱动 EventPool

1. 先选 B64 UART RX IRQ 或者异步设备完成路径。
2. 用实际路径比较直接调用和 event 的查找/调用次数。
3. 再决定 EventPool 是事件队列还是操作入口缓存；同时定义失效、取消、退出、槽复用。
4. 没有测量前不要为了“看起来更快”实现空 EventPool。

### 阶段 F：线程迁移

单独实验。先定地址空间共享/复制、TID、waittid、FD 继承、旧进程最后线程和失败回滚；首版限制共享地址空间或内核线程。

---

## 9. 实际覆盖范围和未核实项

### 9.1 已覆盖

- 启动：`entry.S`、`boot/main.cpp`、`boot_stages.cpp`、`kernel_vm.c`、trap 入口和 `trap.c`。
- 调度/进程：`sched.cpp` 全部 777 行主要函数、`task.cpp`、`task_table.cpp`、`Process`、`Bind`、`user_task_create/exec/exit`、`syscall_dispatch`。
- 内存：PMM、Sv39 核心 API、用户地址空间、用户访问、ELF/映像装载、heap/BuddyArena、地址/页范围模板。
- FS/storage：FD 表、OpenFilePool、内置文件、console FD、pipe、VirtIO、块缓存、超级块、inode、目录、数据位图、磁盘文件。
- 用户态：runtime syscall 汇编、user API、shell、worker/matvec、glib。
- 构建/测试：Makefile、`mk/*.mk`、模块 mk、CMake、process/stress/rollback/syscall verify 脚本的路径和入口。
- 文档：`AGENTS.md`、`AGENT.MD`、`CODE_STYLE.md`、`MEMORY.MD`、`OBJECT_MODEL_MIGRATION.md`、`BATCH64_UART_RX_IRQ.md`、迁移记录和主要批次文档索引。

### 9.2 未完整核实

- `experiments/rcore-learning/` 和 `experiments/x86-boot/` 是独立实验工程，未按 TinyOS 主构建逐行审查；只确认它们不是默认 TinyOS 内核构建目标。
- `test/test_vm.cpp` 990 行、`test/console_fd/main.cpp` 647 行、部分大型测试文件的每个分支没有逐行重读；本报告主要核对其入口、路径和关键失败语义。
- `tools/architecture/` 的分析器/导出脚本没有执行，不作为 TinyOS 运行时证据。
- 没有执行 B64 UART RX 中断、真实线程迁移、动态用户 heap、文件增长或多 Mount 实验，因为当前代码没有实现这些能力。
- 没有执行 clean、提交、推送；没有运行新的 QEMU 专项（报告中的 QEMU/stress 是当前工作树此前已有实际运行）。
- `test/verify_syscall_write.py` 当前会读取旧 `kernel/boot/main.c`，本报告只记录未修，不声称该脚本通过。
- `make test-matrix` 等文档中的历史命令不代表当前 Makefile 都有相同目标；以当前 `Makefile` 和 `test/CMakeLists.txt` 为准。

---

## 10. 结论

当前 TinyOS 的行为验收基础是可信的：宿主 183 条 PASS、27 项进程回归、已有 QEMU/stress 证据均支持“功能可用”。但结构上，`sched.cpp`、`Process`、`Bind`、`TaskTable` 仍共享过多状态：

```text
重复状态 -> 字段改动跨模块
全局扫描 -> 模块职责扩散
裸指针关系 -> 生命周期不显式
```

最正确的下一步不是马上把整个内核重写，而是：

```text
先同步 read 的 BindHandle
再建立进程内任务表和 ready 集合
再抽 sched 的业务规则
再释放 Bind/处理 exec
最后用真实异步路径验证 EventPool
```

每一步都必须能指出退掉的旧路径、保留的失败/时序语义和实际回归证据。EventPool、动态 heap、文件增长和多 Mount 都是后续独立能力，不应在 Bind 边界尚未稳定时先铺框架。
