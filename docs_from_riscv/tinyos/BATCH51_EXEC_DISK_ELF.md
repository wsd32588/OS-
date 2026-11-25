# BATCH51 执行磁盘上的用户 ELF

2026-11-25 交付任务。作者实现核心接线，协作者负责镜像与 P0 验收。

## 1. 从 `/disk/app` 装载程序

本批的目标是在正式 shell 输入 `/disk/app disk-ok`，看到磁盘版 worker 的欢迎语和参数，再回到提示符。现有 shell 已经会 fork、传 argv、等待子进程。改动集中在内核为 `exec` 准备新地址空间之前。

1. [user_task_exec.cpp](../../kernel/task/user_task_exec.cpp) 的 `tinyos::user_task::exec_path_args` 在 S 态从旧用户页表复制路径和 argv。路径解析发现 `/disk/app`，文件服务查到根目录中的 inode，用 B50 的跨扇区读把整个 ELF 装进内核暂存区。
2. [user_elf.c](../../kernel/user/user_elf.c) 的 `user_elf_parse` 校验 ELF，现有装载器按 `PT_LOAD` 把段内容复制到候选地址空间的页里。此时进程仍保留旧地址空间和 FD 表。
3. `exec_impl` 沿用原来的检查、参数栈写入和提交顺序。切回内核根，释放旧地址空间，安装新空间和新 trap frame，再激活新用户根。返回 U 态时从磁盘程序的入口运行，同一进程的 FD 继续有效。

沿用 19 号 `user_exec_path` 和 20 号 `user_exec_path_args`。编号执行仍走现有内置程序登记，内置路径仍按登记身份查找。磁盘路径范围沿用 `/disk/<name>` 单层根目录，磁盘 ELF 支持上限为 32 KiB，沿用现有用户 ELF 的段和地址布局约定。

## 2. 实现位置

1. **让文件服务把整份磁盘普通文件读进给定缓冲区。** 在 [file_service.hpp](../../include/fs/file_service.hpp) 和 [file_service.cpp](../../kernel/fs/file_service.cpp) 增加 `tinyos::fs::read_disk_file`。两个入口可在同一 `.cpp` 中共用一个很小的路径函数，它检查 `/disk/` 前缀并截取后面的名字。权限、查找或创建 inode、分配 FD 的流程仍由现有 `tinyos::fs::open_file` 负责。读整份文件时先确认已挂盘、按名找到 inode、解码普通文件长度。文件长度超过目标容量时直接拒绝。用 `tinyos::storage::read_disk_file_at`（[disk_file.cpp](../../kernel/storage/disk_file.cpp)）分批填入目标，每次用正返回值推进偏移，直到读满已知长度。提前遇到 EOF 或读盘错误返回 `-1`。这个入口直接读挂载的缓存和 inode，调用过程中无需 FD。成功返回文件大小，空文件返回 0。中途失败时目标可以已有部分内容，调用方按返回值决定是否交给 ELF 解析器。
2. **复用创建和装载用户地址空间的代码。** 在 [builtin_program.cpp](../../kernel/process/builtin_program.cpp) 内将 `tinyos::prepare_builtin_user_space` 中创建地址空间、调用加载器和输出入口的部分提成私有共用实现。它接收字节视图和已经解码的 `UserElfLayout`。内置入口继续使用登记时缓存的布局。在 [builtin_program.hpp](../../include/process/builtin_program.hpp) 增加 `tinyos::prepare_user_space_from_elf`，先用现有 `user_elf_parse` 校验磁盘字节，核对入口和受限装载段数量，再走同一个共用实现。解析失败时尚未申请候选地址空间，装载失败则交回失败状态供现有 `exec_impl` 回收候选。保留原有装载回滚故障的停止行为。
3. **让原 `exec_impl` 接收两种镜像来源。** 在 `user_task_exec.cpp` 里让现有路径解析返回内置程序编号或有长度的磁盘字节视图。可用一个本地记录保存 `builtin_id` 和 `disk_bytes`，非空的 `disk_bytes` 表示磁盘来源。编号 0 仍是合法的内置程序。19、20 号共用路径处理，20 号在读取磁盘前完成现有 argv 复制。磁盘全文件读取返回正数后，用实际长度建立 ELF 视图，空文件直接拒绝。`exec_impl` 对磁盘视图调用 `prepare_user_space_from_elf`，对内置编号调用 `prepare_builtin_user_space`。准备成功后沿用同一段候选检查和提交代码。32 KiB 暂存区放在内核静态区。该暂存视图只在一次同步 `exec` 准备期间借用，沿用当前单 hart、S 态关中断入口，从读盘到段复制期间无主动让出。用户页中的内容在装载时已经复制完成。

