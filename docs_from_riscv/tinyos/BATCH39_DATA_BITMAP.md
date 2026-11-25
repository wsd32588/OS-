# BATCH39 数据位图的分配与释放

2026-11-22 交付任务。位图操作、固定 P0 和三道理解题均已收尾。

## 1. 从分配一个数据扇区开始

B38 的 `kernel/storage/superblock.cpp` 中，`tinyos::storage::decode_superblock` 能告诉内核
数据区在哪里。现在还需要知道这个区域里**哪些扇区已经分配**。数据位图用一位记录一个数据扇区的
分配状态，`0` 表示空闲，`1` 表示已分配。记录按数据区内的相对编号排列。[rCore 位图说明](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter6/2fs-implementation.html)

沿用 B38 的 128 扇区样例。数据位图在扇区 `6`，数据区是 `[7, 128)`，所以位 `0` 对应扇区
`7`，位 `1` 对应扇区 `8`。假设磁盘上位图的首字节是 `0x01`，表示扇区 `7` 已被占用。

1. S 态启动探针在内核根页表激活后，用 `kernel/storage/block_cache.cpp` 的
   `tinyos::storage::BlockCache::read` 读扇区 `0`，解码后取得 `layout.data_bitmap.start_sector`
   和 `layout.data.start_sector`。前者指向**记录分配状态的位置**，后者指向**供分配的数据**。
2. 探针通过块缓存读扇区 `6`，拿到一份 512 字节的位图副本。它调用
   `kernel/storage/data_bitmap.cpp` 的 `tinyos::storage::allocate_data_bit`，传入这份副本、
   `layout.data.sector_count` 和输出位编号。CPU 找到第一个空位 `1`，把副本的首字节变成 `0x03`。
3. 探针用 `kernel/storage/block_cache.cpp` 的 `tinyos::storage::BlockCache::write` 将这份新位图
   交回扇区 `6` 的缓存槽，再用同文件的 `tinyos::storage::BlockCache::flush` 写回。成功后探针
   才报告位 `1` 对应的数据扇区 `8`。
   QEMU 实际写回的是位图所在的扇区 `6`。数据扇区 `8` 的字节与分配前相同。

释放用同文件 `kernel/storage/data_bitmap.cpp` 的 `tinyos::storage::free_data_bit` 清掉相应的位。
本批在宿主验证释放，QEMU 验收保留一次可观察的分配写回。inode 的磁盘结构和分配留给后续批次。

