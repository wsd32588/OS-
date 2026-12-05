# TinyOS 架构与函数索引

更新：2026-11-24

本文是 TinyOS 的**导航文档**，解决三个问题：

1. 这个项目现在由哪些部分组成；
2. 一个功能从入口到实现要经过哪些函数；
3. 遇到某类问题时应该先看哪里。

> 本文不替代批次验收文档。
> 设计细节、固定 P0、故障注入和验收证据以各 `BATCH*.md` 为准；接口冲突时以源码和对应批次文档为准。
>
> 下一版进程、线程与资源关系见 [对象模型与迁移路线](OBJECT_MODEL_MIGRATION.md)。

---

## 1. 一页速览

TinyOS 是一个面向学习的 RV64 小内核：

```text
QEMU virt
OpenSBI 交接
S-mode 内核 + U-mode 用户程序
Sv39 分页，4 KiB 页
单 hart
固定任务表、固定 FD 表、固定打开对象池
内置只读文件系统 + 只读磁盘文件系统
用户态 shell、fork/exec/wait、FD/dup2/重定向
VirtIO MMIO 块设备 + 单槽块缓存
```

### 支持矩阵

| 项 | 当前状态 |
| --- | --- |
| 机器 | `qemu-system-riscv64 -machine virt` |
| 内存 | 128 MiB |
| 特权级 | S-mode 内核，U-mode 用户程序 |
| 分页 | Sv39，4 KiB 页 |
| hart | 单 hart |
| 控制台 | `kdbg` / `user` 两种模式 |
| 文件来源 | 内置镜像文件、只读磁盘文件 |
| 磁盘模式 | `DISK_FS=1`，只读，单层根目录，单扇区文件 |
| 块设备探针 | `BLOCK_PROBE=1`，B35 图案探针 |
| 测试 | 宿主 CMake/CTest、QEMU 回归、进程回归 |

### 当前限制

```text
无 SMP
无网络
无用户堆 / mmap
无多块文件
无目录树 / 多级路径
磁盘只读
单槽块缓存
暂无管道、线程、同步原语
暂无自举 C/C++ 编译器
```

---

## 2. 目录结构

| 路径 | 职责 |
| --- | --- |
| `kernel/boot/` | 启动入口、PMM/页表初始化、用户程序准备、启动任务 |
| `kernel/arch/riscv/` | RISC-V 启动入口、内核链接脚本、trap、定时器、上下文切换、SBI 和 Sv39 页表 |
| `kernel/mm/` | PMM、Sv39、用户内存、用户地址空间、ELF 装载、用户拷贝 |
| `kernel/task/` | 调度器、任务表、timer、syscall 分发 |
| `kernel/process/` | Process、内置程序、spawn、FD 所有权 |
| `kernel/fs/` | 内置文件系统、OpenFile、FD 表、文件服务、文件 syscall |
| `kernel/console/` | 控制台设备、输入队列、用户控制台服务 |
| `kernel/drivers/` | UART 和 VirtIO block 驱动 |
| `kernel/storage/` | block cache、superblock、inode、目录、bitmap、磁盘文件 |
| `kernel/loader/` | 用户 ELF 镜像、用户入口、用户 ELF 解析 |
| `include/` | 公共/内部接口头文件 |
| `user/` | 用户态 shell、worker、syscall 汇编、用户链接脚本 |
| `test/` | 宿主单元/集成测试、QEMU/进程回归脚本 |
| `docs_from_riscv/tinyos/` | 批次索引、路线、批次文档、虚拟机文档 |
| `docs_from_riscv/rcore/` | rCore 学习总结 |
| `experiments/` | 独立实验，不参与正式内核构建 |

---

## 3. 构建配置

### 3.1 Make 变量

| 变量 | 取值 | 作用 |
| --- | --- | --- |
| `KERNEL_TRACE` | `0/1` | 内核 syscall/调度跟踪 |
| `CONSOLE_MODE` | `kdbg/user` | 控制台归属 |
| `BLOCK_PROBE` | `0/1` | B35 块设备启动探针 |
| `DISK_FS` | `0/1` | 只读磁盘文件系统 |
| `QEMU_DISK_IMAGE` | 路径 | `make qemu` 是否挂载只读 raw 镜像 |
| `TASK_STRESS_ROUNDS` | 整数 | `test-stress` 轮数 |
| `TEST_BUILD_DIR` | 路径 | 宿主 CMake 构建目录 |

