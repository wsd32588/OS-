# BATCH45 在根目录创建空文件

2026-11-23 作者完成实现并通过固定 P0 验收。2026-11-24 归档三道理解题。

## 1. 让 `new` 在重启后仍然能查到

B44 能选出空闲 inode，B43 能把预留槽写成一个空文件 inode，B42 能按目录项查名字。本批把
这三步串起来。在已经有一个目录扇区的根目录里追加一条记录，让新文件在重启后也能按名查到。
样例沿用 B42，根目录已经有 `hello-old` 和 `hello`，这次创建 `new`。

| 修改顺序 | 样例里的设备扇区 | 修改内容 |
| --- | --- | --- |
| 1 | `1` | inode 位图设置位 1，预留 inode 1 |
| 2 | `2` | 初始化 inode 1，类型为普通文件，长度和数据扇区字段均为 0 |
| 3 | `7` | 在偏移 64 写入 `new → 1` |
| 4 | `2` | 把根 inode 的目录长度从 64 改成 96 |

B42 查找只扫描根 inode 的长度以内。写入扇区 7 后，`new` 仍在扫描范围之外。最后一次写回
把根目录的有效范围扩到 96 字节，`new` 才会被查到。用新启动的 QEMU 读取时，
`lookup_root_file` 得到编号 1，`read_disk_file_at` 返回 EOF。