配套阅读《操作系统：设计与实现》第三版第 5 章 §5.6 中的「位图」。重点看位编号怎样对应磁盘块，
再对照 TinyOS 样例中位 `1`、数据扇区 `8` 和位图扇区 `6` 各自的角色。[出版社目录](https://www.informit.com/store/operating-systems-design-and-implementation-9780131429383)

## 2. 位图格式与边界

本批只处理一个 512 字节的数据位图扇区，物理上有 `4096` 位。有效位数由**数据区的扇区数**
决定。样例有 `121` 个数据扇区，所以有效位是 `0` 到 `120`。后面的位都属于填充，读写时保持原样。

每个字节从最低位开始编号。给定位图中的相对位编号 `bit_index`，按下面三步定位：

```cpp
const std::size_t byte_index = bit_index / 8;
const unsigned bit_in_byte = bit_index % 8;
const unsigned mask = 1U << bit_in_byte;
```

| 相对位编号 | 字节下标 | 掩码 | 在样例中对应的数据扇区 |
| --- | --- | --- | --- |
| `0` | `0` | `0x01` | `7` |
| `7` | `0` | `0x80` | `14` |
| `8` | `1` | `0x01` | `15` |
| `120` | `15` | `0x01` | `127` |
| `121` | `15` | `0x02` | 填充位，无对应扇区 |

检测用 `bitmap[byte_index] & mask`，结果为零就是空闲。置位用按位或，清位用按位与及反掩码。
写回字节时可显式转换为 `unsigned char`。每次只改目标位，邻位和填充位都保持原值。

## 3. 接口与作者任务

新建 `include/storage/data_bitmap.hpp` 和 `kernel/storage/data_bitmap.cpp`，使用命名空间
`tinyos::storage`。接口只处理调用方提供的位图字节，设备读写和扇区号换算留给调用方。

```cpp
#pragma once

#include <cstdint>
#include <span>

namespace tinyos::storage {

int allocate_data_bit(
    std::span<unsigned char> bitmap,
    std::uint32_t data_sector_count,
    std::uint32_t& out_bit
) noexcept;

int free_data_bit(
    std::span<unsigned char> bitmap,
    std::uint32_t data_sector_count,
    std::uint32_t bit_index
) noexcept;

}
```

- 两个入口先检查 `bitmap.size() == 512`，并且 `1 <= data_sector_count <= 4096`。在范围检查
  通过之前保持输入字节原样。`out_bit` 由调用方存放在独立对象中。
- `allocate_data_bit` 从位 `0` 开始扫描，到 `data_sector_count` 前停下。遇到第一个空位时，
  将该位置为 `1`，给 `out_bit` 赋相对位编号，并返回 `0`。输入非法或有效位全满时返回 `-1`，
  位图和 `out_bit` 全部保留。
- `free_data_bit` 先检查 `bit_index < data_sector_count`，再定位字节。目标位为 `1` 才清零并
  返回 `0`。目标已空闲或索引越界时返回 `-1`，位图保留。释放操作只更新分配记录。
- 调用方用 `layout.data.start_sector + out_bit` 得到设备的扇区号。准备 B39 探针时，在解码后另行
  确认 `layout.data_bitmap.sector_count == 1` 且数据扇区数在 `1..4096`，再访问位图。
  `decode_superblock` 继续负责 B38 的区域边界检查。

作者实现上面的两个函数。协作者在 `BLOCK_PROBE=1` 分支接对象文件、接宿主测试，并在隔离副本
的全局 C 链接函数 `boot_probe_block_read`（`kernel/boot/private/boot_stages.cpp`）中接入演示。
正式 B35 探针保留原路径，缓存和 VirtIO 驱动沿用现有实现。

## 4. 固定 P0 与验证入口

协作者执行以下验收。宿主逐字节对比整份位图。隔离 QEMU 使用一张可写的临时镜像。

| 场景 | 通过条件 |
| --- | --- |
| 宿主 · 跨字节分配与释放 | 初始前两字节为 `0x7f, 0x00`。依次分配位 `7`、`8` 后是 `0xff, 0x01`，释放 `7` 后是 `0x7f, 0x01`，再次释放 `7` 拒绝。再次分配返回 `7`。其余字节保持。 |
| 宿主 · 尾部填充 | 对 121 个有效位，位 `0..119` 已占用，分配返回 `120`。随后即使位 `121` 及以后仍是 `0`，分配也返回 `-1`，保留整份位图和预填的 `out_bit`。释放 `121` 也返回 `-1`。 |
| 宿主 · 输入拒绝 | 511 字节位图、有效位数 `0` 或 `4097` 均拒绝。分配失败保留 `out_bit`，两个入口均保留位图。 |
| QEMU · 位图写回 | 用 B38 样例，位图扇区 `6` 的首字节预置 `0x01`。探针分配位 `1`、报告数据扇区 `8` 并成功写回。底层依次读取 `0`、读取 `6`、写回 `6`，提交、归还、消费各为 `3`。QEMU 正常退出后比较整张 64 KiB 镜像，只有偏移 `6 * 512 = 3072` 的字节由 `0x01` 变成 `0x03`。 |
| 既有回归 | `make test` 和 `make test-process` 通过；默认 `kdbg`、`user` 构建通过，B35 原探针仍读出两个已知扇区。 |

测试镜像沿用 [B38 的 28 字节头部](BATCH38_SUPERBLOCK_LAYOUT.md#4-固定-p0-与验证入口)，其余字节
先填零，再把偏移 `3072` 设为 `0x01`。待隔离探针接线后，沿用
[B36 的 QEMU 挂盘方式](BATCH36_VIRTIO_BLOCK_WRITE.md#4-固定-p0-与验收方法)，以 `readonly=off`
挂载临时副本。正式的 B35 回归继续使用它自己的图案镜像。

```bash
make test
make test-process
make -j4 BLOCK_PROBE=1 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=user
```

## 5. 验收后的三道理解题

1. 前两字节是 `0x7f, 0x00`，有效位数足够。连续两次分配返回哪些位编号？这两次分别改哪一个
   字节、用哪个掩码？
2. 数据区只有 121 个扇区，位 `0..120` 全为 `1`，其余位全为 `0`。下一次分配返回什么？
   如果扫描到 `bitmap.size() * 8` 才停，第一个可能误分配的位会对应到哪个设备扇区？
3. 探针调用 `allocate_data_bit` 得到位 `1`，但还没调用缓存写接口。探针副本、缓存槽和磁盘上的
   位图首字节此时分别是什么？要让改动进入磁盘，探针接下来调用哪些接口、写到哪个扇区？

## 6. 实现与固定 P0 结果（2026-11-22）

作者完成 `tinyos::storage::allocate_data_bit` 和 `tinyos::storage::free_data_bit`。释放在取
字节前按 `data_sector_count` 拒绝非法位，计算出 `byte_index` 后只清目标位。协作者将模块接入
`BLOCK_PROBE=1` 和宿主测试，B39 启动探针只接在隔离副本。

- 宿主三组新增场景全部通过。位 `7`、`8` 跨字节分配，释放 `7` 后可重新取得它。满 121 位拒绝
  分配，置 `1` 的填充位 `121` 仍不能释放。逐字节确认其余位和失败时的输出值均保留。总计
  155 个宿主场景、3 项 CTest 通过，构建无警告。
- QEMU 报告分配位 `1`、数据扇区 `8`、位图扇区 `6`。设备跟踪确认依次读 `0`、读 `6`、写 `6`。
  提交、归还、消费计数为 `3/3/3`，完成长度依次是 `513, 513, 1`。QEMU 正常退出后，全量
  比较 64 KiB 镜像，只有字节 `3072` 从 `0x01` 变为 `0x03`。
- 正式 B35 探针仍读 `0`、拒绝 `128`、读 `1`，无盘后继续启动。默认 `kdbg`、`user` 均无警告
  构建并启动到提示符。`make test-process` 的 27 项全过。

宿主测试与日志见 `test/test_data_bitmap.cpp`、`.cache/batch39-host.9LV8GVb7/test.log`。
QEMU 跟踪、镜像比较和启动日志见 `.cache/batch39-qemu.yFp5jbaR/results.json` 及同目录。
验收快照的位图模块与工作区一致。进程回归见 `.cache/process-regression/20261122-163044-3/results.json`。

## 7. 三题原答与集中澄清（2026-11-22）

### 第 1 题 · 位编号、字节下标与掩码

> 0x7f是111，0x00是0，返回0和1,分别改第一个和第二个字节，第一次0x00,第二次0x100

两次确实依次改第一个、第二个字节。`0x7f` 的二进制是 `0111 1111`，已有位 `0..6` 占用。
第一次返回成功 `0`，把相对位 `7` 写入 `out_bit`，用掩码 `0x80` 将 `bitmap[0]` 改成 `0xff`。
第二次也返回成功 `0`，将相对位 `8` 写入 `out_bit`，用掩码 `0x01` 将 `bitmap[1]` 改成 `0x01`。
`bit_index / 8` 决定字节下标，`bit_index % 8` 决定字节内的移位数。

### 第 2 题 · 有效位数与填充位

> 返回-1，继续扫描会在128扇区

原答正确。所有 121 个有效位已经占用，分配返回 `-1`，保留位图和 `out_bit`。继续扫描会误选位
`121`，加上数据区起点 `7` 得到扇区 `128`，超出磁盘范围 `[0, 128)`。

### 第 3 题 · 三份数据与写回目标

> 探针副本是1，缓存槽是6，磁盘上首字节位图是0x01，接下来要先decode再write最后free

分配结果 `out_bit = 1` 是相对位编号，缓存槽当前对应的 `6` 是位图扇区号。分配函数只修改探针数组，
其首字节变为 `0x01 | 0x02 = 0x03`。缓存槽和磁盘的位图首字节此时都仍是 `0x01`。

探针先前已经解码超级块，用它定位过位图扇区 `6`。接下来调用 `cache.write(6, bitmap)`，将新字节
复制进缓存并标脏，再调用 `cache.flush()` 将缓存写回扇区 `6`。`free_data_bit` 会撤销分配，
本次分配验收保留位 `1`。数据扇区 `8` 由数据区起点 `7` 加相对位 `1` 算出，位图写回只改变
扇区 `6` 的首字节。
