# BATCH50 跨扇区读取普通文件

2026-11-25 完成实现，通过固定 P0，三题已归档。作者实现 inode 区间校验、逐扇区读取和 FD 偏移扩展，协作者收尾并复验。

## 1. 从文件偏移 510 读到文件末尾

测试文件 `/disk/wide` 有 520 字节，内容连续放在设备扇区 9 和 10。已有的 inode 记录保存 `size_bytes = 520` 和 `data_sector = 9`。第一次遇到的区别在文件偏移 512，它对应下一扇区内的字节 0。

| 文件偏移 | 设备扇区 | 扇区内偏移 | 字节 |
| --- | --- | --- | --- |
| 510 | 9 | 510 | `X` |
| 511 | 9 | 511 | `Y` |
| 512–519 | 10 | 0–7 | `z123456\n` |

[disk_file.cpp](../../kernel/storage/disk_file.cpp) 的 `tinyos::storage::read_disk_file_at` 收到偏移 510、目标容量 12 时，先从 inode 得到还剩 10 字节。它用同一个扇区缓冲区依次读取扇区 9、10，将需要的 2 字节和 8 字节追加到本次请求的暂存区。全部读完后才交给调用方 `XYz123456\n`，目标最后两字节保持原值。如果第二扇区读取失败，前 2 字节仍留在暂存区，调用方收到 `-1`。

沿用 16 号 `read`、原 FD 表和 shell 输入重定向。本批的范围是读取已由宿主镜像准备好的连续文件。目录和用户首次写入继续按现有单扇区规则工作。跨扇区读取验收后，可以复用它给磁盘 `exec` 装载 ELF。

## 2. 实现位置

1. **让普通 inode 描述连续扇区。** 在 [disk_inode.cpp](../../kernel/storage/disk_inode.cpp) 的 `tinyos::storage::decode_disk_inode` 及其共用校验中，移除普通文件的总长度 512 上限。非空文件以 `data_sector` 为首扇区，占用 `ceil(size_bytes / 512)` 个连续扇区。用 64 位计算向上取整，先确认起点位于 `data_range` 内，再用剩余扇区数检查整段范围。空文件仍要求 `size_bytes == 0` 时 `data_sector == 0`。`tinyos::storage::decode_disk_directory_inode` 仍要求目录长度最多 512 且为 32 的倍数。更新 [disk_inode.hpp](../../include/storage/disk_inode.hpp) 的字段说明，保留原有 32 字节记录布局、类型检查、保留字节检查及旧盘可读行为。
2. **改 `tinyos::storage::read_disk_file_at`。** 仍先读 inode，再处理空目标或 EOF。用一个 512 字节的扇区缓冲区供设备 I/O，再用一个暂存区保存本次要交付的字节。`count` 取文件剩余、目标容量和暂存区容量中的最小值。每轮根据文件位置读一个扇区，再把需要的那段追加到暂存区。以已暂存字节数推进循环，直到达到 `count`，最后统一复制到目标。扇区号用 64 位计算。B50 的暂存区容量为 512 字节，用户 `read` 的单次上限仍为 256 字节。将来提高单次交付量时，可以调整暂存区的来源或容量，沿用同一个循环。更新 [disk_file.hpp](../../include/storage/disk_file.hpp) 的短读和失败语义说明。
3. **放开 FD 的总偏移。** [open_file.cpp](../../kernel/fs/open_file.cpp) 的 `tinyos::fs::OpenFile::commit_read` 目前对磁盘 FD 把文件总偏移限在 512。把这个上限检查替换为 `count > SIZE_MAX - offset_`。`read_current` 已根据当前 inode 裁剪要交付的字节数，系统调用复制成功后才传回这个 `count`。内置文件与控制台的分支照旧。

循环里用 `copied` 表示已经放进暂存区的字节数。第一个例子中它依次为 `0 → 2 → 10`，每轮重新计算当前位置。