文件服务和准备入口可以沿用下列声明。

```cpp
// tinyos::fs
long read_disk_file(
    std::span<const char> path, std::span<unsigned char> destination
) noexcept;

// tinyos
int prepare_user_space_from_elf(
    std::span<const unsigned char> image, UserAddressSpace& output,
    uintptr_t& entry_out, uintptr_t& stack_top_out
);
```

## 3. 固定 P0 与验收镜像

协作者准备镜像和 U 态探针。先执行 [B42 镜像生成块](BATCH42_ROOT_DIRECTORY_LOOKUP.md#4-固定-p0-与验收镜像) 中生成 `before.raw` 的 Python 段。磁盘版 worker 复用当前 `worker.elf`，在磁盘副本里替换等长欢迎语，保留 ELF 布局。基础盘中的 `hello` 留作检验继承的 FD 0。

```bash
make user
b51_fixture_dir=$(mktemp -d)
python3 - "$b42_fixture_dir/before.raw" user/build/worker.elf "$b51_fixture_dir" <<'PY'
import struct
import sys
from pathlib import Path

image = bytearray(Path(sys.argv[1]).read_bytes())
worker = Path(sys.argv[2]).read_bytes()
out = Path(sys.argv[3])
old, new = b'Hello from TinyOS worker.\n', b'Hello from TinyOS on disk\n'
assert len(old) == len(new) and worker.count(old) == 1
assert 512 < len(worker) <= 32 * 1024
worker = worker.replace(old, new, 1)
first = 9
bad_sector = first + (len(worker) + 511) // 512
assert bad_sector < len(image) // 512

def install(name, inode, dir_offset, first_sector, contents):
    image[512 + inode // 8] |= 1 << (inode % 8)
    for sector in range(first_sector, first_sector + (len(contents) + 511) // 512):
        bit = sector - 7
        image[6 * 512 + bit // 8] |= 1 << (bit % 8)
    struct.pack_into('<3I', image, 2 * 512 + inode * 32, 1, len(contents), first_sector)
    struct.pack_into('<28sI', image, 7 * 512 + dir_offset, name, inode)
    image[first_sector * 512:first_sector * 512 + len(contents)] = contents

install(b'app', 19, 64, first, worker)
install(b'bad', 20, 96, bad_sector, worker[:512])
struct.pack_into('<I', image, 2 * 512 + 4, 128)
(out / 'disk.raw').write_bytes(image)
(out / 'before.raw').write_bytes(image)
PY
make qemu CONSOLE_MODE=user DISK_FS=1 QEMU_DISK_IMAGE="$b51_fixture_dir/disk.raw"
cmp "$b51_fixture_dir/before.raw" "$b51_fixture_dir/disk.raw"
```

| P0 场景 | 通过条件 |
| --- | --- |
| QEMU · 正式 shell 执行 | `/disk/app disk-ok` 输出 `Hello from TinyOS on disk` 和 `[worker] arg: disk-ok`，子进程退出 0，父 shell 回到提示符。VirtIO 实读 ELF 所在的全部连续数据扇区。 |
| QEMU · 磁盘 exec 保留 FD | `/disk/app --stdin < /disk/hello` 精确输出 B42 的 13 字节，证明子进程在 exec 前绑定的 FD 0 在新程序里仍可用。 |
| QEMU · 拒绝与兼容 | 成功执行 `/disk/app` 后再执行 `/disk/bad`。这个 512 字节的截断 ELF 报 `[shell] exec failed`，子进程从旧程序退出 127，随后 `/bin/worker builtin-ok` 仍能执行。独立 U 态探针用 19 号执行 `/disk/app`。只读验收期间零写盘，镜像逐字节不变。 |
| 既有回归 | `make test` 与 `make test-process` 通过，B50 的普通文件跨扇区读取仍能交付原字节。 |

P1 可以用比暂存区大的文件验证拒绝，或在磁盘 ELF 中间一扇区注入读取失败，观察同一个调用者继续运行并重试。

## 4. 验收后的三道理解题

1. `/disk/app disk-ok` 中，文件服务把磁盘字节交给了哪个缓冲区？`PT_LOAD` 内容何时进入新用户页？下一次 `exec` 为什么可以复用原来的磁盘暂存区？
2. `/disk/bad` 保留了 ELF 头，段内容却位于文件末尾之外。解析失败时，旧程序的页表、FD 0 和 trap 返回路径各是什么状态？为什么还能打印 `[shell] exec failed`？
3. `/disk/app --stdin < /disk/hello` 运行时，磁盘程序的 ELF 字节和它从 FD 0 读到的数据各来自哪个文件？谁保留了 FD 0 的绑定？

## 5. 历史草稿复核（2026-11-26）

隔离副本 `make -j4 CONSOLE_MODE=user DISK_FS=1` 成功链接，3 项 CTest 通过。现有测试覆盖旧路径，磁盘路径尚未接入 `exec`。日志见 `.cache/batch51-draft-review.ywkvt4um/`。

- 共用装载函数已接收字节视图和解析结果。内置入口应每次按当次编号取记录，去掉局部引用的 `static`。可直接返回共用函数的状态。
- `prepare_user_space_from_elf()` 的头文件与实现都需接收 `image` 和两个输出，解析传 `image.data()` 与 `image.size()`。目前实现仍查内置编号，还把 `span` 对象的地址传给了解析器。
- 文件服务读取应接受只读挂载，并在第一次切分 `destination` 前比较 inode 长度和目标容量。路径 `exec` 仍调用原先的内置编号解析，待前两层完成后接入并验收。

二轮草稿修正了内置记录的 `static`，磁盘入口签名与头文件一致，只读盘已放行。隔离副本 RV64 链接通过，3 项 CTest 通过。解析仍需把 `&image` 改成 `image.data()`，整文件读取仍缺容量预检。19、20 号的磁盘路径待接入。第二轮日志见 `.cache/batch51-draft-review.ywkvt4um/` 中的 `rv64-second.log` 和 `host-second.log`。

三轮草稿已用 `image.data()` 调用解析器，并在第一次切分 `destination` 前检查文件长度。隔离副本 RV64 链接成功，3 项 CTest 通过。待在磁盘准备入口分配候选地址空间前核对 ELF 入口和装载段数量，然后接入 19、20 号路径并在 QEMU 验证。日志见 `.cache/batch51-draft-review.ywkvt4um/` 中的 `rv64-third.log` 和 `host-third.log`。

## 6. 固定 P0 验收（2026-11-26）

作者完成文件读取和装载入口，协作者按作者请求补齐路径接线。`tinyos::user_task::resolve_exec_source` 从旧用户页表复制路径，再交付内置程序编号或磁盘 ELF 的实际字节视图。`tinyos::user_task::exec_impl` 根据来源选择一次装载，并共用原来的清理和提交。磁盘入口解析成功后还会核对非零入口和两个 `PT_LOAD` 段，然后才申请候选地址空间。

| 场景 | 实测结果 |
| --- | --- |
| 正式 shell，20 号 | `/disk/app disk-ok` 打印磁盘欢迎语和 `disk-ok`，退出 0。ELF 长 17792 字节，VirtIO 实读 9 到 43 的全部 35 个数据扇区。 |
| 重定向与失败返回 | `/disk/app --stdin < /disk/hello` 按原顺序输出 13 字节。接着执行 `/disk/bad` 报 `[shell] exec failed`，子进程退出 127。`/bin/worker builtin-ok` 随后打印内置欢迎语和参数，退出 0。 |
| 独立 U 态探针，19 号 | 同一子进程先执行截断文件并收到 `-1`，随后执行 `/disk/app`，打印磁盘欢迎语。父进程用原子进程 ID 收到退出 0。 |
| 镜像与回归 | 两种入口的只读镜像逐字节一致，VirtIO 零写盘。3 项 CTest、27 项进程回归、B50 的 11 项宿主探针和正式 shell 的 520 字节读回复验均通过。 |

正式 shell 证据见仓库 `.cache/batch51-shell.TG79Ttoz/` 的 `results.json` 与 `exit-results.json`。19 号与回归记录分别见 `.cache/batch51-syscall19.d0rqj0hc/results.json` 和 `.cache/batch51-host-regression.G3erfNSy/results.json`。