配套阅读《操作系统：设计与实现》第三版第 5 章 §5.3。可以带着一个问题看磁盘元数据：
创建空文件时，位图、inode 和目录项各保存什么？[出版社目录](https://www.informit.com/store/operating-systems-design-and-implementation-9780131429383)

## 2. 接口与作者实现任务

在 `include/storage/disk_directory.hpp` 的 `tinyos::storage` 命名空间声明以下入口，
在 `kernel/storage/disk_directory.cpp` 实现：

```cpp
int create_empty_root_file(
    BlockCacheIO io,
    const SuperblockLayout& layout,
    std::span<const char> name,
    std::uint32_t& out_inode_id
) noexcept;
```

调用方提供同一设备成功解码的布局，串行访问设备，调用期间由本函数和 B43 使用各自的局部缓存。
旧缓存需要已写回，后续验证使用新缓存。名字沿用 B42 的规则。根目录必须已有自己的数据扇区并
能再容纳一个 32 字节目录项。为首次写入的根目录分配数据扇区留给后续批次。

### 写盘前先验证

1. `create_empty_root_file` 检查读写回调和 `is_valid_name(name)`。用
   `kernel/storage/disk_inode.cpp` 的 `tinyos::storage::locate_disk_inode` 定位根 inode 0，
   读取所在扇区，调用同文件的 `tinyos::storage::decode_disk_directory_inode` 得到目录长度和
   数据扇区。根目录长为 0 或剩余不足 32 字节时拒绝。
2. 读整张目录数据扇区，在有效范围里检查 `name`。把
   `kernel/storage/disk_directory.cpp` 的 `tinyos::storage::lookup_root_file` 中已有的
   目录项扫描提成同文件的私有函数。用三个结果表达命中、未找到、格式错误。命中时同时给出
   编号。B42 入口继续用原有规则检查命中的编号，保持原来成功和失败的返回值。
   创建入口只有收到「未找到」才继续，重名和坏目录项均返回 `-1`。直接用
   `lookup_root_file` 的 `-1` 判断是否可创建，会把读盘或格式错误也当成缺少这个名字。
3. 读 inode 位图扇区，用 `kernel/storage/data_bitmap.cpp` 的
   `tinyos::storage::allocate_inode_bit` 在本地副本里选编号。用 `locate_disk_inode`
   定位该编号并读表扇区，确认目标的 32 字节全零。到这里所有修改都还在内存。

### 按顺序写回

1. 用 `kernel/storage/block_cache.cpp` 的 `tinyos::storage::BlockCache::write` 和
   `tinyos::storage::BlockCache::flush` 写回修改后的 inode 位图。调用
   `kernel/storage/disk_file.cpp` 的 `tinyos::storage::initialize_empty_file_inode`
   初始化并持久化已经预留的编号。
2. **重新读取根 inode 所在的表扇区**，准备更新长度。样例中根 inode 0 和目标 inode 1
   都在扇区 2。此时读出的扇区已经包含 B43 写入的 inode 1，后续整扇区写回要保留它。
   可以用同一个 512 字节数组先检查目标槽，再重新读取根 inode 所在的扇区。
3. 在目录数据的原 `size_bytes` 偏移取一条可写的 32 字节目录项。清零这一条，复制名字
   到开头，最后 4 字节写入小端 inode 编号。将目录扇区整块写回并 `flush()`。
4. 把刚重新读取的根 inode 记录中偏移 `4..7` 的长度字段写成
   `旧长度 + kDiskDirectoryEntrySize`，仍用 32 位小端编码。写回根 inode 表扇区并
   `flush()`，成功后才赋值 `out_inode_id` 并返回 0。

可用一个文件私有的小端写入函数处理目录项编号和根目录长度，逐字节将
`(value >> (8 * i)) & 0xffU` 写到字段的第 `i` 个字节。

任一步失败都返回 `-1` 并保留 `out_inode_id`。写盘前的拒绝不会修改镜像。提交阶段
遇到错误就停止，先前已写回的占用位或记录可能保留。目录长度保持旧值时，追加位置的字节
仍在查找范围之外。如果底层在写请求提交后报错，后续以重新读盘为准。失败预留的回收和
掉电恢复留给后续批次。

作者负责上述两个目录文件。协作者负责宿主测试和隔离 QEMU 探针，目录对象已接在
`BLOCK_PROBE=1` 的构建分支。

```bash
make -j4 kernel/storage/disk_directory.o
make test
make test-process
make -j4 BLOCK_PROBE=1 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=user
```

## 3. 固定 P0 与验收入口

沿用 [B42 镜像生成命令](BATCH42_ROOT_DIRECTORY_LOOKUP.md#4-固定-p0-与验收镜像)。
可写探针创建 `new`，正常退出后以只读方式将同一镜像挂载到独立读回探针。探针在 S 态从
超级块解码布局，分别调用本批创建入口和 B42/B41 的查找、读取入口。

| 场景 | 通过条件 |
| --- | --- |
| 宿主 · 创建成功 | `new` 返回编号 1，写扇区的顺序为 1、2、7、2。用新缓存可找到 `new → 1` 并读到 EOF，`hello` 仍返回原 13 字节。整图仅有下方预期改动。 |
| 宿主 · 写前拒绝 | 重名 `hello`、根目录空或已满、inode 位图有效位全满、目标记录非零或目录项名字字段损坏，都返回 `-1`，保留原输出、零写盘。 |
| 宿主 · 发布前失败 | 让最后一次写扇区 2 的回调在改盘前失败。发现错误后停止，结果 `-1` 且输出不变。新缓存看见根目录长度仍为 64，查不到 `new`，之前已写入的预留位、空 inode 和目录扇区尾部记录仍在。 |
| QEMU · 写入后重启 | 可写启动返回 inode 1，真实 VirtIO 写扇区顺序为 `1 → 2 → 7 → 2`，四次写完成长度均为 1。退出后整图符合下方预期。新启动只读同一镜像，依次读 `0 → 2 → 7 → 2`，查 `new` 得到 1，再读该空文件返回 EOF，保留目标缓冲区和整图。 |
| 既有回归 | `make test`、`make test-process` 通过。B35 原探针与默认 `kdbg`、`user` 启动通过。 |

使用 B42 挂盘命令，可写启动设置 `readonly=off`，独立读回启动设置 `readonly=on`。
用下面的脚本比较原始样例和写过的整张镜像：

```bash
python3 - "$b42_fixture_dir" <<'PY'
import struct
import sys
from pathlib import Path

directory = Path(sys.argv[1])
expected = bytearray((directory / "before.raw").read_bytes())
expected[512] = 0x03
struct.pack_into("<I", expected, 2 * 512 + 4, 96)
struct.pack_into("<8I", expected, 2 * 512 + 32, 1, 0, 0, 0, 0, 0, 0, 0)
struct.pack_into("<28sI", expected, 7 * 512 + 64, b"new", 1)
assert (directory / "disk.raw").read_bytes() == expected
PY
```

## 4. 验收后的三道理解题

1. 扇区 7 已经写入 `new → 1`，根 inode 的长度还为 64。此时用新缓存查 `new`，
   查找会扫描到它吗？哪一次写回使它进入查找范围？
2. 样例里的 inode 0 和 1 都在扇区 2。B43 已写好 inode 1。如果现在用操作开始时读来的扇区 2
   副本更新根长度并写回，重启后查 `new` 会得到什么？再用 B41 读取会得到什么？
3. 底层在最后一次写扇区 2 前注入失败。函数返回 `-1`，新缓存随后查 `new`。
   这时位图里的位 1 可以重新分配吗？前面哪一步决定了它的状态？

## 5. 验证记录（2026-11-23）

- 宿主实验创建 `new → 1`，写扇区顺序为 `1 → 2 → 7 → 2`，整图与预期一致。新缓存读到
  `new` 的 EOF，`hello` 仍有 13 字节。六个写前拒绝均零写盘。注入第四次写失败后，前三次写入
  保留，根目录长度仍为 64，查不到 `new`，输出编号保持原值。RV64 严格编译检查、3 项 CTest
  和 27 项进程回归通过。
- 两次隔离可写启动使用原版 VirtIO 驱动，均在第 8 个请求（将新 inode 写到扇区 2）返回失败。
  第二次停止虚拟机读取内存时，提交、设备归还、驱动消费计数分别为 `8/8/7`，状态字节为 `0`，
  `g_ready` 已清零。设备最终写入了新 inode，目录项和根长度均未写入。
- 对照当前仓库与原隔离构建的 126 个输入，内容一致。原版可写内核使用 3 张全新镜像复跑，
  3 次均在相同请求失败，均得到 `8/8/7`、状态 `0`、`g_ready=0`。每张镜像均仅改动字节
  512 和 1056，分别属于 inode 位图和新 inode。证据见 `.cache/batch45-stock-retry.9vwcfoh8/summary.json`。
- 隔离计时探针保留 10 万轮上限，在返回前打印已捕获的索引和状态。三次均读到实际索引 7、
  预期索引 8、状态 `0xff`，轮询耗时为 6405、5372、5084 tick（10 MHz，约 0.51–0.64 ms）。
  用原版驱动关闭 QEMU 请求跟踪后再跑三次，仍全部复现。日志见 `.cache/batch45-poll-timing.lxfeB5Fj/`。
  这组实验记录了客体超时点。宿主后端延迟的后续定位见第 6 节。
- 诊断对照只在隔离写探针把驱动轮询上限由 10 万临时提高到 1000 万。虚拟机成功创建 `new → 1`，
  收到和消费 11 个请求，4 次写分别落在 `1 → 2 → 7 → 2`，完成长度均为 1，镜像恰好改动
  7 个字节。独立只读启动使用原驱动，实际读 `0 → 2 → 7 → 2`，查到 `new → 1` 并读到 EOF，
  保留目标缓冲区与整张镜像。B35 原探针、无盘及默认 `kdbg`、`user` 启动也通过。

这一轮的原版驱动写入验收失败，正式修复后的复验见第 7 节。诊断记录见 `.cache/batch45-qemu.Fgn64mx5/stock-timing.log`，
延长轮询后的完整结果见同目录 `results.json`，进程回归见
`.cache/process-regression/20261123-231625-3/results.json`。探针及轮询变更仅存在于隔离构建，
工作区内核源码未修改。

## 6. 第 8 个请求的宿主写后同步延迟

原版内核和同样的镜像内容，对照结果如下。时间为第 8 个请求从 QEMU 开始处理扇区 2 的写操作，到准备更新 `used.idx`。

| 镜像与配置 | 结果 | 第 8 个请求耗时 |
| --- | --- | --- |
| ext4，默认配置 | 4 次超时 | 2.49–9.92 ms |
| ext4，关闭 `ioeventfd` | 超时 | 2.91 ms |
| tmpfs，保留同步 | 3 次通过，整图符合预期 | 0.10–0.14 ms |
| ext4，诊断用 `cache=unsafe` | 通过，第二个线程池任务消失 | 0.055 ms |

QMP 观察到设备有效缓存设置为 `writeback=false`。当前客体只接受低页 RO 特性，QEMU 在未协商
WCE/CONFIG_WCE 时关闭写回缓存，块后端为写请求加 `BDRV_REQ_FUA`。trace 中扇区 2 的写入
任务提交到回调约 0.03–0.06 ms，后续第二个任务在默认 ext4 配置为 2.40–9.78 ms。
源码、`0x18`/`0x8` 标志对照以及 `no-flush` 单变量实验共同将延迟定位到 FUA 的写后同步阶段。
第 8 个请求是第二次写，且为轨迹里首次发起后端同步任务的请求。上游 `write_gen` 在写请求收尾
时推进，而 flush 会在已同步代数等于当前代数时跳过实际同步，与第一次写没有第二个任务的现象吻合。
`thread_pool_complete_aio` 记在完成回调里，时间包含排队、宿主任务和回调调度，本机未单独测量
`fdatasync` 系统调用耗时。`cache=unsafe` 仅用在测试镜像上作对照。

上游依据见 [VirtIO 块特性协商](https://github.com/qemu/qemu/blob/v10.2.1/hw/block/virtio-blk.c#L1178)、
[块后端 FUA 标志](https://github.com/qemu/qemu/blob/v10.2.1/block/block-backend.c#L1334)、
[FUA 的 flush 回退](https://github.com/qemu/qemu/blob/v10.2.1/block/io.c#L992) 和
[flush 代数检查](https://github.com/qemu/qemu/blob/v10.2.1/block/io.c#L2829)。
本机 trace 和汇总见 `.cache/batch45-qemu-trace.igj_7x8n/timing-summary.json` 所在目录。

## 7. 按时间限制等待后的复验

`tinyos::drivers::submit_block_request` 在通知设备前读现有的 `timer_read_time()`，以 `time` CSR
计算经过的 tick。当前 QEMU virt 平台用 10 MHz，共用 `TINYOS_TIMEBASE_HZ`，等待期限为 1 秒。
收到完成即退出轮询。超时且完成索引仍未推进时标记设备不可提交，继续保留静态请求内存，供可能迟到的 DMA。

- 原 ext4 配置三次新镜像写入与对应的只读重启均通过。实写 `1 → 2 → 7 → 2`，四次写完成长度
  均为 1，提交、归还、消费各 11 次。镜像只改动预期的 7 字节。只读重启读 `0 → 2 → 7 → 2`，
  查到 `new → 1`，返回 EOF，目标缓冲区及整图不变。
- 在隔离内核省略 MMIO 通知，10,002,263 tick 后返回失败，提交、归还、消费为 `1/0/0`。后续读写
  均被拒绝，读目标和磁盘未改变。该注入仅用于测试。
- `make test` 的 3 项 CTest、`make test-process` 的 27 项检查、B35 原探针、无盘启动及两种默认
  控制台启动均通过。

QEMU 证据见 `.cache/batch45-deadline.QZsmDB6t/results.json`、同目录 `ext4-repeat-1/`、
`ext4-repeat-2/` 及 `source-audit.json`。进程回归见 `.cache/process-regression/20261123-235642-3/results.json`。

另用发行版 `qemu-io` 10.2.1 在新建 64 KiB raw 文件上顺序执行 `write -f -P 17 512 512` 和
`write -f -P 34 1024 512`，记录 `bdrv_co_pwritev_part` 和 `thread_pool_*_aio`。第一次写返回
前只提交一次线程池任务，第二次提交两次。证据见 `.cache/qemu-fua-io.WGhOZAmS/run.log`。
QEMU 开发者已讨论 [FUA 写入代数更新晚于同步](https://www.mail-archive.com/qemu-devel%40nongnu.org/msg1165535.html)。
该复验只确认本机版本的同步任务差异和正常关机后的读回，未验证掉电行为或最新上游版本。

## 8. 三题原答与集中澄清（2026-11-24）

### 第 1 题 · 名字何时可见

> 找不到，倒数第二次写回，也是第二次write_and_flush会改变结果

查不到这一点正确。第 3 次设备写回（第 2 次 `write_sector_and_flush`）把目录项写到扇区 7 的
`[64, 96)`。此时 `lookup_root_file` 只扫描 `[0, 64)`。第 4 次设备写回（第 3 次
`write_sector_and_flush`）把扇区 2 的根目录长度从 64 改到 96，查找才会扫到 `new`。
第 2 次设备写回由 `initialize_empty_file_inode` 内部完成。

### 第 2 题 · 为什么要重读 inode 表扇区

> 查new能找到，因为修改后的扇区2内有新的inode和old_inode，但读这个文件可能为空

查找会返回 `0` 并交付编号 1。它从扇区 7 读出 `new → 1`，只检查编号能否定位到有效的 inode 槽。
创建开始时扇区 2 的旧副本里，inode 1 处的 32 个字节全零。用这个副本更新根长度并整扇区写回，
会把刚初始化的 inode 1 覆盖成全零。`read_disk_file_at` 解码时看到 `kind=0`，普通文件要求
`kind=1`，所以返回 `-1`。有效的空文件会通过类型校验，然后以 `0` 表示 EOF。

### 第 3 题 · 发布前失败与已占用的 inode

> 失败后下次分配依然能选择inode1,这里还没写入到磁盘中，out_inode_id还不是new_inode_id

输出保持原值这一点正确。第 1 次写回已经把扇区 1 的位图首字节写成 `0x03`，位 1 已占用。
第 4 次写回在改盘前失败时，盘上保留前三次写入，根长度仍为 64。下一次对这张盘分配时会跳过
编号 1，样例中选出编号 2。`out_inode_id` 在最终写回成功后才赋值，它的值不会改动位图。
