# BATCH47 通过用户 FD 读取磁盘文件

2026-11-24 完成实现、固定 P0 验收和三道理解题归档。

## 1. 同一个读接口走到磁盘

B46 已能在 S 态启动探针里写入并重启读回 `new`。用户态目前能用 `open/read/close` 读取
内置文件。本批把磁盘后端接进这套 FD 接口。用只读挂载的 B46 镜像打开 `/disk/new`，
第一次读 2 字节，第二次读 3 字节，第三次得到 EOF，最后关闭 FD。

1. U 态调用 `user_open`。S 态 [file_syscall.cpp](../../kernel/fs/file_syscall.cpp) 的
   `tinyos::fs::syscall_open_file` 把路径复制到内核，并沿原有 Process 接口交给文件服务。
   [file_service.cpp](../../kernel/fs/file_service.cpp) 的 `tinyos::fs::open_file` 取出
   `/disk/` 后面的名字，把 `new` 交给
   [disk_directory.cpp](../../kernel/storage/disk_directory.cpp) 的 `tinyos::storage::lookup_root_file`。
2. 名字对应 inode 1。文件服务确认这个 inode 是合法普通文件，得到长度 5，再为本次打开
   创建 `OpenFile`，把进程的一个 FD 槽指向它。文件位置从 0 开始。
3. U 态调用 `user_read`。[open_file.cpp](../../kernel/fs/open_file.cpp) 的
   `tinyos::fs::OpenFile::read_current` 把 inode 1 和当前位置交给
   [disk_file.cpp](../../kernel/storage/disk_file.cpp) 的 `tinyos::storage::read_disk_file_at`。
   文件 syscall 把读出的字节复制给用户，复制成功后调用 `OpenFile::commit_read`，
   推进实际交付的字节数。

两次独立打开同一个名字，各自从偏移 0 开始。通过 `dup2` 或继承得到的引用共享原先的打开对象，
也共享它的偏移。已有的引用和关闭逻辑适用于磁盘 FD。

## 2. 接口与作者实现任务

本批使用单个只读盘、单层根目录和 `/disk/<name>`。路径按 `span` 长度处理，传给
`lookup_root_file` 的是单个名字。旧的 `lookup_file` 仍提供内置文件给 `exec` 和
路径式 `READ_FILE`。原有 `/etc/about` 与 `/dev/console` 继续沿各自的分支打开。

### 读取 inode 元数据

在 [disk_file.hpp](../../include/storage/disk_file.hpp) 声明
`tinyos::storage::read_disk_file_inode`，参数为 `BlockCache&`、`const SuperblockLayout&`、
`std::uint32_t inode_id` 和 `DiskInode& out`，在头文件前置声明 `DiskInode`。把
`read_disk_file_at` 现有的定位、读表扇区、
切 32 字节记录及普通 inode 解码提取到这个函数，成功返回 0，失败返回 -1 且保留 `out`。
`read_disk_file_at` 复用它，保留原先的偏移、EOF、失败时目标不变等语义。B42 的按名查找
只验证编号可定位，`open` 在分配 FD 之前用这个助手确认目标记录有效。

### 存放打开对象

在 [open_file.hpp](../../include/fs/open_file.hpp) 增加 `OpenFileKind::Disk`，给打开对象
保存磁盘引用。可用下面的值类型，引入 `<cstddef>` 和 `<cstdint>`，在 `tinyos::storage`
命名空间前置声明 `BlockCache` 与 `SuperblockLayout`。

```cpp
struct DiskFile {
    storage::BlockCache* cache{};
    const storage::SuperblockLayout* layout{};
    std::uint32_t inode_id{};
    std::size_t size_bytes{};
};
```

1. `OpenFilePool::acquire_disk(const DiskFile&)` 复制这份小记录进池槽，设为只读、偏移 0、
   引用计数 1、种类 `Disk`。该槽的内置文件指针为空。最后一次 `release` 时清理磁盘字段，
   复用现有引用计数机制。
2. `OpenFile::read_current` 的 `Disk` 分支调用 B41。磁盘 FD 的 `commit_read` 用打开时
   记录的文件长度检查 `offset <= size_bytes` 和 `count <= size_bytes - offset`，
   然后推进偏移。盘在绑定期间只读，长度稳定。提交阶段只更新内存位置，磁盘 I/O 都在
   `read_current` 中发生。保留内置文件及控制台原有的读、写和提交行为。
