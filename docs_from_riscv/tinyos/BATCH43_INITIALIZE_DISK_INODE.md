# BATCH43 初始化并写回空文件 inode

2026-11-23 交付任务。实现、固定 P0 和三道理解题均已收尾。

## 1. 把空文件的 inode 留在磁盘上

B42 已经能从目录项找到 inode。开始支持创建文件时，内核还需要把一条新的 inode 记录写进磁盘的
inode 表。本批先练习这一步。测试镜像预留 inode `19`，调用方把它交给初始化函数。指定名字和
运行时分配编号是后续创建流程的工作。

1. 隔离启动探针 `kernel/boot/private/boot_stages.cpp` 的 `boot_probe_block_read` 在内核
   根页表生效后的 S 态读取扇区 0，用 `kernel/storage/superblock.cpp` 的
   `tinyos::storage::decode_superblock` 得到布局。
2. 探针调用 `kernel/storage/disk_file.cpp` 的新入口
   `tinyos::storage::initialize_empty_file_inode`。初始化函数用
   `kernel/storage/disk_inode.cpp` 的 `tinyos::storage::locate_disk_inode` 算出 inode
   `19` 在设备扇区 `3`、扇区内偏移 `96`，读出整扇区。
3. 初始化函数确认偏移 `96` 处的 32 字节槽全为零，再写入 `kind = 1`、`size_bytes = 0`、
   `data_sector = 0` 的小端记录。相邻 inode 与扇区其余内容随原扇区照常写回。
4. 初始化函数先调用 `kernel/storage/block_cache.cpp` 的 `tinyos::storage::BlockCache::write`
   把新扇区交给缓存，再调用同类的 `flush` 等到底层写完成。测试随后正常退出 QEMU，并用同一镜像
   启动另一台只读 QEMU。第二次启动使用 B41 按编号读取，普通文件校验通过并返回 EOF。

