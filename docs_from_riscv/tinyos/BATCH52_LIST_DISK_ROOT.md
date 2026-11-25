# BATCH52 用 `ls /disk` 列出磁盘根目录

2026-11-26 整理为存储选做。B51 已能执行 `/disk/app`，第六章主线已收尾。本批让用户先看到盘上有什么，再决定打开或执行哪个文件。B51 镜像上的正式 shell 应有以下输出。

```text
tinyos> ls /disk
hello-old
hello
app
bad
tinyos> /disk/app disk-ok
Hello from TinyOS on disk
[worker] arg: disk-ok
tinyos>
```

本批只枚举已挂载的单层磁盘根目录，复用 B42 的目录格式。子目录、目录 FD 和按名字排序留给各自的批次。

## 1. 一次列目录请求

1. [user/main.c](../../user/main.c) 的 `main` 在 U 态认出 `ls /disk`，从下标 0 开始调用 `user_read_disk_dir(index, name)`。`index` 是第几条目录项。shell 每得到一个合法名字就打印一行，然后把下标加一。
2. [user/syscall.S](../../user/syscall.S) 的 `user_read_disk_dir` 用 `a0` 传下标、`a1` 传用户缓冲区地址、`a7` 传系统调用号 23。在 S 态，[kernel/task/syscall.c](../../kernel/task/syscall.c) 的 `syscall_handle` 取当前调用者页表，把下标和地址交给 [kernel/fs/file_syscall.cpp](../../kernel/fs/file_syscall.cpp) 的 `fs_syscall_read_disk_dir`。这个入口先把名字读到内核数组，拿到一条后用 `user_copy_to` 写回 shell 的缓冲区。
3. [kernel/fs/file_service.cpp](../../kernel/fs/file_service.cpp) 的 `tinyos::fs::read_disk_root_entry` 取已挂载设备的缓存和布局，交给 [kernel/storage/disk_directory.cpp](../../kernel/storage/disk_directory.cpp) 的 `tinyos::storage::read_root_directory_entry`。第一次枚举时，存储层从扇区 2 解码根 inode 0，得到长度 128 和目录数据扇区 7。下标 0 对应扇区 7 里的前 32 字节，交付 `hello-old`。下标 2 对应偏移 64，交付 `app`。下标 4 已到末尾，返回 0。

目录项已经保存文件名和目标 inode 编号。列目录只校验这条记录的名字与编号范围。`bad` 的目录项合法，所以也会列出来。执行它时，B51 的装载路径才会读取文件内容并拒绝截断的 ELF。

## 2. 实现任务

### 按下标读取一条目录项

在 [include/storage/disk_directory.hpp](../../include/storage/disk_directory.hpp) 声明，在对应 `.cpp` 实现。

```cpp
int read_root_directory_entry(
    BlockCache& cache, const SuperblockLayout& layout,
    std::uint64_t index, std::span<char> out_name
) noexcept;
```

`out_name` 容量至少 28 字节。返回 `1` 时写入完整的 28 字节 NUL 填充名字字段。返回 `0` 表示已到末尾，返回 `-1` 表示容量不足、I/O 失败或读到损坏的元数据。`0` 和 `-1` 都保留调用者输出。流程如下。

1. 沿用 `lookup_root_file` 已有的根 inode 定位、整扇区读取和 `decode_disk_directory_inode`。这段读取可以在同文件共用。用 `root.size_bytes / kDiskDirectoryEntrySize` 得到有效条数，先比较 `index >= count`，再乘 32 算偏移。空根合法，拿到根 inode 后直接返回 0。
2. 读取目录数据扇区，只截取当前下标对应的 32 字节。有效范围内的记录连续，空名字属于损坏。复用查找已有的名字校验和编号解码，保留 `lookup_root_file` 只在命中名字后检查目标编号的行为。编号通过 `locate_disk_inode` 检查范围，到这里不必读目标 inode 扇区。
3. 两项检查都成功后才复制 28 字节的名字字段。下一个下标由 shell 决定。缓存只保留一个扇区，每个请求重新取得目录记录就足够。

### 让 shell 调用枚举

