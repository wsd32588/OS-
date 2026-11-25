# BATCH41 按 inode 读取普通文件

2026-11-22 交付任务。实现、固定 P0 和三道理解题均已收尾。

## 1. 从 inode 17 读到文件内容

B40 的探针已从 inode 17 得到两个值：文件长 13 字节，内容在设备扇区 8。现在把定位、解码和
读内容连成一个入口。调用方提供 inode 编号、文件内字节偏移和目标缓冲区，读取函数返回实际交付
的字节数。本批沿用 B40 的单扇区普通文件格式，目录和用户 FD 接入留给后续批次。

以 `inode_id = 17`、`offset = 0`、目标缓冲区长 16 字节为例：

1. 隔离启动探针 `kernel/boot/private/boot_stages.cpp` 的 `boot_probe_block_read` 在 S 态、
   内核根页表生效后先读扇区 0。探针把这 512 字节交给 `kernel/storage/superblock.cpp` 的
   `tinyos::storage::decode_superblock`，得到 inode 表 `[2, 6)` 和数据区 `[7, 128)`。
2. 探针把布局和编号 17 交给本批 `kernel/storage/disk_file.cpp` 的
   `tinyos::storage::read_disk_file_at`。它用 `kernel/storage/disk_inode.cpp` 的
   `tinyos::storage::locate_disk_inode` 算出表扇区 3、扇区内偏移 32，再用
   `kernel/storage/block_cache.cpp` 的 `tinyos::storage::BlockCache::read` 把扇区 3
   读到局部数组。它把其中的 `[32, 64)` 交给
   `kernel/storage/disk_inode.cpp` 的 `tinyos::storage::decode_disk_inode`，得到局部
   `DiskInode`，其中 `size_bytes = 13`，`data_sector = 8`。
3. 读取函数经同一个缓存把扇区 8 读进局部数组。设备按扇区传输 512 字节，读取函数按文件长度
   把前 13 字节复制给调用方。返回值为 13，目标缓冲区剩余 3 字节保留原值。

文件内偏移 `offset` 用在扇区 8 的数据上。定位所得的 `byte_offset = 32` 已经在扇区 3
选取 inode 记录时用过。对照阅读时，可以看 rCore 的 `DiskInode::read_at` 怎样先根据文件
长度决定读多少，再找出相应的数据块。[rCore easy-fs](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter6/2fs-implementation.html)

## 2. 接口与作者实现任务

在 `include/storage/disk_file.hpp` 声明下列入口，在 `kernel/storage/disk_file.cpp` 实现。
调用方提供从同一设备成功解码的 `layout`，以及该设备的 `BlockCache`。这个接口沿用
`kernel/fs/builtin_fs.cpp` 中 `tinyos::fs::BuiltinFile::read_at` 的显式偏移和返回值语义。

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "storage/block_cache.hpp"
#include "storage/superblock.hpp"

