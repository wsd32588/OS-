# BATCH42 从根目录按文件名查找 inode

2026-11-22 交付任务。2026-11-23 实现、固定 P0 和三道理解题均已收尾。

## 1. 从 `hello` 读到 13 字节

B41 的读取函数要求调用方已经知道 inode 编号。B42 让内核先从磁盘根目录里查到这个编号。
**目录项**是存在目录数据区里的一条记录，把一个名字关联到一个 inode 编号。本批约定根目录的
inode 编号是 `0`，目录数据最多一个扇区。调用方传入单个名字 `hello`，查到编号后可调用
已有的普通文件读取入口。

1. `kernel/boot/private/boot_stages.cpp` 的 `boot_probe_block_read` 在隔离副本的 S 态运行，
   此时内核根页表已生效。探针先用
   `kernel/storage/block_cache.cpp` 的 `tinyos::storage::BlockCache::read` 读扇区 0，
   调用 `kernel/storage/superblock.cpp` 的 `tinyos::storage::decode_superblock` 得到布局。
2. 探针调用 `kernel/storage/disk_directory.cpp` 的 `tinyos::storage::lookup_root_file`。
   查找函数用 `kernel/storage/disk_inode.cpp` 的 `tinyos::storage::locate_disk_inode`
   算出根 inode 在扇区 2、字节偏移 0，从读出的扇区中截取 32 字节，交给同文件新增的
   `tinyos::storage::decode_disk_directory_inode`。它解出根目录长 64 字节，内容在扇区 7。
3. 查找函数读扇区 7，只扫描前 64 字节的两条目录项。第一条是 `hello-old → 18`，第二条
   是 `hello → 17`。完整比较名字后，它把编号 17 交给探针。
4. 探针把编号 17 传给 `kernel/storage/disk_file.cpp` 的 `tinyos::storage::read_disk_file_at`。
   B41 读取扇区 3 的 inode，再读取扇区 8 的数据，交付 13 字节。