### 3.2 生成宏

`build/generated/kernel_config.h` 由 Makefile 生成：

```c
#define TINYOS_KERNEL_TRACE 0
#define TINYOS_CONSOLE_USER_IO 0/1
#define TINYOS_BLOCK_PROBE 0/1
#define TINYOS_DISK_FS 0/1
```

### 3.3 模式关系

```text
BLOCK_PROBE=1 和 DISK_FS=1 互斥：
    两者都会初始化同一个 VirtIO 块设备，同时开启是配置错误。

DISK_FS=1，QEMU_DISK_IMAGE 为空：
    内核启用磁盘文件服务，但 QEMU 没有盘；
    运行期由挂载失败路径处理。

DISK_FS=0，QEMU_DISK_IMAGE 有路径：
    QEMU 挂盘，但内核仍使用内置文件系统；
    盘不会被当前内核使用。

默认：
    DISK_FS=0、BLOCK_PROBE=0、CONSOLE_MODE=kdbg
    使用内置文件系统。
```

### 3.4 常用目标

| 命令 | 作用 |
| --- | --- |
| `make` / `make all` | 构建 `build/kernel.elf` |
| `make user` | 构建 `build/user/` 下的 demo、worker、matvec 镜像 |
| `make qemu` | 启动 QEMU；可选 `QEMU_DISK_IMAGE` |
| `make debug` | QEMU gdbstub，端口 `127.0.0.1:2600` |
| `make test` | 宿主 CMake/CTest 测试 |
| `make test-process` | 进程生命周期 QEMU 回归 |
| `make test-stress` | 任务表压力测试 |
| `make clean` | 清理内核/用户构建产物和测试构建 |

### 3.5 示例

```bash
# 默认内置文件系统
make -j4 BLOCK_PROBE=0 DISK_FS=0 CONSOLE_MODE=user
make qemu

# 挂只读磁盘
make -j4 BLOCK_PROBE=0 DISK_FS=1 CONSOLE_MODE=user
make qemu DISK_FS=1 CONSOLE_MODE=user \
    QEMU_DISK_IMAGE='/tmp/b48-fixture/disk.raw'

# 宿主测试
make test CTEST='ctest --verbose'
```

---

## 4. 启动链

### 4.1 入口顺序

```text
kernel/arch/riscv/entry.S
  -> cpp_runtime_init / BSS 清空 / OpenSBI 参数保存
    -> kernel_main()
      -> boot_console()
      -> boot_init_pmm()
      -> boot_init_kernel_vm()
      -> boot_enable_paging()
      -> 选择启动路径
           BLOCK_PROBE=1 -> boot_probe_block_read()
           DISK_FS=1     -> boot_mount_disk()
           默认          -> 只准备内置文件系统
      -> boot_start_user()
      -> boot_start_scheduler()
```

### 4.2 关键函数

| 函数 | 实现 | 作用 |
| --- | --- | --- |
| `kernel_main` | `kernel/boot/main.cpp` | 内核 C/C++ 入口，按序调用启动阶段 |
| `boot_console` | `kernel/boot/private/boot_stages.cpp` | UART/控制台早期初始化 |
| `boot_init_pmm` | 同上 | 从设备树确定可用物理内存并初始化 PMM |
| `boot_init_kernel_vm` | 同上 | 建立内核根页表与恒等映射 |
| `boot_enable_paging` | 同上 | 写 `satp`，激活 Sv39 |
| `boot_probe_block_read` | 同上 | B35 图案镜像探针 |
| `boot_mount_disk` | 同上 | 初始化 VirtIO、读超级块、配置只读磁盘服务 |
| `boot_start_user` | 同上 | 内置 FS、控制台、内置 ELF、调度器、启动任务 |
| `boot_start_scheduler` | 同上 | timer 初始化后进入调度循环 |

### 4.3 启动期对象寿命

- `boot_mount_disk()` 内的 `BlockCache` 和 `SuperblockLayout` 必须是 `static`：
  - 所有磁盘 `OpenFile` 都借用它们的指针；
  - 它们必须活到所有磁盘 FD 关闭之后。
