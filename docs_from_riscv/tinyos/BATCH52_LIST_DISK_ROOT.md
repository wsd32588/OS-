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

## 0. `/disk/hello` 实际存在哪里

同样是 TinyOS shell 里用的路径，后面的字节可以有不同来源。

| TinyOS 里的路径 | 实际来源 |
| --- | --- |
| `/dev/console` | 控制台设备。键盘输入经 QEMU 串口进入 TinyOS 的输入队列，输出经串口回到终端。 |
| `/bin/worker` | WSL 构建产物 `user/build/worker.elf`，由 [user_entry.S](../../kernel/user/user_entry.S) 嵌入 `kernel.elf`。 |
| `/disk/hello`、`/disk/app` | 同一张磁盘镜像里的目录记录、inode 和内容。QEMU 把 WSL 上的一个 `disk.raw` 文件作为 VirtIO 磁盘交给 TinyOS，TinyOS 挂载后用 `/disk/` 找这张盘上的文件。 |

**inode 是文件系统里一条有编号的记录。** TinyOS 在这条记录里存对象类型、有效字节数和起始数据扇区。文件名存在目录项里，每条目录项把一个名字连到一个 inode 编号。目录自己也有 inode，它指向的数据是一张目录项表。

这次 B52 盘有 128 个扇区，每扇区 512 字节。扇区 0 的超级块描述布局，扇区 1 是 inode 位图，扇区 2–5 是 inode 表，扇区 6 是数据位图，扇区 7–127 存目录和文件内容。沿着 `hello` 只需看下面四处。

| 在镜像中的位置 | TinyOS 从这里得到什么 |
| --- | --- |
| 扇区 2，偏移 0 | 根目录 inode 0。有效长度 128 字节，目录项从扇区 7 开始。 |
| 扇区 7，偏移 32 | 第二条目录项 `hello → 17`。 |
| 扇区 3，偏移 32 | inode 17。它是普通文件，有效长度 13 字节，内容从扇区 8 开始。每条 inode 占 32 字节，所以编号 17 在 inode 表第二个扇区的第二格。 |
| 扇区 8，偏移 0 | `hello` 的前 13 字节就是它的全部内容。 |

### 在 WSL 和 TinyOS 各输入什么

从 WSL 启动。下面用的是本次验收保留的源码副本和原镜像。`CONSOLE_MODE=user` 启动用户 shell，`DISK_FS=1` 启用磁盘文件系统，`QEMU_DISK_IMAGE` 指定挂哪张盘。

```bash
make -C /home/asus/tinyos/.cache/batch52-qemu.l7qNQDQX/source qemu \
    CONSOLE_MODE=user DISK_FS=1 \
    QEMU_DISK_IMAGE=/home/asus/tinyos/.cache/batch52-qemu.l7qNQDQX/disk.raw
```

看见 `tinyos>` 后，在 TinyOS shell 输入这两行。

```text
ls /disk
/bin/worker --stdin < /disk/hello
```

第一行从目录项读名字，依次打印 `hello-old`、`hello`、`app`、`bad`。第二行由 shell 子进程把自己的 FD 0（标准输入）接到 `hello`。worker 从 FD 0 读，把原始字节写到仍接着控制台的 FD 1。镜像里的 `hello` 是二进制样本，终端里有几个字节看不见。在另一个 WSL 终端可以直接看镜像中字节，跳过 `8 × 512 = 4096` 字节后读 13 个。

```bash
od -An -tx1 -j 4096 -N 13 /home/asus/tinyos/.cache/batch52-qemu.l7qNQDQX/disk.raw
```

```text
00 01 02 03 04 05 06 7f 80 fe ff 2a 0a
```

