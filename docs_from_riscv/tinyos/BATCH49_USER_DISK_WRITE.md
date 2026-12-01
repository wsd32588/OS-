# BATCH49 从用户态创建并首次写入磁盘文件

2026-11-25 实现完成，固定 P0 通过，三题已归档。作者完成挂载开关和系统调用草稿，协作者按作者请求补齐文件服务、FD、写入与缓存接线。

## 1. 一次写入经过哪些对象

B45 的 `tinyos::storage::create_empty_root_file`（[disk_directory.cpp](../../kernel/storage/disk_directory.cpp)）已经能给根目录追加一个名字，并在磁盘上初始化空文件。B46 的 `tinyos::storage::write_empty_disk_file`（[disk_file.cpp](../../kernel/storage/disk_file.cpp)）能把一段字节交给这个空 inode。现在要让用户程序拿到相应的 FD，并把用户缓冲区交给 B46。

以 `/disk/new` 和 `54 00 4f 53 0a` 为例。用户程序在 U 态调用 `user_open_flags`（[syscall.S](../../user/syscall.S)）。内核在 S 态复制路径，文件服务剥掉 `/disk/`，B45 用名字 `new` 创建 inode 1。进程的 FD 表只保存打开对象的引用。这个打开对象保存 inode 编号、访问模式和初始为 0 的文件偏移。

接下来用户程序把 FD、缓冲区地址和长度 5 传给 `user_write_fd`（[syscall.S](../../user/syscall.S)）。`tinyos::fs::syscall_write_fd`（[file_syscall.cpp](../../kernel/fs/file_syscall.cpp)）查当前进程的 FD，并通过当前用户页表把 5 字节完整复制到内核缓冲区。`tinyos::fs::OpenFile::write`（[open_file.cpp](../../kernel/fs/open_file.cpp)）用打开对象里的 inode 编号调用 B46。B46 依次写回数据位图、数据扇区和 inode 表扇区。三个写回成功后，打开对象才把偏移从 0 推到 5，系统调用返回 5。数据中的 `00` 和其他字节一样计入长度。

读写会用到两个缓存。正式挂载的长寿命缓存供打开与读取，B45、B46 各自使用临时缓存写回。假设读 FD 在写入前刚读到空文件的 EOF，长寿命缓存里就可能还存着长度为 0 的 inode。写请求结束后需使这个干净槽失效。下次读 FD 应从它自己的偏移 0 读到已发布的 inode 和内容。两个独立 open 的偏移各自维护，`dup2` 或 `fork` 共享同一打开对象时则共用偏移。

配套阅读可看《操作系统：设计与实现》第三版第 5 章 §5.3。对照本批的一条请求，找出进程 FD 表、打开文件偏移和磁盘 inode 三处分别记录了什么。

## 2. 用户接口

保留 15 号 `user_open(path, path_length)` 的原 ABI 和行为。新增 22 号 `SYSCALL_OPEN_FLAGS`，约定 `a0` 是用户路径地址，`a1` 是字节长度，`a2` 是完整的 flags 值。声明放在 [user_api.h](../../user/user_api.h)，汇编包装放在 [syscall.S](../../user/syscall.S)。flags 常量可放在 C、C++ 均可包含的 `include/fs/open_flags.h`。

```c
long user_open_flags(const char* path, size_t path_length, uint64_t flags);
```

| flags | 行为 |
| --- | --- |
| `0` | 按现有 `user_open` 规则打开。磁盘普通文件获得只读 FD。 |
| `TINYOS_OPEN_WRONLY`（`1`） | 在可写盘上打开已经存在的 `/disk/<name>` 普通文件。 |
| `TINYOS_OPEN_WRONLY \| TINYOS_OPEN_CREATE_NEW`（`3`） | 在可写盘上创建此前不存在的 `/disk/<name>`，返回该空文件的只写 FD。名字已存在时返回 `-1`。 |

其他 flags 值、只写模式的内置文件或控制台路径、无盘或只读盘上的只写打开均返回 `-1`。打开成功返回非负 FD。普通磁盘文件沿用单层根目录和单扇区格式。正长度写入沿用 18 号既有 `SYSCALL_WRITE_MAX`（256 字节），本批处理偏移 0 的首次写入，要求 inode 仍为空。已存在的空文件可以重新打开写入。可写 FD 上零长度写返回 0，无需访问用户缓冲区或设备。合法正长度写入完整成功才返回字节数。访问模式、用户复制或底层写入失败返回 `-1`，文件偏移保持原值。

创建沿用 B45 的目录条件，根目录已有数据扇区和至少一条目录项，并留有一个目录项的位置。

