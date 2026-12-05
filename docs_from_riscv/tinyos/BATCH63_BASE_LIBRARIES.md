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
