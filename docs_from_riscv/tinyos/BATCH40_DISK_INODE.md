# BATCH40 按编号定位和解码磁盘 inode

2026-11-22 交付任务。inode 定位与解码、固定 P0 和三道理解题均已收尾。

## 1. 从 inode `17` 找到文件描述

B38 的超级块给出 inode 表和数据区的位置。B39 的数据位图记录哪些数据扇区已分配。现在要回答
「这个文件有多长，内容在哪个扇区」。磁盘 **inode（索引节点）** 是保存这类文件元数据的记录。
本批读一条普通文件记录，文件内容最多占一个 512 字节扇区。目录把文件名关联到编号的工作留到后续。

沿用 B38 的 128 扇区样例，inode 表覆盖 `[2, 6)`，数据区覆盖 `[7, 128)`。隔离探针拿到编号 `17` 后走下面这条路径。

1. 启动代码在内核根页表生效后，从 S 态调用 `kernel/boot/private/boot_stages.cpp` 的全局 C 链接
   函数 `boot_probe_block_read`。探针用 `kernel/storage/block_cache.cpp` 的
   `tinyos::storage::BlockCache::read` 读取扇区 `0`，再用 `kernel/storage/superblock.cpp` 的
   `tinyos::storage::decode_superblock` 得到已经校验的范围。
2. 探针调用 `kernel/storage/disk_inode.cpp` 的 `tinyos::storage::locate_disk_inode`。
   每扇区放 16 条记录，`17 / 16 = 1` 表示 inode 表中偏移一个扇区，`17 % 16 = 1` 表示
   该扇区里的第二条。因此目标是设备扇区 `2 + 1 = 3`、扇区内字节偏移 `1 * 32 = 32`。
3. 探针经缓存读取整份扇区 `3`，把其中 `[32, 64)` 的字节交给 `kernel/storage/disk_inode.cpp`
   的 `tinyos::storage::decode_disk_inode`。CPU 解析出长度 `13` 和数据扇区号 `8`，确认 `8`
   落在数据区后，将结果交给探针。B40 到这里就有了可观察的结果。读取实际文件内容可以沿这份
   元数据在后续批次继续做。