- 读取超级块用的 `unsigned char superblock[512]` 可以是局部变量：
  - `decode_superblock()` 只把布局字段复制到 `layout`；
  - 解码完成后不再引用原始 512 字节。
- 内置文件 `BuiltinFile` 的 `path/bytes` 只保存 span：
  - 底层镜像字节必须由静态存储长期提供。

---

## 5. 运行时模块关系

```text
用户程序 user/shell/main.c, user/worker/main.c, user/matvec/main.c
  -> user/runtime/user_api.h / user/runtime/syscall.S
    -> ecall
      -> kernel/arch/riscv/trap_entry.S
        -> trap_handler()
          -> syscall_handle()
            -> sched_on_yield/exit/sleep/timer
            -> sched_fork_current / exec_path_args
            -> fs::syscall_open_file / read / close / write_fd / dup2
            -> process_spawn_builtin / syscall_reap / syscall_waitpid
```

简化依赖方向：

```text
user
  -> syscall / trap
    -> task/sched
      -> process
        -> mm (地址空间、用户拷贝)
        -> fs (FD、文件服务)
          -> builtin_fs
          -> storage
            -> block_cache
              -> virtio_block
        -> console
```

规则：

- `fs` 不应反向依赖 `task` 的具体调度器细节；
- `mm` 不依赖 `fs`；
- `drivers` 不依赖 `fs`；
- 启动探针只放在 `kernel/boot/`，不要污染通用模块；
- 用户 ABI 通过 `include/task/syscall.h` 固定编号。

---

## 6. 核心对象与生命周期

### 6.1 Task / TaskTable / Process

| 对象 | 位置 | 关键点 |
| --- | --- | --- |
| `task` | `include/task/private/task.hpp` | 内核/用户任务元数据，保存上下文、状态、ID、`Process*` |
| `TaskTable` | `include/task/private/task_table.hpp` | 固定 5 槽；执行槽分配、回收、ID 查找，以及按 PID 查询和收养进程记录 |
| `Process` | `include/process/process.hpp` | 用户地址空间、FD 表、退出信息、父 ID |

任务状态：

```text
TASK_UNUSED / TASK_READY / TASK_RUNNING / TASK_DEAD / TASK_BLOCKED
```

### 6.2 UserAddressSpace / UserMemory

| 对象 | 位置 | 关键点 |
| --- | --- | --- |
| `UserAddressSpace` | `include/mm/user_address_space/user_address_space.h` | 拥有私有根页表，借用内核根 |
| `UserMemory` | `include/mm/user_address_space/user_memory.h` | 最多 16 个用户页；代码、栈、数据页记录 |
| `UserElfLayout` / `UserMemoryLayout` | `include/loader/user_elf.h`、`include/loader/user_loader.h` | ELF 段来源与目标 VA 布局 |

生命周期规则：

- `UserAddressSpace.root` 由用户地址空间拥有；
- `kernel_root` 只是借用；
- `UserMemory.release()` 释放用户页和页表；
- 用户指针不得直接解引用，必须经 `user_copy_from/to` 或页表校验。

### 6.3 OpenFile / FD

| 对象 | 位置 | 关键点 |
| --- | --- | --- |
| `OpenFileKind` | `include/fs/open_file.hpp` | `None / Builtin / Console / Disk` |
| `OpenFile` | 同上 | 文件种类、访问权限、偏移、引用计数、磁盘字段 |
| `OpenFilePool` | 同上 | 固定 40 槽；`acquire*` / `retain` / `release` |
| `FileDescriptorTable` | `include/fs/file_descriptor_table.hpp` | 每进程固定 8 个 FD |
| `Process` | `include/process/process.hpp` | 拥有 FD 表和用户地址空间 |

FD 语义：

```text
fork     -> 子进程继承 FD，共享 OpenFile 引用和偏移
exec     -> FD 表原样保留
exit     -> 关闭所有 FD
dup2     -> 目标 FD 指向同一 OpenFile，引用计数 +1
close    -> 引用计数 -1，归零时释放池槽
```

路径分派：

```text
/dev/console  -> Console OpenFile
/disk/<name>  -> 磁盘根目录查找 -> inode -> Disk OpenFile
其他路径      -> 内置文件系统 lookup
```

### 6.4 Console