## 3. 作者实现任务

1. **启动时绑定设备写能力。** 在 [Makefile](../../Makefile) 为挂镜像的 `qemu` 目标增加 `QEMU_DISK_READONLY=on|off`，默认 `on`。在 [virtio_block.hpp](../../include/drivers/virtio_block.hpp) 与 [virtio_block.cpp](../../kernel/drivers/virtio_block.cpp) 暴露设备初始化成功后的写能力，可复用 `g_ready` 和协商得到的 `g_read_only`。`boot_mount_disk`（[boot_stages.cpp](../../kernel/boot/private/boot_stages.cpp)）仍用 `{virtio_block_read, nullptr}` 构造长期读缓存。超级块校验成功后，通过 `tinyos::fs::configure_disk_file_service`（[file_service.cpp](../../kernel/fs/file_service.cpp)）额外传入供 B45、B46 使用的块读写回调。只有实际设备允许写入时才提供写回调。无盘、坏超级块继续启动 shell。

2. **把 flags 传到打开文件服务。** 在 [syscall.h](../../include/task/syscall.h) 定义 22 号，在 `syscall_handle`（[syscall_dispatch.cpp](../../kernel/task/syscall_dispatch.cpp)）分发，经 `sched_open_file`（[sched.cpp](../../kernel/task/sched.cpp)）转给 `tinyos::fs::syscall_open_file`（[file_syscall.cpp](../../kernel/fs/file_syscall.cpp)）。15 号明确传入 `0`，22 号传入完整的 64 位 `a2`。复制路径仍用现有上限和用户页表检查。沿 `tinyos::Process::open_file`（[process.cpp](../../kernel/process/process.cpp)）传到 `tinyos::fs::open_file`（[file_service.cpp](../../kernel/fs/file_service.cpp)），让它校验组合、路由到 `/disk/`、选择访问模式。已有 C++ 调用可以用默认参数 `0` 保持原行为。打开已有文件仍按名查找并解码普通 inode。创建模式直接复用 B45 检查重名、损坏和可用空间。B45 成功返回的 inode 已是合法的空普通文件。

3. **先确认有 FD 槽和池槽，再调用 B45。** `tinyos::fs::FileDescriptorTable::open_disk`（[file_descriptor_table.cpp](../../kernel/fs/file_descriptor_table.cpp)）安装一个空闲 FD，`tinyos::fs::OpenFilePool::acquire_disk`（[open_file.cpp](../../kernel/fs/open_file.cpp)）取得打开对象。这两层需接收 `OpenFileAccess`，磁盘只写 FD 要使用 `WriteOnly`。创建会改盘，先在文件服务检查进程的表和全局池是否都有容量，再在同一次串行 syscall 中创建并安装，两次检查之间保持当前单 hart 的串行约束。表或池一开始就满时，返回 `-1` 且零写盘。B45 失败时也没有可返回的 FD。
4. **通过 18 号写入。** 修改 `tinyos::fs::syscall_write_fd`，检查 FD 类型和写权限，控制台仍按现有启用条件走原路径。对磁盘文件，先将用户源完整复制到栈上的内核缓冲区，再交给 `tinyos::fs::OpenFile::write`。磁盘打开对象需持有或借用与挂载一致的 I/O 回调。检查偏移 0 后把内核缓冲区交给 B46，由 B46 读取当前 inode 并检查文件为空。B46 成功才递增共享偏移。遇到底层 I/O 故障时，沿用 B45、B46 已记录的部分写回语义，后续以重新读盘为准。
5. **让之后的读取见到提交结果。** 可给 `tinyos::storage::BlockCache`（[block_cache.hpp](../../include/storage/block_cache.hpp)、[block_cache.cpp](../../kernel/storage/block_cache.cpp)）增加只允许使干净槽失效的操作。B45、B46 每次调用返回后，先使长期读缓存失效，再处理返回值。失败也可能已经改盘。保留临时缓存原有的写回顺序。移除 `DiskFile::size_bytes` 的 open 时快照，打开已有文件仍校验普通 inode，`tinyos::storage::read_disk_file_at`（[disk_file.cpp](../../kernel/storage/disk_file.cpp)）在每次读时按最新 inode 计算交付数。磁盘分支的 `tinyos::fs::OpenFile::commit_read` 使用同一次 `read_current` 返回且已成功复制给用户的字节数推进偏移，可用单扇区上限检查加法边界。内置文件与控制台的提交规则沿用原实现。

## 4. 固定 P0 与验收命令

