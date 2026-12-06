# B63 内核 klib 和用户态 glib

2026-12-06，第一批接入及固定 P0 通过。

## 到哪里找共用代码

| 运行环境 | 编译产物 | 当前入口 |
| --- | --- | --- |
| 内核 `klib` | `build/libklib.a` | 内存复制、填充和搬移在 `include/lib/kmemory.hpp`，字符串在 `include/lib/kstring.hpp` 和 `kcstring.hpp`，堆接口在 `include/mm/heap.hpp`。 [内核库清单](../../lib/lib.mk) |
| 用户态 `glib` | `build/user/libglib.a` | 完整写入、文本输出、可重试读在 `user/glib/io.h`，十进制格式化在 `user/glib/format_decimal.h`。底层 syscall 包装通过 `user_api.h` 调用。 [用户库清单](../../user/glib/glib.mk) |

`make klib` 和 `make glib` 可以单独构建两个库。内核 ELF 链接 `klib`，shell、worker 和 matvec 都链接 `glib`。`lib/string.c` 是两个库共用的 C 源码，分别按内核与用户态的编译参数构建。

## 本批替换掉的重复逻辑

`user_write_all(fd, buffer, length)` 把输出拆成 syscall 能接受的长度。发生短写时，只推进本次已经写出的字节。遇到暂满则 yield 后重试。`user_write_text(fd, text)` 从 C 字符串取得长度后调用它。`user_read_retry()` 处理 shell 和 worker 原先各写一次的暂空重试，EOF 和其他读取结果直接交回调用方。 [用户 I/O 实现](../../user/glib/io.c)

shell 的提示符和诊断、worker 的管道转发与矩阵输出、matvec 的结果输出均已接入。`user_append_decimal()` 的实现移入 `glib`，最小 64 位有符号整数仍由现有宿主用例覆盖。 [十进制格式化](../../user/glib/format_decimal.c) · [宿主格式化测试](../../test/test_matvec.c)

## 验收

- 从空构建目录生成两个归档、内核、三个用户 ELF 和磁盘镜像，再执行同一条构建命令没有重编。三个用户 ELF 的 RX 段分别为 3408、1809 和 1478 字节，均满足一页限制。 [构建日志](../../.cache/klib-glib-bViny6/build.log) · [增量日志](../../.cache/klib-glib-bViny6/incremental.log)
- 4 项宿主 CTest、27 项进程检查和两个 QEMU 回滚探针通过。另用宿主 syscall 替身验证了 600 字节分段写入、短写、暂满重试、EOF 和 yield 失败。 [宿主日志](../../.cache/klib-glib-bViny6/host.log) · [I/O 探针](../../.cache/klib-glib-bViny6/glib-io-probe.c) · [进程回归](../../.cache/process-regression/20261206-003455-4/results.json) · [回滚日志](../../.cache/klib-glib-bViny6/rollback.log)
- 挂盘 QEMU 验证了带参数管道、worker 矩阵输出、目录枚举、磁盘 matvec、输入重定向和 exec 失败诊断。 [串口日志](../../.cache/klib-glib-bViny6/disk-serial.log)


## 直接构造接入（2026-12-06）

把“创建时参数已齐备”的对象改为直接构造，避免先造空对象再调用初始化成员：

- `tinyos::console::ConsoleDevice{io}` 直接保存完整 `ConsoleIo`；不完整 provider 保持未 ready，仍可用 `ready()` 检查。
- `tinyos::fs::BuiltinFileSystem{files}` 在构造时复制描述符并执行路径/容量/重复检查，`initialized()` 报告结果；`init()` 保留给确实需要失败后重试的场景。
- `tinyos::mm::BuddyArena{page, bytes}` 直接借用页并登记伙伴树，`attached()` 报告结果；`attach_region()` 保留给延后获取页的路径。
- `tinyos::KString` 已有的 `KString{"text"}`、`KString{data, size}` 直接构造保持不变，分配失败由 `valid()` 报告。

启动路径中的全局对象需要稳定地址：`g_arena` 和 `g_builtin_fs` 在参数齐备后用 placement new 一次性直接构造，而不是先默认构造再 `attach/init`。需要延迟获取资源的 `configure()`、`init()`、`attach_region()` 仍保留。

验证：`make -j4` 通过；4 项宿主 CTest 共 183 条 PASS；27 项进程回归、两个 QEMU 回滚探针和 500 轮槽位压力均通过。