| 对象 | 位置 | 关键点 |
| --- | --- | --- |
| `InputQueue` | `include/console/input_queue.hpp` | 固定 256 字节环形队列 |
| `ConsoleDevice` | `include/console/console_device.hpp` | 持有队列和硬件收发回调 |
| `ConsoleService` | `include/services/console.hpp` | 全局控制台配置、用户 IO、read/write/commit |

`ConsoleInputMode`：

```text
KernelDebugger -> kdbg 独占控制台
UserProcesses  -> 用户 shell/程序通过 FD 使用控制台
```

### 6.5 BlockCache / 磁盘服务

| 对象 | 位置 | 关键点 |
| --- | --- | --- |
| `BlockCacheIO` | `include/storage/block_cache.hpp` | read/write 函数指针 |
| `BlockCache` | 同上 | 单槽写回缓存，512 字节完整扇区 |
| `SuperblockLayout` | `include/storage/superblock.hpp` | 磁盘区间：inode bitmap/table、data bitmap、data |
| `DiskFile` | `include/fs/open_file.hpp` | 借用的 `BlockCache*`、`SuperblockLayout*`、inode、大小 |

规则：

```text
BlockCache 必须长期存活
SuperblockLayout 必须长期存活
读写必须是完整 512 字节扇区
换槽时可能 flush 旧脏槽
当前无并发保护，只适合单 hart 串行访问
```

---

## 7. Syscall ABI

### 7.1 寄存器约定

```text
a7  = syscall number
a0-a4 = 参数
a0  = 返回值
ecall 的 sepc 在 syscall_handle 中 +4
```

### 7.2 系统调用表

| 编号 | 名称 | 参数 | 返回/语义 |
| ---: | --- | --- | --- |
| 1 | `PUTCHAR` | `a0=char` | 0 |
| 2 | `YIELD` | 无 | 调度后返回 |
| 3 | `EXIT` | `a0=status` | 不返回 |
| 4 | `SLEEP` | `a0=ticks` | 调度后返回 |
| 5 | `WRITE` | `a0=用户指针, a1=len` | 写入 UART，返回字节数或 -1 |
| 6 | `GET_TIME` | `a0=uint64_t*` | 0 或 -1 |
| 7 | `REAP` | `a0=id, a1=TaskExitResult*` | 1 成功回收，0 尚未退出，-1 错误 |
| 8 | `SPAWN` | `a0=argument` | 新任务 ID 或 -1（旧 DEMO 镜像） |
| 9 | `FORK` | 无 | 子进程 ID 或 -1 |
| 10 | `EXEC` | `a0=argument` | 成功不返回，失败 -1（旧 DEMO 镜像） |
| 11 | `WAITPID` | `a0=id, a1=TaskExitResult*` | 匹配 ID，或 `-2=WOULD_BLOCK`，或 -1 |
| 12 | `SPAWN_PROGRAM` | `a0=program_id, a1=argument` | 新任务 ID 或 -1 |
| 13 | `EXEC_PROGRAM` | `a0=program_id, a1=argument` | 成功不返回，失败 -1 |
| 14 | `READ_FILE` | `a0=path, a1=path_len, a2=offset, a3=dest, a4=len` | 读取内置文件，返回字节数/0/-1 |
| 15 | `OPEN` | `a0=path, a1=path_len` | FD 或 -1 |
| 16 | `READ` | `a0=fd, a1=dest, a2=len` | 字节数、0=EOF；控制台无数据返回 `-2`；失败 -1 |
| 17 | `CLOSE` | `a0=fd` | 0 或 -1 |
| 18 | `WRITE_FD` | `a0=fd, a1=src, a2=len` | 当前只支持 Console，返回字节数或 -1 |
| 19 | `EXEC_PATH` | `a0=path, a1=path_len, a2=argument` | 成功不返回，失败 -1 |
| 20 | `EXEC_PATH_ARGS` | `a0=path, a1=path_len, a2=argv, a3=argc` | 成功不返回，失败 -1 |
| 21 | `DUP2` | `a0=source_fd, a1=target_fd` | 目标 FD 或 -1 |

### 7.3 错误约定

```text
-1  通用错误
-2  SYSCALL_ERR_WOULD_BLOCK（控制台暂时无输入）
```