```text
文件位置     = offset + copied
设备扇区     = inode.data_sector + 文件位置 / 512
扇区内偏移   = 文件位置 % 512
本轮复制长度 = min(count - copied, 512 - 扇区内偏移)
```

## 3. 固定 P0 与验收镜像

协作者负责下面的宿主和 QEMU 验收。先执行 [B42 镜像生成块](BATCH42_ROOT_DIRECTORY_LOOKUP.md#4-固定-p0-与验收镜像) 中生成 `before.raw` 的 Python 部分。B50 在它的副本里加入目录项 `wide → 19`，并把 inode 19 和数据扇区 9、10 标为占用。

```bash
b50_fixture_dir=$(mktemp -d)
python3 - "$b42_fixture_dir/before.raw" "$b50_fixture_dir" <<'PY'
import struct
import sys
from pathlib import Path

image = bytearray(Path(sys.argv[1]).read_bytes())
directory = Path(sys.argv[2])
payload = b'A' * 510 + b'XYz123456\n'
image[512 + 2] |= 1 << (19 % 8)
image[6 * 512] |= (1 << 2) | (1 << 3)
struct.pack_into('<I', image, 2 * 512 + 4, 96)
struct.pack_into('<3I', image, 3 * 512 + 96, 1, len(payload), 9)
struct.pack_into('<28sI', image, 7 * 512 + 64, b'wide', 19)
image[9 * 512:11 * 512] = payload.ljust(1024, b'\xcc')
(directory / 'disk.raw').write_bytes(image)
(directory / 'before.raw').write_bytes(image)
(directory / 'wide.expected').write_bytes(payload)
PY
make qemu CONSOLE_MODE=user DISK_FS=1 QEMU_DISK_IMAGE="$b50_fixture_dir/disk.raw"
# 在正式 shell 输入 /bin/worker --stdin < /disk/wide。
cmp "$b50_fixture_dir/before.raw" "$b50_fixture_dir/disk.raw"
```

| P0 场景 | 通过条件 |
| --- | --- |
| 宿主 · 跨界和短读 | inode 19 从偏移 510 读入 12 字节目标，返回 10，前缀为 `XYz123456\n`，末尾两字节保持原值，设备依次读 3、9、10。容量至少为 520 的目标从偏移 0 读取时，第一次返回 512，下一次从偏移 512 返回 8，偏移 520 返回 EOF。 |
| 宿主 · 跨界失败 | 让扇区 10 的读失败，偏移 510 的调用返回 `-1`，整个目标保持原值。让文件起点为 127、长度为 513，inode 解码拒绝，输出保持原值。长度超过 512 的目录仍被拒绝。 |
| QEMU · 用户 FD 继续读到第二扇区 | 正式 shell 执行 `/bin/worker --stdin < /disk/wide`，串口文件内容与 `wide.expected` 比对得到恰好 520 字节。命令返回提示符，能继续读单扇区的 `/disk/hello`。VirtIO 访问数据扇区 9、10，写请求为零，退出后整图一致。 |
| 既有回归 | `make test` 与 `make test-process` 通过。复跑 B49 的单扇区首次写入和只读重启，将 5 字节读回。 |

## 4. 验收后的三道理解题

1. 文件起始扇区为 9，长度为 520。一次从偏移 511 读 4 字节，需要哪些设备扇区？每个扇区提供几字节？
2. 同一次跨界读取中，第一个扇区读成功，第二个扇区读失败。调用方的目标和 FD 偏移分别是什么状态？成功交付时由谁推进偏移？
3. 文件数据范围为 `[7, 128)`，inode 的首扇区为 127。为什么长度 512 可以解码，而长度 513 会被拒绝？

## 5. 第一轮草稿复核（2026-11-25）

宿主探针用当前读取函数检查偏移 510 和 12 字节目标。实读扇区 3、9、10，返回 10，目标尾部保持原值。让扇区 10 读失败时返回 `-1`，整个目标保持原值。

当前草稿仍有三处待完成。inode 记录需检查长度恰好 32，连续区间检查放在共用的非空分支。读取循环还使用固定双扇区窗口，需按第 2 节改为逐扇区复用缓冲区。磁盘 FD 提交偏移需移除原来 `offset_ > 512` 的检查。协作者复验时会用同一张 520 字节镜像检查偏移推进 `512 → 513 → 520`，以覆盖第二扇区内的连续读取。

原样 `make test` 有 2 项 CTest 通过，主宿主测试因空普通 inode 被拒和 31 字节的短 inode 被接受而失败。日志在 `.cache/batch50-read-review.tq3cvvqv/make-test.log`。正式 P0 待上述改动完成后复验。

二轮复核中，inode 三组宿主用例已通过，磁盘 FD 提交分支已移除总偏移 512 的旧限。`make test` 余下的是非零偏移内容错误。带范围断言的宿主探针确认偏移 510 时第二轮 `window.subspan(1022, 512)` 超出 1024 字节窗口。文件位置用于定位磁盘扇区，设备每轮读入同一个 512 字节缓冲，暂存区按本轮有效字节数推进。日志在 `.cache/batch50-read-review.tq3cvvqv/make-test-second.log`。

## 6. 固定 P0 验收（2026-11-25）

作者改为复用一个设备扇区缓冲，每轮复制所需的字节到暂存区。协作者用暂存区的实际容量决定单次上限，合并重复的 inode 起点检查并更新头文件说明。

- 专门宿主探针 11 项通过。偏移 510 交付 10 字节，实读扇区 3、9、10。第二个数据扇区读取失败时返回 `-1`，目标完整保留。偏移 512 短读 8 字节，偏移 520 返回 EOF。数据区末端和目录长度的约束通过。
- 正式 QEMU shell 精确读回 `/disk/wide` 的 520 字节及 `/disk/hello` 的 13 字节。独立 U 态探针以 `256 + 256 + 1 + 7` 验证偏移 `512 → 513 → 520`，另一次从偏移 511 单次读 4 字节，跨界获得 `Yz12`。两场均零写盘，整图逐字节一致。
- 3 项 CTest、27 项进程回归通过。B49 的创建、单扇区首写、重启读回 `54 00 4f 53 0a` 和只读拒绝均复验通过。

证据见 `.cache/batch50-host-regression.9STBrEPi/results.json`、`.cache/batch50-qemu.24woosh8/results.json` 和 `.cache/batch50-b49-regression.cndr4emk/results.json`。

## 7. 三题原答与集中澄清（2026-11-25）

### 第 1 题 · 一次读取跨两个扇区

> 需要扇区9和扇区10，扇区9提供1字节，扇区10提供3字节

正确。文件偏移 511 对应扇区 9 的最后一个字节 `Y`。余下三个字节从扇区 10 的偏移 0 开始，内容是 `z12`。

### 第 2 题 · 读盘失败时的缓冲区和偏移

> 调用方目标的offset不变，FD的偏移也不变动，因为是commit_read推动的偏移

偏移由 `OpenFile::commit_read()` 推进，这一点正确。第二扇区读取失败时，第一扇区已取出的字节只在局部暂存区，调用方目标缓冲区的全部字节保持原值。系统调用收到 `-1` 就返回。成功时，`tinyos::fs::syscall_read()` 要等 `user_copy_to()` 把内容复制给用户后，才调用 `commit_read()` 推进这个 FD 编号对应的 `OpenFile::offset_`。

### 第 3 题 · 数据区最后一个扇区

> 长度是512恰好吃满整个127扇区，但是513字节就会溢出到128，这个地方无法存内容

正确。长度 512 占一个扇区，范围为 `[127, 128)`，恰好在数据区内。长度 513 占两个扇区，范围为 `[127, 129)`，包含已经超出数据区的扇区 128。
