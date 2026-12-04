# BATCH48 从 shell 读取磁盘文件

2026-11-24 完成正式挂盘入口、固定 P0 验收和三道理解题归档。

## 1. 把文件交给已有的 shell

B47 已在隔离启动中证明 U 态能打开 `/disk/new`。正式引导仍缺少只读盘绑定，本批补上这一步，
让同一张盘可从普通的用户态 shell 使用。

```text
/bin/worker --stdin < /disk/new
```

[user/main.c](../../user/main.c) 的 `main` 解析出输入路径，在 fork 的子进程里打开
`/disk/new`，用 `dup2` 将这个 FD 安装到 FD 0，再执行 `/bin/worker --stdin`。
[user/worker/main.c](../../user/worker/main.c) 的 `main` 从 FD 0 读一个最多 16 字节的缓冲区。
样例文件只有 5 字节，所以第一次返回 5，第二次返回 0 表示 EOF。worker 把五个字节原样
交给 stdout。父 shell 等待并回收子进程，随后继续用自己的控制台 FD 0 等下一条命令。

样例的五个字节是 `54 00 4f 53 0a`。终端上中间的 NUL 通常看不见，验收按串口原始字节核对。
本批沿用 B34 的 shell 解析、重定向和 worker，以及 B47 的只读 FD 路径。

## 2. 作者实现任务

### 让构建选择挂盘模式

在 [Makefile](../../Makefile) 添加 `DISK_FS ?= 0`，接受 `0` 和 `1`，写入
`build/kernel_config.h` 的 `TINYOS_DISK_FS`。`DISK_FS=1` 启用只读文件盘，
`BLOCK_PROBE=1` 启用 B35 图案探针。同时选两者时给出明确的配置错误，避免两条启动路径
初始化同一设备。任一模式启用时链接 `kernel/drivers/virtio_block.o`。默认模式
继续启动内置文件系统。

为 `make qemu` 加可选的 `QEMU_DISK_IMAGE` 路径。提供路径时，用已验证的挂盘参数创建
`virtio-blk-device` 并接到 `virtio-mmio-bus.0`，镜像用 `format=raw,readonly=on`，
使用 `-global virtio-mmio.force-legacy=false`。路径作为同一个参数传给 QEMU，保留含空格的路径。
未传路径时沿用无盘命令；构建模式与实际是否提供镜像是两个独立设置。

### 分页后绑定只读盘

在 [boot_stages.cpp](../../kernel/boot/private/boot_stages.cpp) 新增引导私有入口
`boot_mount_disk()`，在 [boot_private.h](../../kernel/boot/private/boot_private.h) 声明。
相同的 VirtIO MMIO 头文件、寄存器基址和 S 态恒等映射，在 `TINYOS_DISK_FS` 与
`TINYOS_BLOCK_PROBE` 两种模式下都启用。保留 B35 函数及其图案验证。

[kernel_main](../../kernel/boot/main.cpp) 在 `boot_enable_paging()` 成功后，根据模式
调用挂盘或旧探针，随后继续原有的 `boot_start_user()`。文件盘的挂盘顺序沿用 B47 已验证的代码。

1. 调用 [virtio_block.cpp](../../kernel/drivers/virtio_block.cpp) 的
   `tinyos::drivers::virtio_block_init`，取出设备实际扇区数。
2. 建立内核期有效的 `BlockCache` 与 `SuperblockLayout`。缓存使用
   `{tinyos::drivers::virtio_block_read, nullptr}`，用它读扇区 0。调用
   [superblock.cpp](../../kernel/storage/superblock.cpp) 的
   `tinyos::storage::decode_superblock`，校验并得到布局。
3. 调用 [file_service.cpp](../../kernel/fs/file_service.cpp) 的
   `tinyos::fs::configure_disk_file_service`，绑定静态缓存和布局。引导可以输出一条成功标记。
   设备缺失、读失败或超级块不合法时输出可定位的提示，并继续启动 shell。未绑定时
   `/disk/new` 打开失败，内置文件照常可读。

## 3. 固定 P0 与验收命令