内部 `storage::StorageErrorCode` 是 typed code；syscall 边界仍返回 `long`。
新增 syscall 时不要直接把内部 typed code 的 `.code()` 暴露给用户，必须显式映射。

---

## 8. 文件与存储

### 8.1 打开/读取链

```text
user_open(path, len)
  -> syscall_open_file
    -> Process::open_file
      -> fs::open_file
        -> /dev/console -> table.open_console
        -> /disk/<name> -> lookup_root_file -> read_disk_file_inode -> table.open_disk
        -> 其他路径 -> BuiltinFileSystem::lookup -> table.open

user_read(fd, dest, len)
  -> syscall_read
    -> Process::find_open_file
      -> OpenFile::read_current
        -> BuiltinFile::read_at / read_disk_file_at / console read
      -> user_copy_to
      -> OpenFile::commit_read
```

关键语义：

- `read_current` 只把数据放入内核缓冲区；
- 只有 `user_copy_to` 成功后，才 `commit_read(count)` 推进偏移；
- 复制失败时偏移不变；
- 失败时目标缓冲区尽量保持原样；
- 磁盘 EOF 返回 0；
- 控制台暂时无输入返回 `-2`。

### 8.2 教学磁盘布局

```text
sector 0       : superblock
inode_bitmap   : 1 个扇区位图
inode_table    : 若干扇区，每 inode 32 字节，每扇区 16 条
data_bitmap    : 1 个扇区位图
data           : 文件/目录数据扇区
```

| 结构 | 大小/规则 |
| --- | --- |
| 扇区 | 512 字节 |
| superblock 字段 | 7 个小端 u32 + 保留区 |
| inode 记录 | 32 字节：kind/size/data_sector + 保留 |
| 目录项 | 32 字节：28 字节名字 + 4 字节 inode ID |
| 普通文件 | 当前最多 512 字节，单数据扇区 |
| 根目录 | inode 0，单层，最多 512 字节目录内容 |

---

## 9. 函数索引

> 路径均为相对于仓库根目录的路径。
> 先看头文件看接口，再看实现文件看行为。

### 9.1 启动与 Trap

| 函数/对象 | 头文件 | 实现 | 用途 |
| --- | --- | --- | --- |
| `kernel_main` | — | `kernel/boot/main.cpp` | 内核 C/C++ 入口 |
| `boot_console` | `kernel/boot/private/boot_private.h` | `kernel/boot/private/boot_stages.cpp` | 控制台早期初始化 |
| `boot_init_pmm` | 同上 | 同上 | PMM 初始化 |
| `boot_init_kernel_vm` | 同上 | 同上 | 内核根页表 |
| `boot_enable_paging` | 同上 | 同上 | 激活 Sv39 |
| `boot_probe_block_read` | 同上 | 同上 | B35 块设备探针 |
| `boot_mount_disk` | 同上 | 同上 | 只读磁盘挂载 |
| `boot_start_user` | 同上 | 同上 | 内置 FS、用户程序、调度器准备 |
| `boot_start_scheduler` | 同上 | 同上 | 进入调度 |
| `trap_init` | `include/arch/riscv/trap.h` | `kernel/arch/riscv/trap.c` | trap 初始化 |
| `trap_handler` | 同上 | 同上 | S/U trap 分发 |
| `syscall_handle` | `include/task/syscall.h` | `kernel/task/syscall_dispatch.cpp` | 按 `a7` 查调用表并返回应恢复的现场 |

### 9.2 MM

| 函数/对象 | 头文件 | 实现 |
| --- | --- | --- |
| `pmm_init` | `include/mm/physical/pmm.h` | `kernel/mm/physical/pmm.cpp` |
| `pmm_alloc_page` / `pmm_free_page` / `pmm_available_pages` | 同上 | 同上 |
| `sv39_create_page_table` | `include/arch/riscv/vm.h` | `kernel/arch/riscv/vm.cpp` |
| `sv39_map_page` / `sv39_unmap_page` / `sv39_query_page` | 同上 | 同上 |
| `sv39_reclaim_empty_tables` | 同上 | 同上 |
| `user_copy_from` / `user_copy_to` | `include/mm/user_address_space/user_access.h` | `kernel/mm/user_address_space/user_access.cpp` |
| `copy_readable_user` / `copy_writable_user` | `include/mm/user_address_space/user_access.hpp` | 同上 |
| `user_address_space_create` / `clone` / `release` | `include/mm/user_address_space/user_address_space.h` | `kernel/mm/user_address_space/user_address_space.cpp` |
| `user_memory_load_elf` / `load_user_elf` | `include/loader/user_loader.h` / `.hpp` | `kernel/loader/user_loader.cpp` |
| `user_memory_release` / `user_memory_find_page` | `include/mm/user_address_space/user_memory.h` | `kernel/mm/user_address_space/user_memory.cpp` |