3. 在 [file_descriptor_table.cpp](../../kernel/fs/file_descriptor_table.cpp) 为
   `tinyos::fs::FileDescriptorTable` 加 `open_disk(OpenFilePool&, const DiskFile&)`。
   找最小空 FD，成功取得池槽后才写入该 FD。找不到空 FD 或池槽时返回 -1。

### 接入文件服务

在 [file_service.hpp](../../include/fs/file_service.hpp) 加入一次性只读绑定，接受
`storage::BlockCache&` 和 `const storage::SuperblockLayout&`。服务借用这两个对象，
此后每个磁盘 FD 也借用同一个盘。调用方保证缓存的读回调有效、写回调为空。这两个对象在
内核运行期有效，布局保持不变。引导里的布局和缓存对象使用静态存储，宿主探针也要覆盖
所有已打开 FD 的寿命。

```cpp
int configure_disk_file_service(
    storage::BlockCache& cache, const storage::SuperblockLayout& layout
) noexcept;
```

在 `open_file` 中识别精确的 `/disk/` 前缀。没有绑定、名字非法或缺失、inode 无法解码、
设备读失败时返回 -1。取到已验证的编号和长度后才调用 `table.open_disk`。其他路径继续沿用
原有处理。用户复制失败时，由现有 `syscall_read` 返回 -1 并跳过偏移提交。磁盘 EOF 返回 0。
本批继续使用既有 syscall 号和参数，磁盘 FD 的 `write` 返回 -1。

### 构建与引导接线

协作者负责把 `kernel/storage` 的纯软件对象放到 Makefile 的通用对象列表，因为
`OpenFile` 和文件服务在两种构建里都会链接。VirtIO 驱动及 MMIO 映射仍走现有
`BLOCK_PROBE=1`。宿主 CMake 已链接这些存储对象。

本批的实际挂盘只在隔离 QEMU 探针里接线。S 态在启动用户任务前初始化 VirtIO、读超级块、
解码布局并配置磁盘绑定。正式的 B35 引导探针和默认启动沿用现有入口。U 态进
[trap_entry.S](../../kernel/arch/riscv/trap_entry.S) 后切到内核栈，S 态 syscall 仍用该进程的根页表。
[user_address_space.cpp](../../kernel/mm/user_address_space.cpp) 创建进程地址空间时借用了内核根的
第 0、2 项。VirtIO MMIO 和静态 DMA 缓冲区所在的 S 态恒等映射来自这两项，用户页权限沿用原配置。
验收时核实这两处映射可从 S 态访问，驱动的页表前置条件按这两处映射描述。

## 3. 固定 P0 与验收