协作者负责实机 QEMU 串口验收。使用 [B46 镜像生成脚本](BATCH46_WRITE_EMPTY_DISK_FILE.md#3-固定-p0-与验收镜像)
里的 `expected.raw` 作为只读输入。以正式的 shell 和 worker 运行，启用实际挂盘入口。

```bash
make -j4 CONSOLE_MODE=user DISK_FS=1
make qemu CONSOLE_MODE=user DISK_FS=1 QEMU_DISK_IMAGE="$b46_fixture_dir/expected.raw"
```

进入提示符后输入下面两行。退出 QEMU 后对比挂盘前后的整张镜像。

```text
/bin/worker --stdin < /disk/new
/bin/worker --stdin < /etc/about
```

| P0 场景 | 通过条件 |
| --- | --- |
| 正式启动挂只读镜像 | 出现用户 shell 提示符。第一条命令的 stdout 恰好交付 `54 00 4f 53 0a`，随后恢复提示符；第二条命令读到原内置文件。 |
| 文件盘不可用 | 启用 `DISK_FS=1` 而不提供镜像，仍能进入 shell。`/disk/new` 重定向报告失败，下一条 `/etc/about` 重定向成功。 |
| 只读与旧配置 | 有盘跑法的 VirtIO 轨迹零写入，正常退出后整图一致。`make test`、默认 `kdbg`、默认 `user` 与 B35 图案探针继续通过。 |

P1 可用坏超级块镜像替代无盘场景，确认完成设备初始化仍需要成功解码才能绑定。

## 4. 验收后的三道理解题

1. `/bin/worker --stdin < /disk/new` 中，哪个进程打开 `/disk/new`？命令执行期间，
   父 shell 和 worker 的 FD 0 各指向什么？
2. 为什么挂盘要把缓存和布局存到内核期有效的对象里，而读超级块用的 512 字节数组可以是局部变量？
3. 假设 QEMU 提供了有效的 VirtIO 设备，但扇区 0 的超级块校验失败。`/disk/new` 与
   `/etc/about` 两条重定向分别会怎样？哪一步决定了磁盘路径是否可用？

## 5. 先行隔离验证（2026-11-24）

在隔离构建复用 B47 挂盘探针，保留当前 shell 和 worker 的源文件。真实串口执行
`/bin/worker --stdin < /disk/new`，输出恰好为 `54 00 4f 53 0a`，随后重新提示。
缺失路径报一次输入重定向失败，下一条 `/etc/about` 重定向正常。七次 VirtIO 读、零写，
镜像哈希一致。这次验证覆盖 shell 到磁盘 FD 的调用链，正式 `DISK_FS` 入口的验收见第 6 节。
证据见 `.cache/batch48-shell-smoke.pfOJppIl/results.json` 和同目录的原始串口、VirtIO 日志。

## 6. 正式启动验收（2026-11-24）

作者实现了构建开关、QEMU 镜像传参和挂盘入口，协作者补齐文件盘模式的 VirtIO MMIO 映射、
头文件条件与引导声明。使用源码副本直接执行 Makefile 的 `qemu` 目标，追加串口验证用
VirtIO trace 和 QMP。shell、worker 与引导均使用正式源码。

- 有盘的 `DISK_FS=1` 启动成功，镜像路径含空格。`/bin/worker --stdin < /disk/new`
  原样输出 `54 00 4f 53 0a`，返回 `tinyos>`；下一条命令从 `/etc/about` 读到原内容。
  VirtIO 实际读 `0 → 2 → 7 → 2 → 9 → 2`，零写，退出后镜像逐字节一致。
- 无盘和坏魔数两个场景仍进入 shell。`/disk/new` 重定向各报一次失败，
  后续内置文件重定向成功。无盘时零请求，坏魔数时只读扇区 0。
- 默认 `kdbg`、默认 `user`、B35 图案探针均通过；`DISK_FS=1 BLOCK_PROBE=1`
  在构建阶段被拒绝。三项 CTest 通过。

验收证据见 `.cache/batch48-qemu.e0nJrd4x/results.json`、`make-test.log` 和同目录
各配置的原始串口及请求日志。

## 7. 三题原答与集中澄清（2026-11-24）

### 第 1 题 · 由哪个进程重绑 FD 0

> shell在调用open然后交给子进程去执行接下来的动作，父进程shell的FD0指向打开的文件，而worker的是继承父进程的，但是只修改自己那份表

子进程只修改自己的 FD 表，这一点正确。`user_fork` 后，子进程先继承指向控制台的 FD 0。
随后在 shell 代码的 `pid == 0` 分支里，仍由这个子进程打开 `/disk/new`，用 `dup2`
替换自己的 FD 0，再 exec 成 worker。worker 通过同一张 FD 表的 FD 0 读取磁盘文件。
父 shell 的 FD 0 在整个过程中始终指向控制台。

### 第 2 题 · 挂载对象与临时解码缓冲区

> cache，layout这两个长期被FD借用。而且负责后续的读取缓存等工作，layout长期存当前的布局，如果这俩被回收那么会直接造成无法进行下一步，超级快的数组只是短期读取用，一个任务用完就丢

正确。文件服务保存缓存和布局的地址，打开对象也用这两个地址查找和读盘。若两对象先失效，
这些地址会悬空。超级块数组只供 `decode_superblock` 读取，解码完成后所需字段已存入
`layout`，文件服务没有保留对数组的引用。

### 第 3 题 · 坏超级块后的行为

> 初始化成功但是超级快校验失败会直接打印失败并返回-1，重定向disl/new失败,但是cat/about不受影响，因为不走VirtIO

磁盘重定向失败、内置文件照常读取的判断正确。校验失败时 `boot_mount_disk` 打印失败并直接
`return`，该函数返回类型为 `void`。`configure_disk_file_service` 没有执行，随后打开
`/disk/new` 时才返回 `-1`，子进程报告输入重定向失败并退出 126。挂载失败后内置文件服务
仍会初始化，所以 `/bin/worker --stdin < /etc/about` 继续成功。