### 9.3 任务、调度、进程

| 函数/对象 | 头文件 | 实现 |
| --- | --- | --- |
| `sched_init` / `scheduler_start` | `include/task/sched.h` | `kernel/task/sched.cpp` |
| `task_create` / `task_create_user` | 同上 | 同上 |
| `sched_on_timer` / `yield` / `exit` / `user_fault` / `sleep` | 同上 | 同上 |
| `sched_fork_current` | 同上 | 同上 |
| `sched_exec_current` / `sched_exec_path` / `sched_exec_path_args` | 同上 | 同上 |
| `task_peek_exit` / `task_reap` / `task_exit` | 同上 | 同上 |
| `sched_open_file` / `read_file` / `close_file` / `write_file` / `duplicate_file` | 同上 | 同上 |
| `TaskTable::allocate` / `recycle_dead_slot` | `include/task/private/task_table.hpp` | `kernel/task/task_table.cpp` |
| `Process::open_file` / `find_open_file` / `close_file` / `duplicate_file` | `include/process/process.hpp` | `kernel/process/process.cpp` |
| `user_task::create` / `fork` / `exec` / `finish` | `include/task/private/user_task.hpp` | `kernel/task/user/user_task_*.cpp` |
| `configure_builtin_programs` / `prepare_builtin_user_space` | `include/process/builtin_program.hpp` | `kernel/process/builtin_program.cpp` |
| `process_spawn_builtin` | `include/process/spawn.h` | `kernel/process/spawn.cpp` |

### 9.4 文件与 FD

| 函数/对象 | 头文件 | 实现 |
| --- | --- | --- |
| `configure_file_service` / `file_service_ready` | `include/fs/file_service.hpp` | `kernel/fs/file_service.cpp` |
| `lookup_file` | 同上 | 同上 |
| `open_file` / `close_file` / `close_all_files` | 同上 | 同上 |
| `inherit_files` / `prepare_standard_streams` / `duplicate_file` | 同上 | 同上 |
| `configure_disk_file_service` | 同上 | 同上 |
| `syscall_open_file` / `syscall_read` / `syscall_close` | `include/fs/file_syscall.hpp` | `kernel/fs/file_syscall.cpp` |
| `syscall_write_fd` / `syscall_dup2` | 同上 | 同上 |
| `fs_syscall_read_file` | `include/fs/file_syscall.h` | 同上 |
| `BuiltinFile::read_at` | `include/fs/builtin_fs.hpp` | `kernel/fs/builtin_fs.cpp` |
| `BuiltinFileSystem::init` / `lookup` | 同上 | 同上 |
| `OpenFile::read_current` / `commit_read` / `write` | `include/fs/open_file.hpp` | `kernel/fs/open_file.cpp` |
| `OpenFilePool::acquire*` / `retain` / `release` | 同上 | 同上 |
| `FileDescriptorTable::open` / `open_disk` / `open_console` / `duplicate_to` | `include/fs/file_descriptor_table.hpp` | `kernel/fs/file_descriptor_table.cpp` |

### 9.5 Console / Driver

| 函数/对象 | 头文件 | 实现 |
| --- | --- | --- |
| `uart_putchar` / `uart_puts` / `uart_put_hex` / `uart_try_getchar` | `include/drivers/uart.h` | `kernel/drivers/uart.c` |
| `virtio_block_init` / `read` / `write` | `include/drivers/virtio_block.hpp` | `kernel/drivers/virtio_block.cpp` |
| `configure_console` | `include/services/console.hpp` | `kernel/console/console_service.cpp` |
| `console_user_io_enabled` / `console_ready` | 同上 | 同上 |
| `poll_console_input` / `read_console_current` / `commit_console_read` / `write_console` | 同上 | 同上 |
| `ConsoleDevice::configure` / `poll_input` / `read_current` / `commit_read` / `write` | `include/console/console_device.hpp` | `kernel/console/console_device.cpp` |
| `InputQueue::try_push` / `read_current` / `commit_read` | `include/console/input_queue.hpp` | `kernel/console/input_queue.cpp` |
| `cat_file` / `hex_file` | `include/debug/file_view.hpp` | `kernel/debug/file_view.cpp` |