这里用到的是**读–改–写**。设备一次需要一个 512 字节扇区，先读整扇区才能只改一条 32 字节记录，
同时保留同扇区里的其他 inode。配套可读《操作系统：设计与实现》第三版第 5 章 §5.3，
重点看文件系统如何更新磁盘上的元数据。[出版社目录](https://www.informit.com/store/operating-systems-design-and-implementation-9780131429383)

## 2. 接口与作者实现任务

在 `include/storage/disk_file.hpp` 的 `tinyos::storage` 命名空间添加以下声明，
在 `kernel/storage/disk_file.cpp` 实现。调用方持有同一个块设备成功解码的 `layout`，已独占预留
该 inode 编号，设备访问串行，调用期间没有其他缓存对该设备持有待写回的数据。测试镜像中的
inode 位图已标记 inode `19`，初始化入口只处理 inode 表里的记录。

```cpp
int initialize_empty_file_inode(
    BlockCacheIO io,
    const SuperblockLayout& layout,
    std::uint32_t inode_id
) noexcept;
```

1. **检查编号和回调。** 编号 `0`、超出 inode 表的编号，以及缺少读或写回调都返回 `-1`。
   用 `locate_disk_inode` 检查范围并得到扇区号和偏移，在设备 I/O 前处理这些错误。
2. **读扇区并检查目标槽。** 函数用 `BlockCache cache{layout.total_sectors, io}` 建一个
   本次操作专用缓存，经 `cache.read` 把表扇区读入本地 512 字节数组。用可写 span 的
   `subspan(location.byte_offset, kDiskInodeRecordSize)` 取目标槽。只接受全零槽，任意
   一个字节非零都返回 `-1`。已初始化的空文件也按占用处理。
3. **编码并写回。** 对全零槽，将字节 0 设为 `1`，其余 31 字节保持为零。
   `01 00 00 00` 是 `kind = 1` 的小端形式，后面的零字节已给出空文件长度、无数据扇区标记
   和保留字段。把整扇区传给 `cache.write`，接着调用 `cache.flush()`。两次都成功才返回 `0`，
   任一步失败都返回 `-1`。

`BlockCache::write` 只修改缓存。写回失败时缓存可能保留脏槽，因此这里让函数持有专用缓存，
出错返回时缓存寿命结束。它的析构函数没有 I/O。设备写请求已发出后，如果底层报错，调用方需
从可用的设备重新读取目标记录才能知道盘上的结果。宿主故障注入会明确定义写回调在改动前失败。
QEMU 的持久化验收使用正常退出后重新启动的方式验证。

作者实现这一个入口。协作者负责宿主测试和隔离 QEMU 启动探针。这个文件已在 `BLOCK_PROBE=1`
的构建接线中。

```bash
make -j4 kernel/storage/disk_file.o
make test
make test-process
make -j4 BLOCK_PROBE=1 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=kdbg
make -j4 BLOCK_PROBE=0 CONSOLE_MODE=user
```

## 3. 固定 P0 与验收镜像

使用 [B42 的镜像生成命令](BATCH42_ROOT_DIRECTORY_LOOKUP.md#4-固定-p0-与验收镜像)，
在该命令的 Python 片段中把 `image[512 + 2] = 0x06` 改成 `0x0e`。
这给 inode `19` 预留了位图位置，它的 32 字节记录在初始镜像中仍是全零。
`disk.raw` 是可修改的副本，`before.raw` 用于比较。

| 场景 | 通过条件 |
| --- | --- |
| 宿主 · 初始化并写回 | 调用编号 `19` 返回 0，底层依次读和写表扇区 `3`。真实 B40 解码器读改后的记录得到普通文件、长度 0、数据扇区 0。比较整扇区，只有偏移 96 从 `0x00` 变为 `0x01`。 |
| 宿主 · 边界与已占用 | 编号 `0`、`64` 和缺少写回调都返回 `-1`，无设备访问。编号 `17` 的非空文件与编号 `18` 的已初始化空文件均返回 `-1`，只读扇区 3。 |
| 宿主 · 写回失败 | 底层写回调在改盘前返回错误。初始化返回 `-1`，轨迹为读 3 和一次失败的写 3，退出函数后无额外写入，假盘保留原值。 |
| QEMU · 写入 | 隔离探针用可写副本初始化 inode `19`。真实 VirtIO 轨迹为读 `0`、读 `3`、写 `3`，提交、归还、消费各为 3，完成长度为 `513、513、1`。正常退出后对比整张镜像，只有 `3 * 512 + 96 = 1632` 处从 `0x00` 变为 `0x01`。 |
| QEMU · 重启读回 | 重启独立的只读探针，重新解码扇区 0，再用 `read_disk_file_at` 读取 inode 19，返回 0 并保留预填的目标缓冲区。真实轨迹为读 `0`、读 `3`，读请求完成长度均为 `513`。退出后二进制镜像保持和上一步一致。 |
| 既有回归 | `make test`、`make test-process` 通过，默认 `kdbg`、`user` 到提示符，B35 与 B42 原探针继续通过。 |

挂盘方式沿用 B42 的 QEMU 命令。第一次用隔离写入探针编出的 `kernel.elf`，把 `disk.raw`
以 `readonly=off` 挂载。正常退出后改用隔离读回探针编出的 `kernel.elf`，以 `readonly=on`
挂载同一份 `disk.raw`。在宿主机核对最终镜像：

```bash
python3 - "$b42_fixture_dir" <<'PY'
import sys
from pathlib import Path

directory = Path(sys.argv[1])
expected = bytearray((directory / "before.raw").read_bytes())
offset = 3 * 512 + 96
assert expected[offset : offset + 32] == bytes(32)
expected[offset] = 1
assert (directory / "disk.raw").read_bytes() == expected
PY
```

## 4. 验收后的三道理解题

1. inode 表从设备扇区 2 开始，每扇区有 16 条记录。编号 `19` 的记录在哪个扇区、哪个字节偏移？
   如果把一个全零的 512 字节数组拿来填这一条记录再写盘，同扇区的 inode `17` 会怎样？
2. `cache.write(3, buffer)` 成功后，马上用同一个缓存读扇区 3 能看到什么？
   为什么还要调用 `flush()`，并在第二次启动时重新读盘？
3. 宿主测试让底层写回调在改盘前失败。初始化函数会返回什么，下一次用新缓存读 inode `19` 时，
   B41 会返回 EOF 还是错误？哪个字段决定这个结果？

## 5. 实现与固定 P0 结果（2026-11-23）

### 首轮草稿

RV64 对象编译通过。宿主探针调用 inode 19 的正常路径，观察到一次读、一次写，返回 0。
当前草稿在写回调返回 `-1` 时也返回 0，因为初始化函数忽略了 `cache.flush()` 的结果。
根编号 0 和缺少写回调的调用都发生了一次读盘，待移到 I/O 前拒绝，并补上读回调检查。
inode 表边界由 `locate_disk_inode` 检查。声明与定义需按第 2 节按值接收 `BlockCacheIO`。
固定 P0 待修正后验收。

### 修正后复验

作者在 I/O 前拒绝根编号和空回调，并直接返回 `cache.flush()` 的结果。协作者将声明和定义统一为
按值接收 `BlockCacheIO`，并接入宿主测试与隔离探针。

- 新增 3 组、共 8 次初始化的宿主测试。inode `19` 一读一写，目标槽仅类型字节变化，B40 可
  解码。编号 `0`、`64` 和空回调零 I/O。已占用的 `17`、`18` 只读不写。注入写回失败
  后返回 `-1`，假盘保持原样，底层只有一次写尝试。全套 168 个宿主用例、3 项 CTest 通过。
- 可写 QEMU 启动真实轨迹为读 0、读 3、写 3，提交、归还、消费各 3 次，完成长度为
  `513、513、1`。正常退出后整张镜像只有字节 `1632` 从 `0x00` 改成 `0x01`。
- 另一台 QEMU 只读挂载同一镜像，实际只读 0、3，两个完成长度均为 `513`。读取 inode 19
  返回 EOF `0`，16 字节目标仍为哨兵值，镜像无变化。B35 挂盘和无盘、B42 按名查读、默认
  `kdbg` 与 `user` 均通过，隔离构建无告警。27 项进程回归通过。

宿主日志见 `.cache/batch43-host.xOaTq6jC/test.log`。两次 QEMU 与旧探针结果见
`.cache/batch43-qemu.3i8cxbnv/results.json`，源码一致性和告警记录见同目录的 `source-audit.json`。
进程回归见 `.cache/process-regression/20261123-174335-3/results.json`。

## 6. 三题原答与集中澄清（2026-11-23）

### 第 1 题 · 表扇区内的记录位置

> 编号19在扇区3，偏移是2(0-15是16条记录,所以 18 -16 = 2)，同扇区的17就在扇区4了吧，大概是全0了？

编号 16 到 31 都在设备扇区 3。inode 19 的槽号是 `19 % 16 = 3`，字节偏移是
`3 * 32 = 96`。同扇区的 inode 17 和 18 分别在偏移 32 和 64。用全零整扇区只填写 inode 19
然后写回，会把 inode 17 的 `kind` 清成 0。先读原扇区再只修改目标槽可以保留邻居记录。

### 第 2 题 · 缓存命中、设备写回和重启

> 新记录，因为缓存是新纪录不代表第二次读取依然是新记录，需要flush写盘才能第二次重新打开

`BlockCache::write` 成功后将新记录留在脏槽。同一缓存立刻读扇区 3 会命中并看到新记录。
`flush()` 成功后底层写请求才得到确认。正常退出后用另一台 QEMU 和新的缓存读取同一镜像，
验证新记录确实从磁盘读出。

### 第 3 题 · 写回失败时读取未初始化的槽

> 返回-1，-1，location.sector内的数据未被更改，也就是依然是空，所以在decode_disk_inode阶段kind != expected_kind，直接返回-1

故障回调在改盘前返回 `-1`，初始化函数直接返回 `flush()` 的结果。新缓存从扇区 3 仍读到
全零的 inode 19 槽。普通文件解码要求 `kind == 1`，因此 `kind = 0` 会在类型检查时被拒绝，
B41 返回 `-1`。已经初始化的空文件记录应为 `kind = 1, size_bytes = 0, data_sector = 0`，
校验成功后才返回 EOF `0`。