namespace tinyos::storage {

long read_disk_file_at(
    BlockCache& cache,
    const SuperblockLayout& layout,
    std::uint32_t inode_id,
    std::size_t offset,
    std::span<unsigned char> destination
) noexcept;

}
```

1. **定位并解码 inode。** 复用 B40 的两个函数。给缓存传入正好 512 字节的局部数组，用
   `subspan(location.byte_offset, kDiskInodeRecordSize)` 取记录。定位、表扇区读取或
   解码失败时返回 `-1`，保持 `destination` 原样。空目标也先走完这一步，确保坏 inode
   统一返回 `-1`。本批沿用 B40 的记录校验，inode 分配位和数据块归属由后续层检查。
2. **确定本次要读的字节数。** 解码成功后，如果目标为空，或 `offset >= inode.size_bytes`，
   返回 `0`，跳过数据扇区读取。空文件也走此路径。其他情况用文件剩余字节数
   `inode.size_bytes - offset` 和目标容量两者中的较小值。先比较再做减法，可以安全处理很大的偏移。
3. **读数据并交付。** 把 `inode.data_sector` 直接交给 `cache.read`，仍传一个完整扇区的
   目标数组。可以复用第一步的局部数组，解码已经把字段复制到 `DiskInode`，此时不再使用记录视图。
   读成功后再从数据数组的 `offset` 处复制，返回实际复制的字节数。读失败返回 `-1`，目标
   全部保留原值。成功时只修改目标前缀 `[0, 返回值)`，每次读取的偏移由调用方提供。

本入口只调用 `BlockCache::read`。如果传入的缓存已有一个脏槽，换槽时仍可能按 B37 规则写回
旧槽。隔离探针会用新建缓存和只读设备验证纯读取路径。

## 3. 实现分工与验证入口

作者实现上述头文件和函数。协作者负责 `BLOCK_PROBE=1` 的对象接线、宿主测试和隔离 QEMU 启动
探针。正式 B35 探针继续使用原来的图案镜像。作者可以先用下面第一条命令编译自己的新文件，
其余命令在接线后用于验收。

```bash
make -j4 kernel/storage/disk_file.o
make test
make test-process
make -j4 BLOCK_PROBE=1 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=user
```

## 4. 固定 P0 与样例

沿用 [B40 的 128 扇区布局和 inode 17](BATCH40_DISK_INODE.md#4-固定-p0-与验证入口)。
在扇区 8 的前 13 字节放入十六进制序列 `00 01 02 03 04 05 06 7f 80 fe ff 2a 0a`，
该扇区剩余 499 字节填 `0xcc`。调用方目标预填 `0xa5`，用来辨别哪些字节被写入。

| 场景 | 通过条件 |
| --- | --- |
| 宿主 · 正常读取 | 偏移 0、目标长 16，返回 13，逐字节一致，末尾 3 字节仍为 `0xa5`。偏移 8、目标长 4，返回 4，读到 `80 fe ff 2a`。偏移 10、目标长 8，返回 3，读到 `ff 2a 0a`，其余不变。 |
| 宿主 · 无数据可读 | inode 17 的偏移为 13 或 `SIZE_MAX`，以及偏移为 0 但目标为空，均返回 0，只读表扇区 3。有效空文件的记录长度和数据扇区字段均为 0，返回 0，只读其表扇区。目标未改变。 |
| 宿主 · 拒绝与失败 | 编号 64 越过 inode 表，返回 `-1`，无设备访问。将 inode 17 的数据扇区改为 128，返回 `-1`，只读 3。用合法记录并让底层读取 8 失败，返回 `-1`，只尝试读 3、8。三个场景的目标全保持原值。 |
| QEMU · 从真实镜像读取 | 用新建缓存、只读挂载样例，探针只调用一次偏移 0 的读取，核对返回的 13 个字节和目标尾部。VirtIO 依次读 0、3、8，提交、归还、消费各为 3，三个完成长度均为 513。正常继续启动，退出后整镜像逐字节一致。 |
| 既有回归 | `make test`、`make test-process` 通过，默认 `kdbg`、`user` 构建和启动通过，正式 B35 探针读出原来的图案扇区。 |

每个宿主场景用新建缓存观察底层访问。隔离启动探针接线后，在隔离构建目录内生成镜像并运行：

```bash
b41_fixture_dir=$(mktemp -d)
python3 - "$b41_fixture_dir" <<'PY'
import struct
import sys
from pathlib import Path

directory = Path(sys.argv[1])
image = bytearray(128 * 512)
struct.pack_into("<7I", image, 0, 0x31534f54, 1, 128, 1, 4, 1, 121)
struct.pack_into("<3I", image, 3 * 512 + 32, 1, 13, 8)
payload = bytes.fromhex("00 01 02 03 04 05 06 7f 80 fe ff 2a 0a")
image[8 * 512:9 * 512] = payload + bytes([0xcc]) * (512 - len(payload))
(directory / "disk.raw").write_bytes(image)
(directory / "before.raw").write_bytes(image)
PY
qemu-system-riscv64 -machine virt -m 128M -nographic -bios default \
    -kernel kernel.elf -global virtio-mmio.force-legacy=false \
    -drive if=none,format=raw,readonly=on,id=b41disk,file="$b41_fixture_dir/disk.raw" \
    -device virtio-blk-device,drive=b41disk,bus=virtio-mmio-bus.0 \
    -trace 'enable=virtio_blk_handle_*'