### 9.6 Storage

| 函数/对象 | 头文件 | 实现 |
| --- | --- | --- |
| `BlockCache::read` / `write` / `flush` | `include/storage/block_cache.hpp` | `kernel/storage/block_cache.cpp` |
| `decode_superblock` | `include/storage/superblock.hpp` | `kernel/storage/superblock.cpp` |
| `allocate_data_bit` / `free_data_bit` / `allocate_inode_bit` | `include/storage/data_bitmap.hpp` | `kernel/storage/data_bitmap.cpp` |
| `locate_disk_inode` / `decode_disk_inode` / `decode_disk_directory_inode` | `include/storage/disk_inode.hpp` | `kernel/storage/disk_inode.cpp` |
| `read_disk_file_inode` | `include/storage/disk_file.hpp` | `kernel/storage/disk_file.cpp` |
| `read_disk_file_at` | 同上 | 同上 |
| `initialize_empty_file_inode` / `write_empty_disk_file` | 同上 | 同上 |
| `lookup_root_file` / `create_empty_root_file` | `include/storage/disk_directory.hpp` | `kernel/storage/disk_directory.cpp` |

### 9.7 用户 API

| 函数 | 头文件 | syscall |
| --- | --- | --- |
| `user_write` | `user/runtime/user_api.h` | `WRITE` |
| `user_putchar` | 同上 | `PUTCHAR` |
| `user_yield` / `user_sleep` / `user_get_time` | 同上 | `YIELD/SLEEP/GET_TIME` |
| `user_reap` / `user_waitpid` | 同上 | `REAP/WAITPID` |
| `user_spawn` / `user_spawn_program` | 同上 | `SPAWN/SPAWN_PROGRAM` |
| `user_fork` / `user_exec` / `user_exec_program` | 同上 | `FORK/EXEC/EXEC_PROGRAM` |
| `user_read_file` | 同上 | `READ_FILE`（内置文件，显式 offset） |
| `user_open` / `user_read` / `user_close` | 同上 | `OPEN/READ/CLOSE` |
| `user_write_fd` / `user_dup2` | 同上 | `WRITE_FD/DUP2` |
| `user_exec_path` / `user_exec_path_args` | 同上 | `EXEC_PATH/EXEC_PATH_ARGS` |
| `user_exit` | 同上 | `EXIT` |

---

## 10. 常见症状 → 先看哪里

| 症状 | 优先检查 |
| --- | --- |
| 启动卡住/无输出 | `kernel/arch/riscv/entry.S`、`kernel/boot/main.cpp`、`boot_stages.cpp` |
| 页表/地址翻译异常 | `kernel/arch/riscv/vm.cpp`、`include/arch/riscv/vm.h`、`kernel/arch/riscv/vm_arch.c` |
| 用户 page fault | `kernel/arch/riscv/trap.c`、`kernel/mm/user_address_space/user_access.cpp`、`user_address_space.cpp` |
| syscall 不返回/原地循环 | `kernel/arch/riscv/trap_entry.S`、`kernel/task/syscall_dispatch.cpp` 的 `sepc += 4` |
| fork/exec/wait 异常 | `kernel/task/sched.cpp`、`kernel/task/user/user_task_*.cpp`、`kernel/process/process.cpp` |
| open/read/close 异常 | `kernel/fs/file_syscall.cpp`、`file_service.cpp`、`open_file.cpp` |
| shell 重定向异常 | `user/shell/execute.c` 的 fork/重定向/exec 分支、`kernel/fs/file_syscall.cpp` |
| 磁盘挂载失败 | `boot_mount_disk()`、`drivers/virtio_block.cpp`、`storage/block_cache.cpp`、`superblock.cpp` |
| 磁盘读文件异常 | `storage/disk_directory.cpp`、`disk_inode.cpp`、`disk_file.cpp`、`block_cache.cpp` |
| QEMU 挂盘但内核不识别 | `Makefile` 的 `DISK_FS/QEMU_DISK_IMAGE`、`build/generated/kernel_config.h`、启动日志 `[disk]` |
| 宿主测试失败 | 先看对应 `test/test_*.cpp`，再看批次文档的 P0 表 |
| 进程回归失败 | `test/verify_process_regression.py` 和对应 BATCH 文档 |

