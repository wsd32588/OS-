# BATCH46 首次写入空普通文件

2026-11-24 完成实现、固定 P0 验收和三道理解题归档。

## 1. 让已经创建的文件有内容

B45 创建的 `new → inode 1` 已有名字和有效的普通文件 inode，长度和数据扇区号都是 0。
本批给这个 inode 分配一个数据扇区，再把内容和长度写盘。调用方提供已经分配的 inode 编号，
样例从文件偏移 0 写入 5 字节 `54 00 4f 53 0a`。中间的 `00` 是文件内容，长度由
`source.size()` 给出。

| 写回顺序 | 样例设备扇区 | 写入对象 |
| --- | --- | --- |
| 1 | 6 | 数据位图。根目录的扇区 7 和 `hello` 的扇区 8 已占用，选中 bit 2，首字节从 `0x03` 变成 `0x07`。 |
| 2 | 9 | 新文件内容。数据区从扇区 7 开始，bit 2 对应设备扇区 `7 + 2 = 9`。写 5 字节内容和 507 字节零填充。 |
| 3 | 2 | inode 1 的两个字段。将 `size_bytes` 改为 5，将 `data_sector` 改为 9。根 inode 和相邻记录保留。 |

最后一次写回把内容交给 B41 的读取路径。旧 inode 的长度为 0，读取遇到 EOF。新 inode 的
长度为 5，读取才会访问扇区 9。根目录项一直指向同一个 inode。

配套阅读可继续看《操作系统：设计与实现》第三版第 5 章 §5.3。阅读时对照数据位图、inode 和
数据扇区，找出「哪些块已用」及「这个文件用了哪个块」分别记在哪里。

## 2. 接口与作者实现任务

在 [disk_file.hpp](../../include/storage/disk_file.hpp) 声明
`tinyos::storage::write_empty_disk_file`，在 [disk_file.cpp](../../kernel/storage/disk_file.cpp)
实现。返回 `StorageErrorCode`，成功写入全部输入后返回 `StorageErrorCode::ok()`。
调用方提供同一设备解码成功的 `layout`、已经分配的 inode 编号，以及长度为 1–512 的
`source`。串行访问设备，调用前写回其他缓存的改动，读回时使用新缓存。

```cpp
StorageErrorCode write_empty_disk_file(
    BlockCacheIO io,
    const SuperblockLayout& layout,
    std::uint32_t inode_id,
    std::span<const unsigned char> source
) noexcept;
```

本批写入已经初始化的空普通文件，整个输入一次提交。之后再扩展覆盖、追加及 FD 接入。

1. **读取并验证目标 inode。** 检查读写回调、源长度和编号。用
   [disk_inode.cpp](../../kernel/storage/disk_inode.cpp) 的 `tinyos::storage::locate_disk_inode`
   找到表扇区与记录偏移。用本函数持有的 `BlockCache` 读整块表扇区，截出 32 字节，
   调用同文件的 `tinyos::storage::decode_disk_inode`。合法的空文件已有 `kind=1`，且
   `size_bytes=0`、`data_sector=0`；一个全零的记录会在类型校验时失败。保留这个表扇区缓冲区，
   提交时还要用它。
2. **在内存里准备数据位图与内容。** 确认 `layout.data_bitmap.sector_count == 1` 且
   `layout.data.sector_count` 在 1–4096。用单独的缓冲区读数据位图，交给
   [data_bitmap.cpp](../../kernel/storage/data_bitmap.cpp) 的 `tinyos::storage::allocate_data_bit`。
   成功取到的 `bit` 是数据区内的相对编号，设备扇区号为 `layout.data.start_sector + bit`。
   用一个全零的 512 字节数组准备扇区内容，把 `source` 复制到数组开头。
3. **写回三个扇区。** 按上表顺序把位图、数据、inode 表扇区交给
   [block_cache.cpp](../../kernel/storage/block_cache.cpp) 的 `tinyos::storage::BlockCache::write`，
   每次成功后调用 `BlockCache::flush`。最后一步在原表扇区缓冲区里改 inode 记录内的
   `[4, 8)` 和 `[8, 12)`，分别小端编码源长度与设备扇区号。样例里 inode 1 的记录从扇区内
   字节 32 开始，所以这两个字段在扇区内偏移 36 和 40。保留记录内其他字节、同扇区其余记录、
   根目录数据扇区及 inode 位图。

在 [error_code.hpp](../../include/storage/error_code.hpp) 增加
`storage_error::kOutOfDataSectors{-9}` 和 `storage_error::kFileNotEmpty{-10}`，类型为
`StorageErrorCode`。本批使用以下返回约定。