协作者负责宿主测试和真实 U 态探针。使用 [B46 镜像生成脚本](BATCH46_WRITE_EMPTY_DISK_FILE.md#3-固定-p0-与验收镜像)
生成 `expected.raw`，作为已经完成首次写入的只读镜像。

| P0 场景 | 通过条件 |
| --- | --- |
| 宿主 · 读与提交 | 打开 `/disk/new` 后，向无效用户目标读 2 字节返回 -1，偏移仍为 0。改用合法目标读，依次得到 `54 00`、`4f 53 0a`、EOF，偏移依次为 2、5、5。关闭释放池槽。 |
| 宿主 · 拒绝 | 打开不存在的名字返回 -1，FD 表和池占用保持。对合法磁盘 FD 写入返回 -1，偏移保持，设备零写入。 |
| QEMU · U 态文件 FD | 用户程序依次 `open("/disk/new")`、`read` 两次、读到 EOF、`close`；确认二进制数据后打印通过标记。VirtIO trace 有读取超级块、目录项、inode 表和扇区 9 的请求，零写盘，退出后镜像逐字节一致。 |
| 既有回归 | `make test`、默认两种控制台启动、B35 原探针通过。 |

P1 可用两次独立打开加一次 `dup2` 验证独立偏移与共享偏移。

```bash
make -j4 BLOCK_PROBE=1 CONSOLE_MODE=user
make test
```

QEMU 探针沿用 [B42 挂盘参数](BATCH42_ROOT_DIRECTORY_LOOKUP.md#4-固定-p0-与验收镜像)，
使用隔离内核 ELF、`readonly=on` 和 `file="$b47_fixture_dir/disk.raw"`，保留 VirtIO trace。
挂盘前执行前两行，退出后执行最后一行。

```bash
b47_fixture_dir=$(mktemp -d)
cp "$b46_fixture_dir/expected.raw" "$b47_fixture_dir/disk.raw"
cmp "$b46_fixture_dir/expected.raw" "$b47_fixture_dir/disk.raw"
```

## 4. 验收后的三道理解题

1. 目录项给出编号 1。为什么在安装 FD 前，文件服务还要读一次这个编号对应的 inode？
2. 第一次读 2 字节时，磁盘读成功但用户目标不可写。下一次换成可写缓冲区，会从哪个偏移开始？
   在 syscall 的哪个位置更新偏移？
3. 两次独立打开 `/disk/new` 得到 A、B，再把 A 用 `dup2` 复制到 C。从 A 读两字节后，
   分别从 B、C 读一个字节，会得到哪两个字节？

## 5. 固定 P0 验收（2026-11-24）

作者实现磁盘打开对象、FD 分配、文件服务和挂盘草稿。协作者提取共用的 inode 读取，接入
通用链接列表，并在偏移提交里按 `size_bytes - offset_` 检查剩余长度。最后一次释放清理
磁盘字段。挂盘草稿移到隔离探针，工作区 B35 引导继续运行原探针。

- 宿主使用真实的 Process、用户页表和文件 syscall。向只读用户地址复制失败后，磁盘 FD
  的偏移仍为 0。随后合法读取返回 2、3、EOF，偏移为 2、5、5，精确读回
  `54 00 4f 53 0a`，目标尾部保持原样。关闭后池槽可复用。缺失路径、只读写入和超范围
  提交均被拒绝。两次独立打开和 `dup2` 验证了独立及共享的偏移。整张镜像不变。
- QEMU 的 U 态程序经 `open/read/close` 打开同一镜像，校验 2 字节、3 字节、EOF 和关闭
  后打印通过标记。VirtIO 实际读 `0 → 2 → 7 → 2 → 9 → 2 → 9 → 2`，提交、归还、
  消费各 8 次，八次完成长度均为 513。没有写请求，退出后整张镜像不变。
- `make test` 的 3 项 CTest、B35 原探针、无盘及 `kdbg`、`user` 启动均通过。

宿主证据见 `.cache/batch47-host.Rs39erJS/probe.log` 和 `make-test.log`。
QEMU 证据见 `.cache/batch47-qemu.TkVbBdIn/results.json` 和 `source-audit.json`。
引导挂盘和 U 态探针只在隔离副本中构建。

## 6. 三题原答与集中澄清（2026-11-24）

### 第 1 题 · 打开前验证 inode

> 保证存在且合法

正确。目录查找确认名字对应编号 1，且编号在 inode 表范围内。`open_file` 还要读取并解码
记录，确认它是合法的普通文件，然后把解码得到的长度存入打开对象，供偏移提交检查。

### 第 2 题 · 复制失败后的偏移

> offset从3开始， file_syscall/syscall_read的这里，
> `if (file->commit_read(static_cast<size_t>(count)) != 0) {`
> `        PANIC_KERNEL("read: committing copied bytes failed");`
> `    }`

找对了提交位置。第一次读时偏移为 0，数据读进了内核缓冲区，但 `user_copy_to` 失败，
`syscall_read` 直接返回 `-1`。下次仍从 0 开始。复制成功后才调用 `commit_read(count)`，
由它把偏移加上实际交付的字节数。若这次交付 2 字节，提交后偏移为 2。

### 第 3 题 · 两次独立打开和 dup2 共享

> B是offset0处的字节，C是0ffset3处的字节

B 有自己的打开对象，从偏移 0 读到 `0x54`，随后 B 的偏移为 1。A 和 C 共享打开对象。
A 读完偏移 0、1 的两个字节后，共享偏移为 2。C 从偏移 2 读到 `0x4f`，成功提交后
共享偏移才变成 3。
