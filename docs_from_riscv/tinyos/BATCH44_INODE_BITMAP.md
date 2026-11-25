# BATCH44 从 inode 位图分配编号

2026-11-23 交付任务。实现、固定 P0 和三道理解题均已收尾。

## 1. 由位图选出下一个空闲 inode

B43 能把一个预留槽初始化成空文件。运行时要创建文件，还需要从盘上识别哪些编号已经被占用。
**inode 位图**的第 `i` 位记录 inode `i` 的分配状态。B39 的数据位图用同一种位编码，
它的第 `i` 位对应数据区内第 `i` 个扇区。两种位图可以共用找零位的循环，各自用所属区域
的容量限定扫描范围。rCore 也用同一个位图分配算法管理两类资源。[rCore easy-fs 位图](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter6/2fs-implementation.html)

沿用 B42 的 128 扇区镜像。inode 表覆盖设备扇区 `[2, 6)`，每扇区 `512 / 32 = 16`
条记录。因此盘上一共能放 64 条 inode 记录，位图里只有位 `0..63` 有效。位 `0` 已经分给
根目录，位 `17` 和 `18` 也已设置。第一次分配返回 `1`，位图首字节从 `0x01` 变成
`0x03`。

1. 隔离副本中，`kernel/boot/private/boot_stages.cpp` 的 `boot_probe_block_read`
   在内核根页表生效后的 S 态运行。探针先用
   `kernel/storage/block_cache.cpp` 的 `tinyos::storage::BlockCache::read` 读取扇区
   0，再通过 `kernel/storage/superblock.cpp` 的 `tinyos::storage::decode_superblock`
   得到 inode 位图的位置和 inode 表的容量。
2. 探针读取 `layout.inode_bitmap.start_sector`，样例中是设备扇区 `1`，得到 512 字节
   的位图缓冲区。探针调用 `kernel/storage/data_bitmap.cpp` 新增的
   `tinyos::storage::allocate_inode_bit`，分配器只改缓冲区中的位 `1`，并输出编号 `1`。
3. 探针调用 `BlockCache::write` 和 `BlockCache::flush` 把改过的位图写回扇区 `1`。
   重新启动后从同一镜像读出位图，在内存副本再次调用分配器会选到编号 `2`。

分配得到的编号可在后续创建流程里交给 B43 初始化，然后把名字和编号写进根目录。本批验收
只写回 inode 位图。

## 2. 接口与作者实现任务

在 `include/storage/data_bitmap.hpp` 的 `tinyos::storage` 命名空间添加声明，
从 `storage/superblock.hpp` 取得 `SuperblockLayout`。实现在现有
`kernel/storage/data_bitmap.cpp`。调用方提供已通过超级块解码的 `layout`，以及从该设备 inode 位图所在扇区读出的
可写缓冲区。找到最小的空闲编号时置对应位，写 `out_inode_id`，返回 `0`。参数非法或没有空闲
位时返回 `-1`，位图和输出编号都保留原值。

```cpp
int allocate_inode_bit(
    std::span<unsigned char> bitmap,
    const SuperblockLayout& layout,
    std::uint32_t& out_inode_id
) noexcept;
```

1. **确定有效位数。** 位图缓冲区必须正好 512 字节，`layout.inode_bitmap.sector_count`
   必须等于 `1`。每扇区记录数可以写成 `512 / kDiskInodeRecordSize`，其中常量由
   `storage/disk_inode.hpp` 提供。用 64 位先计算 `layout.inode_table.sector_count`
   乘每扇区记录数，结果必须在 `1..4096`，通过后才转回 `std::uint32_t`。有效位数取决于
   inode 表里实际有多少槽，位图末尾剩下的位不参与分配。
2. **保护根目录编号。** 确认缓冲区长度后，检查 `(bitmap[0] & 1U) != 0`。位 `0` 如果没
   设置，说明位图与 B42 的根目录约定冲突，应返回 `-1`。
3. **复用 B39 的扫描。** 把 `tinyos::storage::allocate_data_bit` 中从低到高找零位、置位
   和写输出的部分提取成同文件的私有函数，例如 `allocate_first_free_bit`。给它传已验证的缓冲区
   和有效位数。原数据位图入口继续做原有检查，`free_data_bit` 保持原行为。新入口检查完成后
   复用同一个私有函数，得到的位号直接作为 inode 编号。

分配函数只修改传入的内存。隔离探针使用专用缓存，在写回成功后才报告本次分配成功。
如果写回失败，探针结束本次操作，后续判断以重新读出的磁盘位图为准。第二次启动只读镜像，
探针在新读出的内存副本试分配，观察原编号会被跳过。

作者只需改这两个位图文件。协作者负责宿主测试和隔离启动探针，现有 `BLOCK_PROBE=1` 已包含
位图对象。

```bash
make -j4 kernel/storage/data_bitmap.o
make test
make test-process
make -j4 BLOCK_PROBE=1 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=user
```

## 3. 固定 P0 与验收入口