- 在 [include/fs/file_service.hpp](../../include/fs/file_service.hpp) 声明 `tinyos::fs::read_disk_root_entry(index, out_name)`。实现检查磁盘是否已挂载，并用同一缓存和布局调用存储层。无盘返回 `-1`。
- 在 [include/task/syscall.h](../../include/task/syscall.h) 增加 `SYSCALL_READ_DISK_DIR`（23）和固定的 `SYSCALL_DISK_DIR_NAME_BYTES`（28）。参考已有 `SYSCALL_READ_FILE` 的 C/C++ 边界，在 [include/fs/file_syscall.h](../../include/fs/file_syscall.h) 声明 `fs_syscall_read_disk_dir(root, index, destination_address)` 并在 `.cpp` 实现。在 `syscall_handle` 增加 23 号分支，用 `sched_current_user_root()` 取根页表，调用入口并将结果写回 `frame->a0`。入口只有在存储返回 `1` 时才调用 `user_copy_to()`，复制失败统一返回 `-1`。`user_copy_to()` 按页复制，跨页后半段失败时前半段可能已写入，此时调用者应丢弃输出并可用同一下标重试。
- 在 [user/user_api.h](../../user/user_api.h) 增加 `long user_read_disk_dir(uint64_t index, char* name);`，约定 `name` 指向可写的 28 字节数组。在 `user/syscall.S` 加和 `user_read_file` 同样形式的 `ecall` 入口。
- 在 `user/main.c` 分词和重定向解析之后、`user_fork()` 之前处理内建 `ls`。只接受两项参数 `ls`、`/disk`，并要求 `target_path == NULL`。错误用法打印 `[shell] usage: ls /disk`。循环中遇到 `1` 就用现有 `write_line` 输出名字和换行，遇到 `0` 回提示符，遇到 `-1` 输出 `[shell] readdir failed` 后回提示符。`/disk/app` 等路径输入仍走原来的 fork/exec。

shell 数组的内容、目录项下标和 inode 编号分别表示**名字、目录中的位置、文件记录的身份**。ABI 只传输下标和名字，路径 `/disk` 在 shell 解析时就用完了。

## 3. 固定 P0 与验收镜像

协作者负责宿主探针与 QEMU 验收。P0 使用 [B51 镜像](BATCH51_EXEC_DISK_ELF.md#3-固定-p0-与验收镜像)。镜像有四条可见目录项。为验证枚举停在根 inode 声明的长度，在第五条目录项的物理位置写入一个诱饵 `ghost → 17`，保留原来的目录长度 128。用下面的命令生成副本。

```bash
# 第一个参数使用 B51 镜像生成步骤产出的 before.raw。
b52_fixture_dir=$(mktemp -d)
python3 - "$b51_fixture_dir/before.raw" "$b52_fixture_dir" <<'PY'
import struct
import sys
from pathlib import Path

image = bytearray(Path(sys.argv[1]).read_bytes())
out = Path(sys.argv[2])
sector_size = 512
root_size, root_sector = struct.unpack_from('<2I', image, 2 * sector_size + 4)
assert (root_size, root_sector) == (128, 7)
struct.pack_into('<28sI', image, root_sector * sector_size + root_size, b'ghost', 17)
(out / 'before.raw').write_bytes(image)
(out / 'disk.raw').write_bytes(image)
PY
make test
make qemu CONSOLE_MODE=user DISK_FS=1 QEMU_DISK_IMAGE="$b52_fixture_dir/disk.raw"
cmp "$b52_fixture_dir/before.raw" "$b52_fixture_dir/disk.raw"
make test-process
```

| 优先级与场景 | 通过条件 |
| --- | --- |
| P0 · 宿主读取、末尾与拒绝 | 下标 `0`、`2` 返回 `1`，写入 `hello-old`、`app` 的 28 字节名字字段。下标 `4` 和 `UINT64_MAX` 返回 `0`，只访问根 inode 所在扇区。把下标 `2` 的记录清零后请求该下标，返回 `-1`。末尾与失败都保持输出原值。 |
| P0 · 正式 QEMU shell | `ls /disk` 精确按盘上顺序打印四个名字，并回到提示符。列目录阶段只有元数据读取，挂载读 0，枚举读 2 和 7。随后 `/disk/app disk-ok` 成功运行，整图无写入且逐字节一致。 |
| P0 · 正式 QEMU 无盘 | `ls /disk` 打印 `[shell] readdir failed` 后返回提示符，`/bin/worker builtin-ok` 随后成功执行。 |
| P0 · 既有回归 | `make test` 与 `make test-process` 通过。 |
| P1 · 选做 | 用合法空根镜像确认下标 0 只读根 inode 并返回 0，或者用同一索引向不可写的用户地址发起调用，观察返回 `-1` 后重试成功。 |

镜像已生成于仓库 `.cache/batch52-fixture.qW4W7eph/`。已核对四条有效记录和范围外的 `ghost`，并在这张只读盘上用现有 B51 运行 `/disk/app disk-ok`，镜像逐字节一致。枚举 P0 待 B52 实现后运行。

## 4. 验收后的三道理解题

1. 第三次目录请求传入下标 2。它在扇区 7 选择哪个字节范围，里面的名字和 inode 编号分别是什么？
2. `ghost` 的磁盘记录有合法名字，为什么 `ls /disk` 不会显示它？这次读到末尾时会访问哪个扇区？
3. `ls /disk` 能列出 `bad`，紧接着执行 `/disk/bad` 会失败。两个操作各自读取和检查了什么？