配套阅读《操作系统：设计与实现》第三版第 5 章 §5.6 中的「i 节点」，重点看文件长度与数据块
索引如何保存在同一条记录中。rCore 的磁盘 inode 同样分开保存长度和数据索引，TinyOS 本批使用
自己的 32 字节记录与单个直接扇区号。[出版社目录](https://www.informit.com/store/operating-systems-design-and-implementation-9780131429383) · [rCore 磁盘 inode](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter6/2fs-implementation.html)

## 2. 磁盘记录格式

一个 inode 槽固定为 32 字节，扇区内每 32 字节开始一条。表中偏移从这条记录的第一个字节开始，
头三个字段各为 4 字节小端无符号整数。

| 记录内字节偏移 | 字段 | B40 合法值 |
| --- | --- | --- |
| `0` | `kind` | `1` 表示普通文件，其他值拒绝 |
| `4` | `size_bytes` | `0..512`，单位为字节 |
| `8` | `data_sector` | 空文件必须为 `0`，非空文件必须是落在数据区内的**设备扇区号** |
| `12..31` | 保留字节 | 全部为 `0` |

文件长度和数据扇区号回答不同的问题。`size_bytes = 13` 表示扇区中只有前 13 字节属于文件。
`data_sector = 8` 已经是设备扇区号，读取时直接用 `8`，这一字段和 B39 返回的数据位图相对位
编号 `1` 是两种值。空文件的 `0` 是无数据扇区的标记，空文件有自己的 inode 记录。

## 3. 接口与作者实现任务

新建 `include/storage/disk_inode.hpp` 与 `kernel/storage/disk_inode.cpp`，在 `tinyos::storage`
中提供两个纯函数。`layout` 和 `data_range` 由调用方从 B38 成功解码的同一设备布局取得。

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "storage/superblock.hpp"

namespace tinyos::storage {

inline constexpr std::size_t kDiskInodeRecordSize = 32;

struct DiskInodeLocation {
    std::uint32_t sector{};
    std::size_t byte_offset{};
};

struct DiskInode {
    std::uint32_t size_bytes{};
    std::uint32_t data_sector{};
};

int locate_disk_inode(
    const SuperblockLayout& layout,
    std::uint32_t inode_id,
    DiskInodeLocation& out
) noexcept;

int decode_disk_inode(
    std::span<const unsigned char> record,
    SectorRange data_range,
    DiskInode& out
) noexcept;

}
```

1. **先做定位。** 用 `inode_id / 16` 得到表内的扇区偏移。若它大于等于
   `layout.inode_table.sector_count`，返回 `-1`。通过后加上表起点得到设备扇区号，用
   `inode_id % 16 * kDiskInodeRecordSize` 得到扇区内字节偏移。检查通过才写 `out`，成功
   返回 `0`。用商做边界检查，可以直接避免在 32 位中计算「表长乘 16」发生回绕。
2. **再做解码。** 在读取任何字段前要求 `record.size() == kDiskInodeRecordSize`，再按第 2 节
   逐字节解码，检查类型、长度、保留字节及空文件的扇区标记。对非空文件，先确认 `data_sector`
   不小于 `data_range.start_sector`，然后检查 `data_sector - data_range.start_sector`
   小于 `data_range.sector_count`。这样不足或超出范围都能拒绝。用局部 `DiskInode` 装已核对的值，
   最后一次写给 `out`。成功返回 `0`，失败返回 `-1` 并保留原输出。

调用方先定位，成功后读整扇区。若读盘目标数组名为 `sector_bytes`，可以直接构造只读记录视图：

```cpp
const auto record = std::span<const unsigned char>{sector_bytes, 512}.subspan(
    location.byte_offset, kDiskInodeRecordSize);
```

这个偏移只属于已经读出的扇区。定位只判断槽在表内，记录格式由解码器检查。编号是否已分配，以及
inode 引用的扇区是否确实归该 inode 所有，由后续层结合位图和分配规则检查。协作者在
`BLOCK_PROBE=1` 分支接对象文件和宿主测试，并在隔离副本中连接探针。正式 B35 探针保持原路径。

## 4. 固定 P0 与验证入口

协作者用真实定位与解码函数执行下列验收。宿主拒绝路径均预先填入不同的哨兵值，以检查输出保持。

| 场景 | 通过条件 |
| --- | --- |
| 宿主 · 位置边界 | 样例中编号 `0、15、16、17、63` 的 `(扇区, 字节偏移)` 依次是 `(2,0)、(2,480)、(3,0)、(3,32)、(5,480)`，编号 `64` 拒绝并保留输出。 |
| 宿主 · 合法记录 | 普通文件 `13` 字节、数据扇区 `8` 解码正确。空文件 `(0,0)` 和数据区末尾合法扇区 `127` 的 `512` 字节记录均可解码。 |
| 宿主 · 拒绝错误记录 | 短记录、错误类型、保留字节非零、长度 `513`、空文件数据扇区为 `8`、非空文件数据扇区为 `0`、`6` 或 `128`，均返回 `-1` 并保留输出。 |
| QEMU · 按编号取真实记录 | 只读挂载样例，定位并解码 inode `17`，报告扇区 `3`、偏移 `32`、长度 `13`、数据扇区 `8`。VirtIO 只读 `0`、`3`，提交、归还、消费各为 `2`。正常继续启动，退出后整镜像与原图一致。 |
| 既有回归 | `make test`、`make test-process` 通过。默认 `kdbg`、`user` 构建通过，B35 原探针仍读出已知扇区。 |

测试镜像以 [B38 样例](BATCH38_SUPERBLOCK_LAYOUT.md#4-固定-p0-与验证入口)为基础。将
`struct.pack("<3I", 1, 13, 8)` 写到 `3 * 512 + 32 = 1568` 的位置，记录尾部保持为零。
隔离探针接线后，以 `readonly=on` 挂载临时样例，继续使用
[B36 的 QEMU 挂盘方式](BATCH36_VIRTIO_BLOCK_WRITE.md#4-固定-p0-与验收方法)。

```bash
make test
make test-process
make -j4 BLOCK_PROBE=1 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=user
```

## 5. 验收后的三道理解题

1. inode 表从设备扇区 `2` 开始，共 4 个扇区。如果调用方先查编号 `15`，再查编号 `16`，两次
   记录分别在哪个扇区、哪个字节偏移？为什么两条记录都可以只从自己的扇区里取齐？
2. 已解码的 inode `17` 长度为 `13`、`data_sector = 8`。`17`、定位时得到的 `3`，以及记录中的
   `8` 各是什么编号？如果后续要读取文件数据，要请求哪个扇区、交付多少字节？
3. 数据区覆盖 `[7, 128)`。一条记录的类型为普通文件、长度为 `13`、数据扇区为 `128`，其余字节
   合法。定位和读 inode 所在扇区都已成功。解码在哪一项失败，调用方拿到什么结果，旧 `out`
   会发生什么变化？

## 6. 实现与固定 P0 结果（2026-11-22）

作者完成 `tinyos::storage::locate_disk_inode` 和 `tinyos::storage::decode_disk_inode`。定位
按表内扇区偏移检查编号，解码按固定字节偏移取值，校验通过才提交输出。协作者接入
`BLOCK_PROBE=1` 与宿主测试，B40 启动探针只接在隔离副本。

- 宿主三组新增场景全部通过。定位覆盖 `15/16` 换扇区和 `63/64` 表末边界。解码覆盖三种合法
  记录、八种非法记录。定位与解码被拒绝时，各自的输出字段均保持原值。总计 158 个宿主场景、
  3 项 CTest 通过，构建无警告。
- 真实 QEMU 按编号 `17` 读取记录，报告表扇区 `3`、偏移 `32`、长度 `13`、数据扇区 `8`。
  设备跟踪只见读取 `0`、读取 `3`，提交、归还、消费均为 `2`，两项完成长度均为 `513`。
  系统继续启动，QEMU 正常退出后整份只读镜像逐字节一致。
- 正式 B35 挂盘探针仍读 `0`、拒绝 `128`、读 `1`，无盘报错后继续启动。默认 `kdbg`、`user`
  两种配置无警告构建并到提示符。`make test-process` 通过 27 项。

宿主测试及日志见 `test/test_disk_inode.cpp` 和 `.cache/batch40-host.XEk4g8Ig/test.log`。
隔离探针、设备跟踪和镜像比较见 `.cache/batch40-qemu.N4fAA9FG/results.json` 及同目录日志。
进程回归见 `.cache/process-regression/20261122-204909-3/results.json`。

## 7. 三题原答与集中澄清（2026-11-22）

### 第 1 题 · 扇区边界两侧的记录

> 15在扇区2，偏移480，16在扇区3，偏移0，一个扇区是32*16 = 512字节，以16字节对齐

两次定位都正确。`16` 表示每扇区的记录数量。每条记录长 32 字节，按 `0、32、…、480` 的字节
偏移开始。编号 `15` 的记录覆盖 `[480,512)`，恰好在本扇区末尾结束。编号 `16` 在下一扇区
的 `[0,32)`。纯解码器按字节取字段，输入内存无需额外对齐。

### 第 2 题 · inode 编号与两个设备扇区号

> 17是编号，3是扇区号，8是数据占据多少扇区，读文件应该是从扇区3开始，交给调用方13字节

`17` 是 inode 编号，`3` 是存放该 inode 记录的设备扇区号，`8` 是存放文件内容的设备扇区号。
题目已读过 `3` 并解码记录。后续驱动从扇区 `8` 读取完整的 512 字节，再由文件层只交付前
13 字节。`data_sector` 给出位置，占用扇区数由文件长度决定。

### 第 3 题 · 数据区的开边界

> 解码会在sector - data_range.start_sector >= data_range.sector_count这里失败，因为128 - 7 = 121了，返回-1，out不变

原答正确。数据区 `[7,128)` 有 121 个扇区，区内偏移只有 `0..120`。设备扇区 `128` 对应偏移
`121`，触发范围检查。`decode_disk_inode` 返回 `-1`，`out = disk_out` 尚未执行，因此输出
仍是调用前的值。此时先前读取的 inode 表扇区只提供了待校验的记录字节。