| 场景 | 通过条件 |
| --- | --- |
| 宿主 · 最低空闲位 | B42 布局中根位已设置。连续分配返回 1、2，首字节依次变成 `0x03`、`0x07`，其余字节保持原样。 |
| 宿主 · 有效范围耗尽 | 64 个有效位都设为 1，编号为 64 的位保持为 0。分配返回 `-1`，位图和输出编号保留原值。 |
| 宿主 · 参数拒绝 | 511 字节缓冲区、布局声明两个 inode 位图扇区、inode 表长 257 个扇区、根位为 0，各自返回 `-1` 并保留位图和原输出。 |
| QEMU · 分配并写回 | 可写启动从原始样例选出 1，设备依次读 0、读 1、写 1，提交、归还、消费各为 3，完成长度依次是 513、513、1。正常退出后全镜像只变动字节 512，从 `0x01` 变成 `0x03`。 |
| QEMU · 独立读回 | 另一台 QEMU 只读挂载更新后的镜像，设备只读 0、1，探针从位图内存副本试分配得到 2，退出后镜像逐字节一致。 |
| 既有回归 | `make test` 含原 B39 用例，`make test-process` 通过。B35 原探针与默认 `kdbg`、`user` 启动通过。 |

直接用 [B42 镜像生成命令](BATCH42_ROOT_DIRECTORY_LOOKUP.md#4-固定-p0-与验收镜像)，使用原始
位图。隔离探针第一次以 `readonly=off` 挂载 `disk.raw`，正常退出后第二次用读回探针
以 `readonly=on` 挂载同一份镜像。宿主核对最终镜像：

```bash
python3 - "$b42_fixture_dir" <<'PY'
import sys
from pathlib import Path

directory = Path(sys.argv[1])
expected = bytearray((directory / "before.raw").read_bytes())
assert expected[512] == 0x01
expected[512] = 0x03
assert (directory / "disk.raw").read_bytes() == expected
PY
```

## 4. 验收后的三道理解题

1. inode 位图在扇区 `1`，首字节原为 `0x01`。第一次分配为什么返回编号 `1`？
   这个编号交给 B40 定位时，对应哪个表扇区、哪个字节偏移？
2. 位图的前 64 位全都为 1，编号为 64 的位为 0。为什么扫描不会选中编号 64？如果输出原来是 99，
   返回时它是什么？
3. 写入启动回报编号 `1` 已写回。只读启动在内存副本中试分配出 `2`。如果此时退出，
   下次仍从同一镜像重新读位图，会看到位 `2` 处于什么状态？哪一步决定这个结果？

## 5. 实现与固定 P0 结果（2026-11-23）

### 首轮草稿

RV64 对象编译通过。已提取两个入口共用的扫描函数，inode 数量校验正确。调用扫描时仍传
`layout.data.sector_count`，需要换成已经校验过的 `inode_count`。宿主探针将 64 个有效位
全部置 1 后，当前草稿仍返回成功、选出编号 64，并把 `bitmap[8]` 改成 `0x01`。修正后应返回
`-1`，保留位图与原输出编号。根位重复检查可去掉。固定 P0 待复验。

### 修正后复验

作者将共用扫描函数的上限改为已校验的 `inode_count`，根位只检查一次。协作者接入宿主用例，
并在隔离副本中验证位图写回。两个探针各自使用新建缓存。

- 宿主新增 3 组测试，覆盖 8 次分配。连续选出 1 和 2，有效位全满时保留零填充与原输出，
  非法参数和根位为零时也保持原值。原 B39 测试通过。全套 171 个宿主用例、3 项 CTest 通过。
- 可写 QEMU 选出编号 1，真实轨迹是读 0、读 1、写 1。提交、归还、消费各 3 次，完成长度
  为 `513、513、1`。正常退出后整张镜像只有字节 `512` 从 `0x01` 变成 `0x03`。
- 独立只读 QEMU 只读 0、1，在内存副本试分配编号 2，首字节为 `0x07`。正常退出后镜像逐字节
  不变，盘上首字节仍为 `0x03`。B35 挂盘、无盘和默认 `kdbg`、`user` 启动通过，
  五次隔离构建无告警。27 项进程回归通过。

宿主日志见 `.cache/batch44-host.d3j8i4ll/test.log`。QEMU 结果见
`.cache/batch44-qemu.gk1p_j_n/results.json`，输入文件核对见同目录 `source-audit.json`。
进程回归见 `.cache/process-regression/20261123-205742-3/results.json`。

## 6. 三题原答与集中澄清（2026-11-23）

### 第 1 题 · 位图位置和 inode 记录位置

> 因为bitmap[0] & 1 != 0，所以i = 0被跳过了，扇区1，偏移32

位图在设备扇区 1。首字节 `0x01` 已设置位 0，扫描会跳过根编号，选出编号 1。
定位 inode 记录时使用 inode 表的起始扇区 2。编号 1 的表内扇区偏移为 `1 / 16 = 0`，
槽号为 `1 % 16 = 1`，所以它的记录在设备扇区 2，扇区内字节偏移 32。

### 第 2 题 · 有效位全满

> 会选种64，如果原先是99，那么之后就是out_bit = 64

inode 表有 4 个扇区，每扇区 16 个槽。循环只访问编号 0 到 63，因而位 64 的值不影响结果。
有效位全满时函数返回 `-1`，输出仍为原来的 99，整个位图保持原样。

### 第 3 题 · 内存试分配和磁盘写回

> 0，直接退出没有flush把内容写盘

磁盘位 2 仍为 0，盘上首字节仍为 `0x03`。只读探针仅修改传给分配函数的局部数组，
把副本首字节改成 `0x07`。探针没有调用 `cache.write()` 将副本交给缓存，因此缓存也
没有位 2 的变更可供 `flush()` 写回。可写探针先将修改交给缓存，再显式写回，所以位 1
能在重启后读到。