配套阅读《操作系统：设计与实现》第三版第 5 章 §5.2「目录」，留意目录如何把名字关联到文件记录。
可以对照 rCore 的 `DirEntry` 和 `find_inode_id` 看同一件事。[出版社目录](https://www.informit.com/store/operating-systems-design-and-implementation-9780131429383) · [rCore easy-fs](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter6/2fs-implementation.html)

## 2. 磁盘格式

超级块版本和 B40 的 32 字节 inode 布局沿用原样。inode 的 `kind` 新增 `2` 表示目录，
`1` 仍表示普通文件。目录的 `size_bytes` 必须在 `0..512` 内并且是 32 的倍数。
空目录的 `data_sector` 必须是 0，非空目录的数据扇区号必须落在布局的数据区。

每条目录项固定为 32 字节，按下表解码。目录的 `size_bytes / 32` 决定扫描条数。

| 目录项内字节偏移 | 字段 | 规则 |
| --- | --- | --- |
| `0..27` | 文件名字段 | 1 至 27 个名字字节，接一个 NUL（`0x00`），该字段剩余字节全为零。名字中不能有 `/`，保留名 `.` 和 `..` 禁用。 |
| `28..31` | 目标 inode 编号 | 4 字节小端整数。命中时要求编号非零且落在 inode 表范围内。 |

目录采用连续记录，镜像制作者保证名字唯一。查询按字节精确区分大小写。扫描遇到非法名字字段时
返回错误，命中第一条完整匹配的记录就停止。目标 inode 的类型与内容由后续 B41 读取验证。
B42 只支持从根目录读取目录项，路径分段、目录创建和展开子目录留给后续批次。

## 3. 接口与作者实现任务

### 扩展现有 inode 解码

在 `include/storage/disk_inode.hpp` 的 `tinyos::storage` 命名空间声明以下常量和入口，
在 `kernel/storage/disk_inode.cpp` 实现解码。
两个解码入口共用记录长度、字段、保留字节及数据扇区检查。可以把现有解码体移到同文件的私有
函数，由调用方传入期望的 `kind`。老入口继续要求 `kind = 1`，新入口要求 `kind = 2`，
并额外检查目录长度是 `kDiskDirectoryEntrySize` 的倍数。两个入口沿用 B40 的返回值，
所有检查成功后才写 `out`。

```cpp
inline constexpr std::size_t kDiskDirectoryEntrySize = 32;

int decode_disk_directory_inode(
    std::span<const unsigned char> record,
    SectorRange data_range,
    DiskInode& out
) noexcept;
```

### 实现根目录查找

在 `include/storage/disk_directory.hpp` 声明 `tinyos::storage::lookup_root_file`，
在 `kernel/storage/disk_directory.cpp` 实现。调用方提供从同一个设备成功解码的 `layout`
和该设备的 `cache`。查找成功返回 `0` 并写出目标编号。查无此名、格式不合法和读取失败均
返回 `-1`，调用方的 `out_inode_id` 保持原值。

```cpp
#pragma once

#include <cstdint>
#include <span>

#include "storage/block_cache.hpp"
#include "storage/superblock.hpp"

namespace tinyos::storage {

int lookup_root_file(
    BlockCache& cache,
    const SuperblockLayout& layout,
    std::span<const char> name,
    std::uint32_t& out_inode_id
) noexcept;

}
```

1. **验证查询名。** 查询 span 只包含名字字节，例如 `std::span<const char>{"hello", 5}`。
   空名、超过 27 字节、内含 NUL 或 `/`，以及 `.`、`..`，在读盘前拒绝。
2. **读根 inode。** 用 B40 定位编号 0，经缓存读整扇区，再截取 32 字节，用目录入口解码。
   解码失败或目录为空时，查找返回 `-1`，跳过目录内容读取。
3. **查找目录项。** 经同一个缓存读取根 inode 的 `data_sector`。可以复用存放 inode
   表扇区的 512 字节局部数组。只扫描目录长度指明的完整记录，先在 28 字节字段内确认
   名字合法，再比较长度和各字节。比较时把查询中的 `char` 转为 `unsigned char`，
   保持逐字节比较的语义。前缀相同而长度不同的记录继续跳过。
4. **交付 inode 编号。** 名字匹配时，从目录项字节偏移 28 解出 4 字节小端编号。拒绝编号 0，
   并用 `locate_disk_inode` 检查编号是否落在表内。定位只计算位置，成功后直接写输出编号。
   查找函数到此完成，探针随后用 B41 读取目标记录及数据。位图归属校验留到后续批次。
   小端解码可参考 `disk_inode.cpp` 的私有函数 `read_u32_le`，先将各字节转换为
   `std::uint32_t` 再移位。

作者负责这两个入口。协作者负责 `BLOCK_PROBE=1`、宿主测试及隔离 QEMU 探针接线。
前一条命令可在写完后单独编译两个对象，其余命令在接线后用于验收。

```bash
make -j4 kernel/storage/disk_inode.o kernel/storage/disk_directory.o
make test
make test-process
make -j4 BLOCK_PROBE=1 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=user
```

## 4. 固定 P0 与验收镜像

宿主测试用已解码的布局，每个场景创建新缓存并预填 `out_inode_id`。

| 场景 | 通过条件 |
| --- | --- |
| 宿主 · 命中 | 查 `hello` 跳过第一条 `hello-old`，返回 0、输出 17，底层只读 2、7。 |
| 宿主 · 未命中或无效输入 | 查 `hell` 返回 `-1`，只读 2、7。查 `/hello` 返回 `-1`，无设备访问。空目录返回 `-1`，只读 2。三种都保留输出。 |
| 宿主 · 坏记录或 I/O 失败 | 根 inode 类型为 1 或长度为 33，返回 `-1`，只读 2。把 `hello` 的编号改成 64、把第一个名字字段填满为非零字节，或让读 7 失败，均返回 `-1`，只读或尝试读 2、7。输出保持。B40、B41 仍拒绝把目录 inode 当普通文件。 |
| QEMU · 按名字读磁盘文件 | 探针查 `hello` 得到 17，再经 B41 读出样例的 13 字节，目标尾部 3 个哨兵字节保留。实际 VirtIO 依次读 0、2、7、3、8，提交、归还、消费各为 5，完成长度均为 513。正常继续启动，退出后整张只读镜像逐字节一致。 |
| 既有回归 | `make test`、`make test-process` 通过。默认 `kdbg`、`user` 启动到提示符，B35 原探针读出原图案。 |

下面的命令从零生成样例。沿用 B41 的文件内容和布局，新增根目录、两条目录项和一个空文件。
只在隔离副本接上 B42 探针后运行 QEMU，正式 B35 探针继续使用它原来的图案镜像。

```bash
b42_fixture_dir=$(mktemp -d)
python3 - "$b42_fixture_dir" <<'PY'
import struct
import sys
from pathlib import Path

directory = Path(sys.argv[1])
image = bytearray(128 * 512)
struct.pack_into("<7I", image, 0, 0x31534f54, 1, 128, 1, 4, 1, 121)
image[512] = 0x01
image[512 + 2] = 0x06
image[6 * 512] = 0x03
struct.pack_into("<3I", image, 2 * 512, 2, 64, 7)
struct.pack_into("<3I", image, 3 * 512 + 32, 1, 13, 8)
struct.pack_into("<3I", image, 3 * 512 + 64, 1, 0, 0)
struct.pack_into("<28sI", image, 7 * 512, b"hello-old", 18)
struct.pack_into("<28sI", image, 7 * 512 + 32, b"hello", 17)
payload = bytes.fromhex("00 01 02 03 04 05 06 7f 80 fe ff 2a 0a")
image[8 * 512:9 * 512] = payload + bytes([0xcc]) * (512 - len(payload))
(directory / "disk.raw").write_bytes(image)
(directory / "before.raw").write_bytes(image)
PY
qemu-system-riscv64 -machine virt -m 128M -nographic -bios default \
    -kernel kernel.elf -global virtio-mmio.force-legacy=false \
    -drive if=none,format=raw,readonly=on,id=b42disk,file="$b42_fixture_dir/disk.raw" \
    -device virtio-blk-device,drive=b42disk,bus=virtio-mmio-bus.0 \
    -trace 'enable=virtio_blk_handle_*'
cmp "$b42_fixture_dir/before.raw" "$b42_fixture_dir/disk.raw"
```

## 5. 验收后的三道理解题

1. 样例查 `hello` 时，给出从读取超级块到拿到实际文件内容的设备扇区顺序。哪个扇区的记录把
   文件名和 inode 编号关联起来？B41 从哪个记录知道文件内容在哪？
2. 假设根 inode 的长度仍是 64，扇区 7 的第三条记录碰巧也写着 `lost → 17`。布局已经解码，
   查找函数收到 `lost` 时应该读哪些扇区、返回什么？哪个值决定了第三条记录的范围？
3. `hello` 的目录项名字合法，但编号改成了 64。inode 表覆盖 `[2, 6)`，每扇区有 16 条
   记录。查找函数在哪一步拒绝，是否还要向块缓存读一个目标 inode 扇区，旧输出会怎样？

## 6. 实现与固定 P0 结果（2026-11-23）

### 首轮草稿

目录 inode 和目录查找两个对象均通过 RV64 编译。根 inode 的定位、读取和类型解码已接通。
待修正以下行为后再做固定 P0：

1. 解码时用 `disk_out.size_bytes` 检查目录长度是否为 32 的倍数。inode 记录自身固定为 32 字节。
2. 查找函数用解码得到的目录长度和扇区号继续读取。只对空目录提前结束，样例的 64 字节和扇区 7
   由镜像决定。
3. 目录扇区读取成功后，以 32 字节为步长截取目录项。逐条检查名字字段并完整比较，命中后才解码
   该条的编号。当前误将 32 字节记录交给 `decode_superblock`，会直接返回 `-1`。
4. 查询名和目录项名都按第 2、3 节检查，包含对保留名 `.` 和 `..` 的拒绝。

### 第二轮复查

RV64 两对象再次编译通过。宿主探针确认目录长度 33 返回 `-1` 并保留原输出。
样例常量和多余的超级块解码调用已移除。当前读完目录扇区后仍直接从原 `record` 视图解码编号，
该视图覆盖复用缓冲区的前 32 字节。因此查 `hello` 和 `missing` 都会误返回 inode 18。
待在目录扇区中逐条切分并匹配名字，命中后从当前目录项解码编号，扫完未命中则返回 `-1`。

### 名字匹配复查

RV64 编译通过。宿主探针确认样例的 `hello` 得到 inode 17，`missing` 返回 `-1` 并保留
输出。名字格式仍待补齐。带 `/` 或非零填充的前置目录项被跳过，查找仍成功。合法名字 `a.`
被末尾点号检查误拒。应在比较前验证每条扫描到的目录项，查询名中的 `.` 和 `..` 在 I/O 前拒绝。

### 修正后复验

作者完成根 inode 解码、按名查找和输出编号。按作者授权，协作者补完查询名及目录项名校验。
查询名在 I/O 前校验。每条目录项先校验名字及零填充，再比较名字，合法的 `a.` 可以命中。
协作者接入 `BLOCK_PROBE=1` 对象和宿主测试，B42 探针接在隔离副本。

- 新增 4 组宿主测试，覆盖 16 个查找场景和 2 个 B40/B41 兼容性调用。确认前缀未命中、
  保留名提前拒绝、坏目录项和 I/O 失败保持输出。全套 165 个宿主用例、3 项 CTest 通过。
- 真实 QEMU 查 `hello` 得到 inode 17，读出 13 字节。16 字节目标的尾部仍是
  `a5 a5 a5`。VirtIO 依次读取扇区 0、2、7、3、8，提交、归还、消费各 5 次，
  五项完成长度均为 513。QEMU 到提示符后正常退出，整张只读镜像逐字节一致。
- 正式 B35 挂盘和无盘探针通过，默认 `kdbg`、`user` 构建无告警并到提示符。
  `make test-process` 通过 27 项。

宿主日志见 `.cache/batch42-host.goZ56JnJ/test.log`。隔离 QEMU 结果和源码一致性核对见
`.cache/batch42-qemu.98o3w1rh/results.json` 与同目录的 `source-audit.json`。
进程回归见 `.cache/process-regression/20261123-005930-3/results.json`。

## 7. 三题原答与集中澄清（2026-11-23）

### 第 1 题 · 从文件名到磁盘内容

> 7，8，7，0

设备读取顺序是 `0 → 2 → 7 → 3 → 8`。扇区 0 的超级块给出 inode 表布局。
扇区 2 的根 inode 给出目录数据扇区 7。扇区 7 的目录项把 `hello` 关联到 inode 17。
扇区 3 内的 inode 17 给出文件长度 13 和数据扇区 8，最后从扇区 8 交付 13 字节。

### 第 2 题 · 目录内容边界

> 找不到，读2，7

布局已解码且缓存为空时，只读根 inode 所在的扇区 2 和目录数据所在的扇区 7。
根 inode 的 `size_bytes = 64` 将扫描限制在 `[0, 64)` 的两条记录。
`lost` 从偏移 64 开始，查找返回 `-1` 并保留输出编号。

### 第 3 题 · 目标编号越界

> 校验编号的时候，都不会

命中名字后，`locate_disk_inode` 用 `64 / 16 = 4` 检查表内扇区偏移。
表长为 4，合法偏移为 0 到 3，所以定位返回 `-1`。查找函数没有读取目标 inode 的扇区，
也尚未写入 `out_inode_id`，调用方的旧编号保持原值。