---

## 11. 扩展指南

### 添加一个 syscall

1. 在 `include/task/syscall.h` 增加编号和 `SYSCALL_*` 常量。
2. 在 `kernel/task/syscall_dispatch.cpp` 的表中注册处理函数。有更大的编号时一并扩展表范围。
3. 处理函数从 `a0..a4` 取参数，调用对应子系统。普通调用把结果写入 `a0`，可能调度的调用返回应恢复的现场，成功 `exec` 保留新现场。
4. 在 `user/runtime/syscall.S` 和 `user/runtime/user_api.h` 增加用户包装。
5. 加宿主测试，必要时加 QEMU 用户探针。
6. 更新 `docs_from_riscv/tinyos/README.md` 和对应批次文档。

### 添加文件类型

1. 扩展 `OpenFileKind`；
2. 在 `OpenFilePool` 增加 acquire 路径；
3. 在 `OpenFile::read_current` / `commit_read` / `write` 增加分支；
4. 在 `fs::open_file` 增加路径分派；
5. 加 FD 生命周期测试：fork/exec/dup2/close。

### 添加驱动

1. 在 `include/drivers/` 定义最小接口；
2. 在 `kernel/drivers/` 实现初始化和 I/O；
3. 通过 `ConsoleIo`/`BlockCacheIO` 等回调接入上层；
4. 启动初始化放 `boot_stages.cpp` 或对应配置分支；
5. 加宿主 fake + QEMU trace 验证。

### 添加磁盘结构

1. 解析函数做成纯逻辑，输入 `span`，输出结构体；
2. 不在解析函数里直接做 MMIO；
3. I/O 通过 `BlockCache`；
4. 失败时保持输出参数和调用方目标不变；
5. 补非法长度、非法范围、保留字段、读失败测试。

### 新增 BATCH 文档

每个 BATCH 至少包含：

```text
目标
接口
修改点
固定 P0
失败语义
QEMU/宿主证据
三道理解题 + 答案
已知限制和下一批入口
```

---

## 12. 工程约定

### C / C++ 边界

- `.h` C 头继续用 `int`/`long`/显式错误常量；
- C++ 内部可以使用 `err::ErrorCode<Tag>`；
- 不要从 C 文件 include C++ 模板；
- syscall 边界保持负数 `long`，内部错误码显式映射。

### 错误码

```text
0   成功
-1  通用错误
-2  WOULD_BLOCK（syscall 控制台）
storage 内部使用 StorageErrorCode
```

后续迁移方向：

```text
storage -> fs -> task/mm -> drivers
C ABI 不变
```

### 内存与对象

- 内核不使用异常/RTTI；
- 固定池优先于动态分配；
- 静态对象用于跨 FD/跨启动阶段的生命周期；
- 用户指针必须经过 `user_copy_from/to`；
- 所有失败路径要明确目标缓冲区、偏移、引用计数和资源是否改变。

---

## 13. 相关文档

- [TinyOS 批次索引](README.md)
- [TinyOS 改造路线](../TINYOS_EVOLUTION.md)
- [代码审查 TODO](../../CODE_REVIEW_TODO.md)
- [VirtIO 1.2 中文索引](VIRTIO_1_2_CN_INDEX.md)
- [文件系统入门](FILESYSTEM_PRIMER.md)
- [rCore 章节总结](../rcore/README.md)
- [QEMU 测试与回归说明](../../test/README.md)

---

## 14. 维护规则

1. **接口变了就更新本文。**
2. 本文只记录“入口、职责、生命周期、边界”，不复制实现细节。
3. 批次文档负责验收，本文负责导航。
4. 如果本文与源码冲突，以源码和对应 BATCH 文档为准。
5. 新增模块时，至少更新：
   - 第 2 节目录结构；
   - 第 5 节依赖图；
   - 第 9 节函数索引；
   - 第 10 节症状定位。