| 条件 | 返回值 |
| --- | --- |
| 回调缺失、输入长度超出 1–512、编号为 0 或超出 inode 表 | `storage_error::kInvalidArgument` |
| inode 记录解码失败，或数据位图、数据区容量不符合单扇区位图格式 | `storage_error::kCorruptMetadata` |
| 目标是合法的普通文件且已有内容 | `storage_error::kFileNotEmpty` |
| 校验位图容量并读到完整的位图后，所有有效位均已占用 | `storage_error::kOutOfDataSectors` |
| 扇区读、写或写回失败 | `storage_error::kIoError` |

写盘前的拒绝均保留整张镜像。提交阶段任一步失败便停止。若最后一次写回在改盘前失败，
已写回的占用位和数据扇区仍会保留，旧 inode 仍读到 EOF。底层写入返回失败时可能已经改盘，
后续以重新读盘为准。故障后的回收和掉电恢复留给后续批次。

## 3. 固定 P0 与验收镜像

协作者负责宿主和隔离 QEMU 验证。以 B42 原始镜像为基线，在副本中预置 B45 创建后的
`new → 1`。在测试镜像的空闲扇区 9 填入 `0xcc`，以便确认首次写入会清零数据扇区的剩余字节。

| P0 场景 | 通过条件 |
| --- | --- |
| 宿主 · 首次写入 | 返回 `ok()`，底层写入顺序为 `6 → 9 → 2`。整图与预期逐字节一致。新缓存经 B42 找到 `new → 1`，再经 B41 读到 5 字节，较大的目标缓冲区尾部保持原值。 |
| 宿主 · 拒绝覆盖 | 对已有 13 字节的 `hello`（inode 17）调用同一入口，返回 `kFileNotEmpty`，零写盘。 |
| QEMU · 写入并重启 | 可写探针从扇区 0 解码布局，调用入口写 inode 1，实际依次写 `6 → 9 → 2`，整图符合预期。退出后用另一次只读启动，先查 `new` 再读内容，实际依次读 `0 → 2 → 7 → 2 → 9`，返回同样的 5 字节，镜像逐字节不变。 |
| 既有回归 | `make test` 通过，默认启动和 B35 原探针继续运行。 |

P1 故障注入可让最后一次写回在改盘前失败，检查旧 inode 仍读到 EOF、数据位仍占用。也可填满
位图的 121 个有效位，检查返回 `kOutOfDataSectors` 且零写盘。