cmp "$b41_fixture_dir/before.raw" "$b41_fixture_dir/disk.raw"
```

## 5. 验收后的三道理解题

1. inode 17 在扇区 3 的字节偏移 32，数据在扇区 8。调用方从文件偏移 10 读 8 字节，已知
   文件有 13 字节。读取函数应从哪个扇区的哪个字节开始交付，返回多少，目标缓冲区哪些字节保留？
2. inode 17 的记录合法，文件有 13 字节。调用方把偏移设为 `SIZE_MAX`，目标长 8。假设布局
   已解码、缓存为空，这次会读哪些扇区？哪个判断决定了结果，为什么减法的位置重要？
3. inode 解码成功，读数据扇区时底层返回失败。函数还能使用局部数组里的字节吗？调用方的缓冲区
   会怎样？这里复用那块局部数组依赖解码函数对 `DiskInode` 做了什么？

## 6. 实现与固定 P0 结果（2026-11-22）

### 首轮草稿

RV64 单文件编译通过。当前实现已能定位 inode、读表扇区、截取记录并解码。数据扇区读取失败
会在复制前返回，目标保持原值。待修正读取结果的三个边界：

1. 解码后遇到空目标、空文件或文件末尾，应返回 0 并跳过数据扇区。
2. 从文件偏移开始复制，字节数取文件剩余长度与目标容量的较小值。当前循环使用目标的完整长度，
   可能复制文件末尾之后的填充，目标大于一个扇区时还会越过局部数组。
3. 成功后返回实际复制的字节数。构建接线和固定 P0 待修正后验收。

临时宿主探针确认，偏移 0、目标长 16 时返回 0，尾部三个字节被写成 `0xcc`。偏移 8、目标长
4 时得到扇区开头的字节。偏移 13 返回 `-1`，空目标仍读取数据扇区。注入数据扇区读失败时，
函数返回 `-1`，目标完整保留。

### 修正后复验

作者将空目标和 EOF 改为返回 0，按 `count` 限制从 `buffer[offset + i]` 复制的字节数，
并返回实际复制量。协作者接入 `BLOCK_PROBE=1` 对象与宿主测试，B41 启动探针接在隔离副本。

- 新增 3 组宿主测试，覆盖表中 10 个请求。短读保留目标尾部，EOF 或空目标跳过数据扇区，
  无效编号、坏记录和注入读失败均保留调用方目标。共 161 个宿主用例、3 项 CTest 通过。
- 真实 QEMU 返回 13 字节，16 字节目标为
  `00 01 02 03 04 05 06 7f 80 fe ff 2a 0a a5 a5 a5`。VirtIO 仅读扇区 0、3、8，
  提交、归还、消费各 3 次，三项完成长度均为 513。继续启动到提示符，QEMU 正常退出后整份镜像
  逐字节一致。隔离副本与工作区的读取函数预处理结果一致。
- 正式 B35 挂盘和无盘探针通过，默认 `kdbg` 和 `user` 无告警构建并到提示符。
  进程回归的 27 项在固定源码快照上全部通过。直接从工作区运行时恰逢读取函数的注释更新，
  两次仅源文件一致性检查未通过。

宿主日志见 `.cache/batch41-host.qE8QUqVS/retest.log`。
QEMU 设备轨迹、镜像核对和构建证据见 `.cache/batch41-qemu.mahhn25r/results.json` 及同目录日志，
预处理对比见同目录的 `source-audit.json`。
进程回归见 `.cache/batch41-process.2l7ezp_f/verification/results.json`。

## 7. 三题原答与集中澄清（2026-11-22）

### 第 1 题 · inode 位置、文件偏移和交付字节数

> 应该是定位到扇区4了，然后偏移32也就是17 % 16得出来的，然后disk_out的data_sector是8，从扇区8开始读文件，返回8字节，后面5字节保留？

inode 表从设备扇区 2 开始。`17 / 16 = 1`，所以表扇区是 `2 + 1 = 3`。`17 % 16 = 1`
得到扇区内槽号，乘以记录长度 32 才得到字节偏移 32。解码得到数据扇区 8。读取函数从该扇区的
字节偏移 10 开始复制，文件还剩 `13 - 10 = 3` 字节，实际交付 `ff 2a 0a` 并返回 3。
8 字节目标的后 5 字节保持原样。

### 第 2 题 · 极大文件偏移与无符号回绕

> 依然是扇区8，但是在扇区3的SIZE_MAX？这玩意塞不下吧，应该是返回-1，因为偏移可能直接溢出扇区，得到的余数剩余长度不会

布局已解码且缓存为空时，本次只读表扇区 3，仍从字节偏移 32 取 inode 记录。
`SIZE_MAX` 是文件内容的偏移。解码得到文件长度 13 后，`offset >= inode.size_bytes` 成立，
函数返回 0，跳过数据扇区 8。先算无符号的 `13 - SIZE_MAX` 会回绕成 14。
先比较再做减法，保证减法输入满足 `offset < inode.size_bytes`。

### 第 3 题 · 读失败和局部缓冲区复用

> 不能，destination仍然不变，这个buffer污染不会直接导致我们原有文件的污染

数据扇区读失败时，读取函数在复制前返回 `-1`，`destination` 原样保留。本次失败路径中，
`BlockCache::read` 也在写入局部 `buffer` 前返回，所以该数组仍含上一步读到的 inode 表扇区。
该数组是内核的临时内存，改动其中的字节不会写回文件扇区。

复用的前提是 `decode_disk_inode` 已把 `size_bytes` 和 `data_sector` 作为数值写进
`DiskInode`。两个字段独立于 `buffer`，后续读取也用不到指向数组的 `record` 视图，
所以成功读取数据时可以覆盖原来的 512 字节内容。