生成镜像的 Python 在 WSL 运行。[B42 的生成段](BATCH42_ROOT_DIRECTORY_LOOKUP.md#4-固定-p0-与验收镜像) 把 `hello` 的目录项、inode 和字节分别写进 `.raw`。[B51 的生成段](BATCH51_EXEC_DISK_ELF.md#3-固定-p0-与验收镜像) 再加 `app` 和 `bad`。本页第 3 节的 Python 在末尾补了一条测试用的 `ghost`，根目录的有效长度仍是 128 字节。

自动验收用的是另一段 Python。它在 WSL 执行 `make qemu`，等串口出现 `tinyos>`，随后把 `ls /disk`、`ls`、`ls /diskette`、`ls /disk < /disk/hello` 和 `/disk/app disk-ok` 送进串口，并核对输出。正式验收额外启用了读写跟踪和 QEMU 控制通道，启动参数存于 `.cache/batch52-qemu.l7qNQDQX/results.json`。本节两条交互命令另经 QEMU 复验，串口记录在 `.cache/b52-hello-walkthrough.i4522hxV/serial.bin`，打开的镜像与原始副本逐字节一致。`.cache` 是本地验收产物目录。

## 1. 一次列目录请求

1. [user/main.c](../../user/main.c) 的 `main` 在 U 态认出 `ls /disk`，从下标 0 开始调用 `user_read_disk_dir(index, name)`。`index` 是第几条目录项。shell 每得到一个合法名字就打印一行，然后把下标加一。
2. [user/syscall.S](../../user/syscall.S) 的 `user_read_disk_dir` 用 `a0` 传下标、`a1` 传用户缓冲区地址、`a7` 传系统调用号 23。在 S 态，[kernel/task/syscall.c](../../kernel/task/syscall.c) 的 `syscall_handle` 经统一的文件系统调用入口转发。[kernel/fs/file_syscall.cpp](../../kernel/fs/file_syscall.cpp) 的 `tinyos::fs::dispatch_file_syscall` 从当前进程取页表，并把下标和地址交给 `fs_syscall_read_disk_dir`。这个入口先把名字读到内核数组，拿到一条后用 `user_copy_to` 写回 shell 的缓冲区。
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
- 在 [include/task/syscall.h](../../include/task/syscall.h) 增加 `SYSCALL_READ_DISK_DIR`（23）和固定的 `SYSCALL_DISK_DIR_NAME_BYTES`（28）。在 [include/fs/file_syscall.h](../../include/fs/file_syscall.h) 声明 `fs_syscall_read_disk_dir(root, index, destination_address)` 并在 `.cpp` 实现。23 号分支接到 `tinyos::fs::dispatch_file_syscall`，沿用调度层校验当前用户进程和 `syscall_handle` 写回 `frame->a0` 的流程。入口只有在存储返回 `1` 时才调用 `user_copy_to()`，复制失败统一返回 `-1`。`user_copy_to()` 按页复制，跨页后半段失败时前半段可能已写入，此时调用者应丢弃输出并可用同一下标重试。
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

镜像已生成于仓库 `.cache/batch52-fixture.qW4W7eph/`。已核对四条有效记录和范围外的 `ghost`，并在这张只读盘上用现有 B51 运行 `/disk/app disk-ok`，镜像逐字节一致。

2026-11-28 存储层宿主复验通过。下标 `0` 与 `2` 精确交付 28 字节名字字段，剩余缓冲区保留原值。下标 `4` 和 `UINT64_MAX` 只读根 inode 并返回 `0`。坏编号、缺 NUL、空目录项和目标过短返回 `-1`，保留输出。日志见 `.cache/batch52-storage.dgSo9Id9/host-probe.log`。

文件服务、23 号与 shell 已接通。`tinyos::fs::dispatch_file_syscall` 通过当前进程拿到页表。正式 QEMU 列出 `hello-old`、`hello`、`app`、`bad`，读序列为 `0 → (2 → 7) × 4 → 2`。无参数、错误前缀和输入重定向显示用法。无盘时报告读取失败并回提示符，内置 worker 和挂盘后的 `/disk/app` 均能执行。镜像零写盘且逐字节一致。4 项 CTest、27 项进程回归通过。日志见 `.cache/batch52-qemu.l7qNQDQX/results.json`、`.cache/batch52-regression.3kpiimQC/ctest.log` 和 `.cache/process-regression/20261128-225150-3/results.json`。

## 4. 验收后的三道理解题

1. 第三次目录请求传入下标 2。它在扇区 7 选择哪个字节范围，里面的名字和 inode 编号分别是什么？
2. `ghost` 的磁盘记录有合法名字，为什么 `ls /disk` 不会显示它？这次读到末尾时会访问哪个扇区？
3. `ls /disk` 能列出 `bad`，紧接着执行 `/disk/bad` 会失败。两个操作各自读取和检查了什么？

## 5. 三题原答与集中澄清（2026-11-28）

### 第 1 题 · 第三条目录项

> 扇区7内[64,96),名字app,inode是19

正确。下标 `2` 乘以目录项长度 `32` 得到扇区内偏移 `64`。`[64, 96)` 的前 28 字节存放 `app` 和零填充，最后 4 字节存放小端编号 `19`。

### 第 2 题 · 目录末尾

> ghost不显示，根目录4个目录项目，读末尾的时候是扇区2

正确。扇区 2 的根 inode 给出目录有效长度 `128`，所以目录只包含下标 `0..3`。下标 `4` 在读到根 inode 后就返回 `0`。本次请求到此结束，根目录的数据扇区 7 无需再读取。

### 第 3 题 · 枚举 `bad` 与执行 `/disk/bad`

> ls /disk 是读取数据，ls /disk/bad是读目录和文件数据扇区

区分目录数据和文件内容的方向正确。`ls /disk` 读取根 inode 和扇区 7 的目录项，检查名字、零填充和目标 inode 编号是否在范围内，因此能显示 `bad`。

直接输入 `/disk/bad` 会按名找到 inode `20`，读它在扇区 3 的记录，再读扇区 44 的 512 字节文件内容。文件头声明第一个 `PT_LOAD` 从文件偏移 `4096` 开始。`user_elf_parse()` 发现该偏移已越过 EOF，返回失败，旧的 shell 子进程打印 `[shell] exec failed`。实际输入 `ls /disk/bad` 会由内建命令显示用法。