先执行 [B42 的 Python 镜像生成块](BATCH42_ROOT_DIRECTORY_LOOKUP.md#4-固定-p0-与验收镜像)，
取得 `$b42_fixture_dir/before.raw`。下面生成本批基线、QEMU 可写副本和独立预期镜像。

```bash
b46_fixture_dir=$(mktemp -d)
python3 - "$b42_fixture_dir/before.raw" "$b46_fixture_dir" <<'PY'
import struct
import sys
from pathlib import Path

directory = Path(sys.argv[2])
before = bytearray(Path(sys.argv[1]).read_bytes())
before[512] = 0x03
struct.pack_into("<I", before, 2 * 512 + 4, 96)
struct.pack_into("<8I", before, 2 * 512 + 32, 1, 0, 0, 0, 0, 0, 0, 0)
struct.pack_into("<28sI", before, 7 * 512 + 64, b"new", 1)
before[9 * 512:10 * 512] = b"\xcc" * 512

expected = bytearray(before)
payload = bytes.fromhex("54 00 4f 53 0a")
expected[6 * 512] = 0x07
expected[9 * 512:10 * 512] = payload.ljust(512, b"\x00")
struct.pack_into("<2I", expected, 2 * 512 + 36, len(payload), 9)
for name, image in (("before.raw", before), ("disk.raw", before), ("expected.raw", expected)):
    (directory / name).write_bytes(image)
PY
```

源文件现已接入构建。协作者使用两份隔离探针 ELF，沿用 B42 的挂盘参数，
将 `file` 指向 `$b46_fixture_dir/disk.raw`，首次指定 `readonly=off`，第二次指定
`readonly=on`。两次退出后分别用 `cmp "$b46_fixture_dir/expected.raw" "$b46_fixture_dir/disk.raw"`
核对整图。

```bash
make -j4 BLOCK_PROBE=1 CONSOLE_MODE=kdbg kernel/storage/disk_file.o
make test
```

## 4. 验收后的三道理解题

1. 位图给出 bit 2。若直接把 2 当成设备扇区写内容，会碰到盘上哪块结构？为什么 inode 要记录 9？
2. `source` 中间有一个 `0x00`，扇区尾部原本全为 `0xcc`。写回后，读取函数返回多少字节？
   文件内容和扇区尾部各有哪些字节，分别由长度字段和什么操作决定？
3. 扇区 6、9 都已写回，最后写扇区 2 的请求在改盘前失败。重启后按名查找与读取分别返回什么？
   下一次分配数据扇区时会怎样对待 bit 2？

## 5. 草稿审查（2026-11-24）

RV64 严格语法检查通过。作者已读取位图并用 `layout.data.sector_count` 调用分配器。
临时宿主探针确认，此时把 `source` 直接写到 `location.sector` 会在输入 5 字节时返回
`kIoError`、零写盘，在输入 512 字节时覆盖 inode 表扇区 2 并返回成功，位图仍为 `0x03`。
已有内容的 inode 17 返回 `kCorruptMetadata`，契约要求 `kFileNotEmpty`。

待按任务约定修正入口参数与容量校验，准备零初始化的数据扇区，按位图、内容、inode 表的
顺序分别写回。验收仍待作者完成核心逻辑后进行。

第二次检查。作者已加源长度校验和三处写回。RV64 严格语法检查通过。临时宿主探针确认，
位图写目标意外加上 bit 编号，样例误写扇区 8。输入 5 字节时只写 8 即返回 `kIoError`。
输入 512 字节时写 8、9、2 并误报成功，扇区 6 的位图仍为 `0x03`，inode 长度仍为 0，
新缓存读取返回 EOF。已有内容仍返回 `kCorruptMetadata`。修正时分别使用位图原扇区、补零的
完整数据扇区和修改过两个字段的 inode 表缓冲区。

第三次检查。作者修正三次写回及 inode 两字段。RV64 严格语法检查通过，宿主探针实写
6、9、2，整图符合预期。新缓存按名读回 5 字节，目标尾部哨兵保留。非空 inode 17 和越界
inode 64 仍都返回 `kCorruptMetadata` 且零写盘，待分别使用 `kFileNotEmpty`、
`kInvalidArgument`，并将数据区容量检查改到 `layout.data.sector_count`。

## 6. 固定 P0 验收（2026-11-24）

协作者对齐入口校验。无效参数和越界 inode 返回 `kInvalidArgument`，不支持的位图布局返回
`kCorruptMetadata`，合法但已有内容的文件返回 `kFileNotEmpty`。

- 宿主探针写入 `6 → 9 → 2`，整图逐字节符合预期。按名查找 `new` 得到 inode 1，
  B41 返回 5 字节并保留目标尾部。跳过写入的场景包括合法非空文件、越界 inode、空源、
  不支持的位图布局和有效位全满，均得到约定的错误码且零写盘。
- 宿主故障注入在最后一次写扇区 2 改盘前失败，返回 `kIoError`。位图和内容保留，
  新缓存用旧 inode 读到 EOF，目标缓冲区保持原样。
- 可写 QEMU 实际读 `0 → 2 → 6`、写 `6 → 9 → 2`。提交、归还、消费各 6，
  三次写的完成长度均为 1，正常退出后整图符合预期。独立只读 QEMU 实际读
  `0 → 2 → 7 → 2 → 9`，返回 5 字节 `54 00 4f 53 0a`，保留目标尾部和整张镜像。
- `make test` 的 3 项 CTest、B35 原探针、无盘启动和默认 `kdbg`、`user` 启动通过。

宿主记录见 `.cache/batch46-host.bQLupE8d/results.log` 和 `make-test.log`。QEMU 记录见
`.cache/batch46-qemu.MTkfM6Cm/results.json` 和 `source-audit.json`。引导探针只在隔离副本构建。

## 7. 三题原答与集中澄清（2026-11-24）

### 第 1 题 · 数据位号和设备扇区号

> 会碰到磁盘的标识符，第7扇区开始才是数据扇区，记录9就是从第七扇区 + 2 的到的应该在的地方

地址换算正确。位图索引相对数据区起点，设备扇区号为 `7 + 2 = 9`，inode 的
`data_sector` 记录设备扇区号。直接写设备扇区 2 会覆盖 inode 表首扇区，其中包括根 inode 0
和普通文件 inode 1。磁盘魔数位于设备扇区 0 的超级块。

### 第 2 题 · 文件长度、盘上补零和读取范围

> 5字节，剩下全是0

正确。文件长度是 5，读回 `54 00 4f 53 0a`，其中 `00` 也是数据。写回前用零初始化的
512 字节数组准备数据，扇区 9 的剩余 507 字节因此全零。读取到 8 字节的目标缓冲区时，
只覆盖前 5 字节，后 3 字节保持调用前的值。

### 第 3 题 · 最后一次写回失败

> 找不到也读不到，下次跳过2

B45 已经把 `new → inode 1` 写入根目录，所以重启查找仍返回 `0` 并取得编号 1。最后一次
写回在改盘前失败，inode 1 仍是有效空文件，`size_bytes=0`、`data_sector=0`。读取返回
`0` 表示 EOF，跳过扇区 9。跳过 bit 2 的判断正确。扇区 6 的位图早已写成 `0x07`，bit 2
仍占用。在样例初始条件下，没有其他分配时下一次会选 bit 3，对应设备扇区 10。