协作者在隔离构建中加入一个用户态写入探针，使用正常引导、真实 U 态 ecall 和 VirtIO。第二次启动使用正式 shell 和 worker。先运行 [B42 的镜像生成块](BATCH42_ROOT_DIRECTORY_LOOKUP.md#4-固定-p0-与验收镜像)，再运行 [B46 的镜像生成块](BATCH46_WRITE_EMPTY_DISK_FILE.md#3-固定-p0-与验收镜像) 来得到独立的 `expected.raw`。可写 QEMU 使用 B42 `before.raw` 的副本，其中根目录还没有 `new`。下列命令从正式仓库根目录执行，`b49_probe_tree` 指向加入写入探针的隔离源码目录。

```bash
b49_fixture_dir=$(mktemp -d)
cp "$b42_fixture_dir/before.raw" "$b49_fixture_dir/disk.raw"
make -C "$b49_probe_tree" qemu CONSOLE_MODE=user DISK_FS=1 QEMU_DISK_READONLY=off \
    QEMU_DISK_IMAGE="$b49_fixture_dir/disk.raw"
# 第一遍为隔离构建的 U 态写入探针，正常退出 QEMU 后比对全盘。
cmp "$b46_fixture_dir/expected.raw" "$b49_fixture_dir/disk.raw"
make qemu CONSOLE_MODE=user DISK_FS=1 \
    QEMU_DISK_IMAGE="$b49_fixture_dir/disk.raw"
# 第二遍为正式构建，在提示符执行 /bin/worker --stdin < /disk/new。
cmp "$b46_fixture_dir/expected.raw" "$b49_fixture_dir/disk.raw"
```

| P0 场景 | 通过条件 |
| --- | --- |
| 用户态创建、写入和重启 | 创建 `new → 1`，写入返回 `5`，关闭返回 `0`。真实写回扇区依次为 `1 → 2 → 7 → 2` 和 `6 → 9 → 2`，整图与 B46 `expected.raw` 一致。正常退出后只读重启，从正式 shell 重定向读到 `54 00 4f 53 0a`，零写盘且整图不变。 |
| 同一次启动的旧读 FD 与拒绝 | 创建后用 15 号再打开一个独立读 FD，先读到 EOF。只写 FD 上用未映射源地址写 5 字节返回 `-1`，无数据写回。同一 FD 换合法源后写入返回 5。旧读 FD 随后从偏移 0 读到 5 字节并在接下来读到 EOF。同一写 FD 再次写返回 `-1`，无额外写回。 |
| 只读挂载 | 在只读盘上，创建新名字及以只写方式打开已有文件均返回 `-1`，设备收到零写请求，原文件仍可读取，整图一致。 |
| 既有回归 | `make test` 通过。默认 `kdbg`、默认 `user` 与 B35 图案探针仍可启动，`/etc/about` 仍可重定向读取。 |

P1 可在宿主填满当前 FD 表或全局池，确认创建返回 `-1` 并且设备零写入。

## 5. 验收后的三道理解题

1. 用户把长度 5 和一个未映射的虚拟地址交给 `user_write_fd`。内核在哪里发现问题？已创建的文件是否还能找到？写 FD 的偏移是多少？
2. 读 FD 在写入前已经读到 EOF。写成功后，同一读 FD 为什么能从偏移 0 读到 5 字节？分别说出 `BlockCache` 和 `DiskFile` 中旧信息可能在哪一步影响结果。
3. 用户用创建模式打开 `/disk/new`，此时进程的 FD 表已满，但磁盘还有空闲 inode。哪一层应挡住请求？如果反过来先创建再申请 FD，重启后按名字会看到什么？

## 6. 打开入口首轮审查（2026-11-25）

- `syscall_handle` 对 15 号传 `0`，对 22 号传完整的 `a2`，这一段已接好。原样 RV64 构建到链接时失败。`sched_open_file` 没有转交 `flag`，`file_syscall.hpp` 仍声明旧三参数版，而实现是四参数。挂盘函数的头文件声明以 `const BlockCacheIO&` 接收回调，实现按值接收，挂盘调用引用了没有定义的符号。
- 原样 `make test` 在编译旧调用时失败。给 `fs::syscall_open_file`、`Process::open_file` 和 `fs::open_file` 的声明补 `flags = 0`，可以继续复用这些宿主用例。
- 在隔离副本补齐以上接线，换入临时 U 态探针后，RV64 构建和 3 项 CTest 通过。QEMU 在只读和可写挂载下都验证了 15 号和 22 号 `flags = 0` 可打开 `/etc/about`，22 号拒绝 `2` 与 `0x100000000`，磁盘普通文件可读。只读盘拒绝只写打开，镜像校验保持一致。
- 探针确认 `/etc/about` 的只写打开、`/dev/console` 的创建模式误返回 FD。可写盘以只写模式打开的 FD 仍可以读到字节，因为 `OpenFilePool::acquire_disk` 固定设置 `ReadOnly`。磁盘写能力检查还需提前到查目录前。创建、首次写入及固定 P0 待完成。

复核日志见 `.cache/batch49-open-review.evtp98br/`。

## 7. 正式验收（2026-11-25）

- 可写 `make qemu` 启动真实 U 态探针。创建 `new → 1` 成功，另开的读 FD 先读到 EOF。写 FD 收到未映射源地址时返回 `-1`，换合法源后返回 `5`。原读 FD 立即读出 `54 00 4f 53 0a`，再读返回 EOF。重复写入和独立打开后覆盖均被拒绝。
- VirtIO 依次写 `1 → 2 → 7 → 2` 和 `6 → 9 → 2`，正常退出后整图与 B46 预期逐字节一致。正式 shell 只读重启后通过 `/bin/worker --stdin < /disk/new` 逐字节读回，再从 `/etc/about` 读出内置内容。
- 独立只读启动拒绝创建和只写打开，原盘仍可读。两次只读启动均零写盘，退出后镜像逐字节一致。
- 3 项 CTest 和 27 项旧进程回归通过。默认 `kdbg`、默认 `user`、B35 有盘与无盘均正常，B35 有盘只读扇区 0 和 1。

写盘、重启和只读拒绝记录在 `.cache/batch49-qemu.8uzVraxc/results.json`，既有回归记录在 `.cache/batch49-regressions.GltYctxL/results.json`。

### 合并打开入口的重复分发

`syscall_handle()` 用同一个分支处理 15 号与 22 号，将路径、长度和 flags 交给 `sched_open_file()`。15 号使用 `0`，22 号读取 `a2`。`Process::open_file()` 把进程自己的 FD 表交给文件服务，由文件服务统一拒绝空路径。

合并后复验通过。真实 U 态探针在 `a2 = 0x100000000` 时仍可用 15 号打开 `/etc/about`，22 号收到相同值则返回 `-1`。证据见 `.cache/batch49-qemu-open-abi.h8ukd2ao/results.json` 和 `.cache/batch49-abi-recheck._eca1vxi/results.json`。

## 8. 三题原答与集中澄清（2026-11-25）

### 第 1 题 · 写入时源地址未映射

> 会在syscall_write_fd->user_copy_from的时候发生错误，因为查进程表发现没有映射，文件创建了，也能找到，因为在之前就已经创建了文件，不是查询到之后才创建，然后偏移是0，因为是空文件

判断的失败位置、文件可见性和偏移值正确。`tinyos::fs::syscall_write_fd` 从 `Process::root()` 取该进程的用户根页表，`user_copy_from` 用这张页表解析用户给的地址。复制失败就返回 `-1`，执行还没到 `OpenFile::write()`。此前成功的创建保留，按名字仍能找到空文件。写 FD 的打开对象偏移仍为原来的 0，因为这次请求没有走到更新偏移的地方。

### 第 2 题 · 读过 EOF 的打开对象能继续读

> 能读是因为是FD自己存的offset，就算读到EOF也不妨碍，然后BlockCache应该是缓存里依然保留，DiskFile内内容无法实时跟随文件更改

读到 EOF 不推进偏移，这一点正确。FD 是编号，偏移存在它指向的 `OpenFile::offset_`。独立打开的读对象和写对象各有偏移，读对象在写入后仍从 0 开始。第一次读到 EOF 时，共享 `BlockCache` 里可能仍有长度为 0 的 inode。B46 走临时写缓存，写调用返回后 `OpenFile::write()` 使共享槽失效，下一次读重新获取 inode，得到长度 5。B49 已移除 `DiskFile` 中打开时记录的大小，避免 `commit_read()` 还用旧长度拒绝提交这 5 字节。

### 第 3 题 · FD 表满时创建会留下什么

> OpenFile会在之前就拦住，因为打不开，先创建再申请FD就是没有FD的时候盘上就有了，而FD表内找不到，所以打不开，空吃空间，但是完全无法被获取

对先创建会留下磁盘文件的判断正确。实际由 `tinyos::fs::open_file()` 在创建前检查当前进程的 FD 表和全局 `OpenFilePool`，任一没有空位就返回 `-1`，没有写盘。如果把顺序颠倒，创建成功后磁盘上已有目录项和空 inode，当次调用仍会因 FD 表满而返回 `-1`。关闭一个 FD 或重启后且有空槽时，重新按名字打开可以找到这个空文件。
