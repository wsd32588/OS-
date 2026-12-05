# 第七章之后的工程迁移方案

2026-12-04 制定。作者确定 B58 为 TinyOS 第七章终点。单管道验收作为迁移基线，四个迁移阶段及 B59 内核堆均已通过固定验收。下文的目录和接口是建议落点。当前实现仍以源码及各批验收记录为准。第一版继续以第九章 I/O 和 S1 对象边界为终点。 [总路线](../TINYOS_EVOLUTION.md) · [对象模型](OBJECT_MODEL_MIGRATION.md)

| 阶段 | 改动边界 | 作者能直接观察到的结果 |
| --- | --- | --- |
| 0 · 第七章收尾 | 在原布局完成 B58，并保留单管道串口基线 | 一条管道能连续运行，回到提示符，原重定向继续可用 |
| 1 · 构建 | 分离产物，拆 Make 规则，同步构建消费者 | 浏览源码无需 clean；新增 shell 源文件只登记一次 |
| 2 · 用户程序 | 先迁位置，再拆 shell 和命令表 | 找命令实现有固定位置，新增内置命令无需改主循环 |
| 3 · 对外接口 | 用 FD read 打通一次分派，再推广 | 沿一个编号能直接找到处理入口和对应操作 |
| 4 · 内存及执行体 | 按资源所有者归类，缩小跨模块依赖 | 从分配、映射、装载到释放，每一步都能找到唯一负责人 |

## 怎样判断边界有效

作者把人和协作者能同时掌握的关联状态作为架构约束。用一次真实修改比较迁移前后：维护者要同时知道哪些状态、按什么顺序更新、漏改一处会影响谁。查找文件、追踪转发和重建上下文都有成本。经常一起变化、需要共同保证一致性的状态，应有明确的负责人和提交位置；调用方只需掌握接口承诺。

例如新增 shell 内置命令时，在命令模块定义行为并登记一次名字，执行和管道语法检查共用这份定义。若拆成多个文件后仍需手工同步两份名单，修改负担依然存在。目录调整解决源码查找，接口、状态归属和共享实现解决跨模块协调；按各自改善的实际工作判断收益。

## 0. 先完成第七章

B53 已有字节流，B54 已有管道 FD。B58 继续使用现有用户程序、编译规则和内核 ABI。作者在现有 shell 里完成语法检查、左右子进程的端点绑定、失败报告、按 PID 收集，并补 worker 的暂空、短写和重试。协作者按已发布的 P0 在 QEMU 复验，保留每条实际输入、输出、提示符和失败路径，核对两个孩子的退出记录；复跑构建、宿主测试和进程回归，归档三道理解题。后面迁移 shell 时用同一组输入做前后对照。 [B58 任务与验收](BATCH58_SHELL_PIPE.md)

本项目第七章以 B58 单管道收尾。信号机制留作后续独立议题。

## 1. 构建产物与 Make 入口

先独立迁移输出路径，再按职责移动规则，分两次验证。仓库顶层继续使用 `make`、`make user`、`make qemu`、`make debug`、`make test`、`make test-process`、`make compdb` 等日常入口。

| 落点 | 负责什么 |
| --- | --- |
| 根 `Makefile` | 默认目标、构建选项、包含各清单、串起日常命令 |
| `kernel/kernel.mk`、`user/user.mk` | 前者登记内核源及有条件的驱动；后者按 shell、worker、matvec 登记程序源、共享用户运行时和各镜像 |
| `mk/compile.mk` | 汇总 RV64 工具链和 C、C++、汇编规则，统一建立输出父目录、生成和载入依赖文件。用户态和内核保留各自编译参数 |
| `build/` | 按目标、源码相对路径区分对象及依赖，如 `build/kernel/mm/pmm.o`、`build/user/shell/command.o`。宿主构建用 `build/host/`，最终内核用 `build/kernel.elf`，用户镜像用 `build/user/` |

让 Make 统一给出产物路径。沿“用户源码 → ELF/bin → 嵌入汇编 → 内核 ELF → QEMU/GDB”逐项改消费者。覆盖用户镜像的三处 `.incbin`、磁盘镜像目标、调试入口、宿主 CMake、Bear 合并数据库、CLion 与同步排除规则。隔离回归须复制新的构建清单，并从新位置读取 ELF。共享源如 `lib/string.c` 在用户态和内核使用各自的对象，依赖生成也要区分。保留原有源文件显式清单及 `BLOCK_PROBE`、`DISK_FS` 条件。 [根构建规则](../../Makefile) · [镜像嵌入](../../kernel/loader/user_entry.S) · [隔离回归](../../test/verify_process_regression.py)

回归迁移要覆盖脚本的注入方式。进程回归会替换链接命令插入探针，槽压力会替换用户 main 对象，用户数据测试会匹配默认目标和链接规则。先给这些真实调用方提供窄的源清单替换或测试链接参数入口，再移动被匹配的规则；同时更新架构工具读取宿主编译数据库的位置。 [进程回归](../../test/verify_process_regression.py) · [槽压力](../../test/verify_task_table_stress.py) · [用户数据测试](../../test/verify_user_data.py) · [架构工具](../../tools/architecture/analyze.py)

**验收。** 在独立目录从源码全建；原样再建一次，无多余的编译和链接。修改一个用户私有头，核对依赖它的对象、对应镜像和内核嵌入链确实重建。切换 `CONSOLE_MODE` 和设备配置，确认镜像使用正确配置；核验新树构建后源码目录里无新增 `.o/.d`。运行宿主测试、进程回归、单管道和旧重定向，检查编译数据库包含交叉及宿主命令。现有旧产物先盘点，清理单独进行；开发者浏览源码不再依赖反复全量清理。

### 阶段 1 验收（2026-12-04）

根 Makefile 保留日常入口。`mk/config.mk` 校验选项，`mk/build.mk` 定义输出路径，`mk/toolchain.mk` 和 `mk/compile.mk` 管理工具链与编译规则。内核源清单接入已有的 mm、task、user、drivers 子清单。任务创建、执行与退出实现来自 `kernel/task/user/`，UART 来自 `kernel/drivers/`。用户镜像的对象按程序在一处登记。生成的配置头是 `build/generated/kernel_config.h`。 [内核清单](../../kernel/kernel.mk) · [用户清单](../../user/user.mk)

- 在无旧产物的副本中完整构建。再次构建没有编译或链接。触碰 `user/matmul_demo.h` 后，仅两个直接依赖的用户对象、worker ELF、嵌入对象和内核 ELF 更新。用户控制台、内核调试台、块探针及磁盘配置切换通过，源码目录没有生成对象或依赖文件。 [增量与配置记录](../../.cache/stage1-final-ikcaxudj/incremental.txt)
- QEMU 在同一 shell 中逐条比对 B58 的 22 条命令，覆盖连续六次管道与原输入重定向。延迟左孩子的副本再次观察到右孩子先读空，父进程收集两个孩子后返回提示符。 [串口](../../.cache/stage1-final-ikcaxudj/regular-serial.log) · [延迟写入](../../.cache/stage1-final-ikcaxudj/delayed-serial.log)
- 4 项宿主测试、进程回归、500 轮任务槽压力均通过。迁移前 `make test-qemu` 停在已经移走的 boot 源码。两个隔离探针现在覆盖 ELF 装载的 11 个失败点以及任务槽满后的候选地址空间回收，均已通过。 [进程回归](../../.cache/process-regression/20261204-221614-5/results.json) · [槽位压力](../../.cache/task-table-stress/20261204-221614-3/results.json) · [探针入口](../../test/README.md)
- `make compdb` 生成的根编译数据库包含 60 条交叉命令和 56 条宿主命令。Make、架构工具和编辑器从同一构建树取产物，调试内核使用 `build/kernel.elf`。 [调试入口](../../DEBUGGING.MD)

## 2. 用户程序和 shell

顶层 `user/` 按程序组织源码。shell 已完成职责提取、内置命令表、前台诊断和入口归位。worker、matvec 和共享用户运行时已归入各自目录。

| 现有来源 | 建议落点及职责 |
| --- | --- |
| shell 入口、提示符与 CR/LF 状态 | `user/shell/main.c` 串起命令循环，`user/shell/input.c` 读取一行并处理回显 |
| 分词、参数数目、内置与管道组合的语法边界 | `user/shell/parser.c` 产出命令、参数视图和重定向；视图借用本行缓冲区。执行前完成验证 |
| `exit`、`ls /disk` 和名字查找 | `user/shell/command.c` 持有常量命令表及处理函数。执行和管道合法性检查共用一次定义；新增内置命令只增加入口和表项 |
| 单命令、重定向、管道和收集 | `user/shell/execute.c` 持有 fork 后的角色、FD 和 PID，复用子进程 exec、清理及等待代码 |
| worker 与矩阵演示 | `user/worker/main.c` 提供内置 worker，`user/worker/matmul_demo.c` 提供矩阵乘矩阵演示 |
| matvec | `user/matvec/main.c` 提供磁盘用户程序，`user/matvec/matvec.c` 由此程序和宿主测试共同编译 |
| 共享用户 ABI | `user/runtime/` 持有用户 ABI 头、syscall 包装、启动汇编和链接脚本 |

保留现有 `_start`、参数寄存器、链接布局及用户程序路径。引入用户态 C++ 编译时，给汇编入口和 C 库声明提供正确的 C 链接，检查禁异常、禁 RTTI 和静态初始化的 freestanding 约束。用 `nm -u` 检查未解析符号，用 `readelf -lW` 和链接脚本核对入口、权限及一页代码限制。搬目录时一并更新进程、压力等夹具对用户入口的替换；运行替换入口的夹具和正式 shell 两条路径。 [用户入口](../../user/runtime/start.S) · [链接约束](../../user/runtime/user.ld) · [程序替换点](../../test/verify_process_regression.py)

**验收。** `exit extra` 拒绝后可继续输入，`exit` 正常退出；有盘时 `ls /disk` 与基线一致。普通命令、旧重定向、合法管道、空右侧、exec 失败、失败后的下一条命令，输出和状态均与第七章收尾记录对照。解析测试直接给字符缓冲区，执行测试在真实 QEMU 观察。

### shell 函数提取（2026-12-04）

作者选择先按调用职责提取 shell 函数。`user/main.c` 保留入口、提示符与内置命令分派。`user/shell/input.c` 读行并处理 CRLF 和回显，`parser.c` 检查分词、管道与重定向语法，`execute.c` 负责 fork、重绑定 FD、exec 和按 PID 收集。解析结果借用本行的缓冲区，解析阶段完成语法检查后才创建管道或子进程。替换 `main.c` 的回归夹具用 `USER_SHELL_OBJS=` 选择独立入口。 [当前 shell 入口](../../user/shell/main.c) · [函数接口](../../user/shell/shell.h)

隔离 QEMU 通过 B58 的 22 条串口用例、7 条输入边界用例和延迟写入探针。挂盘复测 `ls /disk`、CRLF、普通外部命令与 `exit`。正式 shell ELF 入口为 `0x40000000`，RX 段 3717 字节，未发现未解析符号。 [串口回归](../../.cache/shell-extraction-c5cw1pv7/regular-serial.log) · [挂盘串口](../../.cache/shell-extraction-c5cw1pv7/disk-serial.log)

4 项宿主测试、两个 QEMU 回滚探针、进程回归与 500 轮任务槽压力均通过。 [进程回归](../../.cache/process-regression/20261204-223407-4/results.json) · [槽位压力](../../.cache/task-table-stress/20261204-223442-45/results.json)

### 内置命令表与前台进程诊断（2026-12-04）

`user/shell/command.c` 将 `exit` 和 `ls` 的名字与处理函数放在一张表里。解析器保存选中的表项，执行入口按表项调用，管道的内置命令检查使用同一次查找规则。`user/shell/execute.c` 在一条前台命令内保存各子进程的命令名、PID 和管道位置。在启动失败处报告具体操作，父 shell 收集后报告非零退出状态或用户态异常。子进程启动诊断与父进程退出报告分别提供步骤和 PID。

QEMU 复跑 B58 串口用例、挂盘 `ls /disk`、错误参数后的正常 `exit` 和延迟写入。专项验证同名左右进程以不同 PID 返回 23、非法指令报告 `scause=2`、输入文件打开失败，及第二次 fork 失败后执行下一条管道。4 项宿主测试、两个 QEMU 回滚探针、进程回归和 500 轮槽位压力通过。为满足一页代码段约束，`user/shell/` 的对象使用 `-Os`，默认 shell ELF 的 RX 段实测 3536 字节。 [子进程诊断](../../.cache/shell-commands-k6p4mq_6/diagnostics-serial.log) · [第二次 fork 失败](../../.cache/shell-commands-k6p4mq_6/fork-fail-serial.log)

### shell 入口归位（2026-12-04）

`user/shell/main.c` 与读行、解析、内置命令和执行模块同目录。Make 从 `build/user/shell/main.o` 链接 demo ELF。进程回归、任务槽压力和 QEMU 回滚夹具在隔离副本中替换新入口，并通过 `USER_SHELL_OBJS=` 链接各自的负载。shell 入口继续使用常规用户态编译参数，四个功能模块继续使用 `-Os`。 [shell 入口](../../user/shell/main.c) · [镜像清单](../../user/user.mk)

迁移前后 `build/user/demo.bin` 的 SHA-256 一致。QEMU 串口回归覆盖 B58、挂盘 `ls /disk`、`exit`、延迟写入、进程诊断和第二次 fork 失败。另通过 4 项宿主测试、进程回归、两个 QEMU 回滚探针及 500 轮任务槽压力。 [串口回归](../../.cache/shell-entry-move-d1u1ubny/regular-serial.log) · [挂盘串口](../../.cache/shell-entry-move-d1u1ubny/disk-serial.log) · [进程回归](../../.cache/process-regression/20261204-231039-4/results.json) · [槽位压力](../../.cache/task-table-stress/20261204-231040-45/results.json)

### worker 与 matvec 归位（2026-12-04）

`user/worker/` 放内置程序入口和 `matmul_demo`，`user/matvec/` 放磁盘程序入口和矩阵乘向量实现。Make 按程序登记对象，宿主测试直接编译归位后的矩阵乘向量实现，进程夹具在隔离副本中替换 `user/worker/main.c`。 [用户镜像清单](../../user/user.mk) · [宿主测试入口](../../test/CMakeLists.txt)

`make user matvec-disk` 成功，重复构建无需重新编译。两个 ELF 的平坦二进制逐字节匹配迁移前的结果，均无未解析符号。QEMU 执行 `/disk/matvec` 得到 9 与 21，`/bin/worker --matmul` 的四行结果与原验收逐字节一致。B58 串口、挂盘、异常诊断、4 项宿主测试和进程回归通过。 [矩阵演示串口](../../.cache/user-program-layout-wbf0rj63/disk-serial.log) · [进程回归](../../.cache/process-regression/20261204-231508-4/results.json)

### 共享用户运行时归位（2026-12-04）

`user/runtime/` 归集 `start.S`、`syscall.S`、`user.ld` 和 `user_api.h`。三份 ELF 由同一个脚本链接，并共用两个运行时对象。用户态编译规则提供运行时头文件搜索路径，程序和测试夹具仍通过 `#include "user_api.h"` 使用 ABI。 [运行时清单](../../user/user.mk) · [用户态编译参数](../../mk/toolchain.mk)

比较迁移前后的 demo、worker、matvec。三个可装载映像的平坦载荷、入口和 `PT_LOAD` 的地址、大小、对齐及权限一致，均无未解析符号。空树起建后，原样再建无需重新编译。QEMU 通过 B58 串口、启动失败诊断、挂盘执行 `/disk/matvec` 和 worker 矩阵演示。4 项宿主测试、进程回归、两个回滚探针及 500 轮任务槽压力通过。阶段 2 完成。 [ELF 核对](../../.cache/user-runtime-layout-ivz367sj/demo-after.readelf) · [挂盘串口](../../.cache/user-runtime-layout-ivz367sj/disk-serial.log) · [进程回归](../../.cache/process-regression/20261204-233004-4/results.json) · [压力测试](../../.cache/task-table-stress/20261204-233004-45/results.json)

## 3. syscall 和 service 的统一接口

按调用者提供两组可发现的公共接口。分派器可包含 `include/syscall/handlers.hpp` 汇集各域的入口声明；内核调用方按需包含 `include/services/files.hpp`、`include/services/console.hpp`。实现及状态由领域模块持有。公共头优先暴露操作签名、借用期和返回协议；文件池、挂载缓存、私有任务表放在实现侧。只需要重新导出声明时由头文件聚合，运行时直接调用原实现。

**FD read 样板通过（2026-12-05）。** syscall 表将 16 号直接登记给 `handle_read_fd()`。该入口从现场取 FD、用户地址、长度，通过 `sched_read_fd()` 校验调用者并调用 `tinyos::fs::syscall_read()`。旧文件分派已移除 READ 分支。首次接线仍调用旧分派，QEMU 复现 shell 首次读 stdin 返回错误。移除该调用后，内核构建、4 项宿主测试、进程回归、B58 管道和挂盘用例均通过。 [当前总表](../../kernel/task/syscall_dispatch.cpp#L283) · [当前调用者校验](../../kernel/task/sched.cpp#L430) · [首次串口](../../.cache/fd-read-review-8978axes/baseline-serial.log)

隔离 QEMU 的用户程序通过 16 号 syscall 读取管道。写端仍开着且队列空时返回 `-2`，向坏地址写回时返回 `-1`。随后改用有效地址仍读到原先的字节，说明失败没有推进队首。最后关闭写端，读空返回 `0`。 [专项串口](../../.cache/fd-read-final-lcozib03/pipe-status-serial.log) · [进程回归](../../.cache/process-regression/20261205-012417-54/results.json)

**OPEN 与 OPEN_FLAGS 已迁（2026-12-05）。** 总表分别登记 `handle_open_fd<false>` 和 `handle_open_fd<true>`，经 `sched_open_fd()` 复用调用者校验与 `tinyos::fs::syscall_open_file()`。15 号传 flags 0，22 号读取 `a2`，旧文件 switch 移除两个 OPEN 分支。QEMU 在可写磁盘副本中验证创建、写入及只读打开后读回，并核对普通 OPEN 忽略非零 `a2`，OPEN_FLAGS 拒绝非法 flags 和坏路径地址。构建、4 项宿主测试、进程回归和 B58 串口通过。 [当前 OPEN 入口](../../kernel/task/syscall_dispatch.cpp#L196) · [OPEN 专项串口](../../.cache/fd-open-dispatch-64baexhv/probe-serial.log) · [进程回归](../../.cache/process-regression/20261205-012806-91/results.json)

**文件 syscall 分派迁移完成（2026-12-05）。** 作者已为 CLOSE、DUP2 接上专用表项。本次接入 WRITE_FD、PIPE 和 READ_DISK_DIR，并将这些同步文件调用共用的用户进程校验和结果写回放在 `handle_process_file`。各 handler 解码寄存器并选定具体文件操作。调度器提供经过校验的短期 `Process` 借用，文件操作直接接收 `Process&` 和显式参数。原文件 switch 及逐操作的调度转发已经移除。 [适配器](../../kernel/task/syscall_dispatch.cpp#L184) · [文件操作入口](../../include/fs/file_syscall.hpp)

隔离 QEMU 验证无效地址连续 12 次导致 PIPE 写回失败后，两端仍分配到 FD 3、4。DUP2 返回目标 FD、关闭原写端后副本仍可写。管道覆盖坏写入地址、满缓冲区、逐字节读回和 EOF。READ_DISK_DIR 覆盖坏地址、正常目录项和超出 32 位的索引。B58 串口、挂盘、构建、4 项宿主测试、进程回归、两个回滚探针及 500 轮槽位压力通过。 [专项串口](../../.cache/file-syscall-dispatch-g8vg4e3w/probe-serial.log) · [进程回归](../../.cache/process-regression/20261205-124031-4/results.json) · [槽位压力](../../.cache/task-table-stress/20261205-124035-83/results.json)

**exec 的文件服务入口已验收（2026-12-05）。** `services/files.hpp` 声明文件服务就绪检查、内置文件查找和磁盘文件读取，实现在 `fs/file_service.cpp`。进程回归会把 `test/process_regression/boot_tasks.cpp` 复制到隔离副本的内核启动目录，该夹具也已改用新头。正式构建、4 项宿主测试与进程回归通过。挂盘 QEMU 执行 `/bin/worker`、`/disk/matvec` 与 `/disk/missing`，覆盖内置映像、磁盘映像和失败后继续输入。 [进程回归](../../.cache/process-regression/20261205-143425-4/results.json) · [挂盘串口](../../.cache/files-service-exec-scmfsb_4/disk-serial.log)

**控制台与标准流接口验收通过（2026-12-05）。** 启动代码通过 `services/console.hpp` 配置输入归属与 UART 回调。用户任务创建通过 `services/files.hpp` 准备 FD 0、1、2。控制台回调类型 `ConsoleIo` 单独定义，公共声明无需引入 `ConsoleDevice` 和输入队列。控制台设备及文件池仍分别由其原模块持有。 [控制台服务](../../include/services/console.hpp) · [标准流接口](../../include/services/files.hpp)

宿主 CTest 的两个控制台配置均通过，覆盖模式选择、标准流准备及失败撤销。真实 QEMU 的调试台通过 `help` 和 `cat /etc/about`，用户控制台通过 B58 串口、延迟管道和挂盘执行。4 项宿主测试、进程回归、两个回滚探针及 500 轮槽位压力通过。阶段 3 收尾。 [调试台串口](../../.cache/console-services-vns3kvys/debug-serial.log) · [用户串口](../../.cache/console-services-vns3kvys/regular-serial.log) · [进程回归](../../.cache/process-regression/20261205-144733-4/results.json) · [槽位压力](../../.cache/task-table-stress/20261205-144739-123/results.json)

## 4. 内存、映像和执行体的归属

按下表逐组搬，迁一组就更新对应头文件、宿主源清单和 QEMU 夹具。先保持符号及行为；需要改接口时，在路径迁移通过后单独审查。

| 谁负责 | 建议归属 | 验收时追踪的对象 |
| --- | --- | --- |
| 分配和归还物理页 | `kernel/mm/physical/` 及对应公共头 | 同一物理页的分配、归还、失败回滚 |
| 拥有进程地址空间、已映射用户页、安全复制 | `kernel/mm/user_address_space/` 和 `include/mm/user_address_space/` 归集用户地址空间、用户页和访问接口 | 用户地址与权限校验、跨页复制、线程私有栈、最后线程退出时释放 |
| Sv39 页表实现、TLB 刷新和切根 | 现有 `kernel/arch/riscv/`，公共架构声明置于 `include/arch/riscv/` | 在 QEMU 观察 trap、切根与真实用户访问；宿主测页表算法 |
| 解析 ELF、装载候选映像、嵌入内置程序 | 内核装载模块 `kernel/loader/` 归集 `user_loader.cpp`、`user_elf.c`、`user_image.cpp`、`user_entry.S` 及对应公共头；镜像嵌入和测试夹具同步新路径 | 解析、验证、映射失败时释放候选，成功 exec 提交新映像 |
| 进程身份、资源关系、CPU 执行流 | `process/` 负责 Process/Bind；`task/` 保留可调度现场。逐项审查现有 user_task_create/exec/exit，依照调用链将进程操作与调度提交分开 | 子进程独立 FD 表、同进程线程共享资源、退出记录、切栈后回收执行槽 |

把 FS、storage、设备实现按资源归属接到上述接口；只有出现实际重复操作或越层依赖，再抽出共享代码。对同一算法采用模板时保留明确的所有者。例如 shell 与内核调试台若都按名字查常量表，可共享定长查找算法，各端分别持有表项和 handler 类型。比较用户 ELF 大小、内核符号和行为；再决定是否值得把这一处推广。 [对象边界](OBJECT_MODEL_MIGRATION.md) · [调试台](../../kernel/debug/console.cpp)

### PMM 归位（2026-12-05）

物理页分配实现移到 `kernel/mm/physical/pmm.cpp`，公开接口移到 `include/mm/physical/pmm.h`。更新内核 Make 清单、宿主 CMake 清单，以及启动、Sv39、用户内存和 QEMU 夹具的 include。对照确认 PMM 源文件只改了自身头文件的路径。构建、4 项宿主测试、进程回归、两个 QEMU 回滚探针及 500 轮任务槽压力通过。 [PMM](../../kernel/mm/physical/pmm.cpp) · [进程回归](../../.cache/process-regression/20261205-145139-4/results.json) · [槽位压力](../../.cache/task-table-stress/20261205-145152-183/results.json)

### 装载模块归位（2026-12-05）

ELF 装载实现已归入 `kernel/loader/`：`user_loader.cpp`、`user_elf.c`、`user_image.cpp` 和 `user_entry.S`；公共接口为 `include/loader/user_loader.h`、`user_loader.hpp`、`user_elf.h`、`user_image.hpp`。`kernel/loader/loader.mk` 统一登记四个源文件，并从 `kernel/mm/mm.mk` 移除旧登记；`kernel/kernel.mk` 改为包含 loader 清单。`user_entry.o` 的新对象路径是 `build/kernel/loader/user_entry.o`，仍依赖 `demo.bin`、`demo.elf`、`worker.elf`，并通过 `-Wa,-I$(USER_BUILD_DIR)` 找到 `.incbin` 输入。嵌入段名和导出符号保持不变。调用方、宿主 CMake、`test/c_api.hpp` 和覆盖入口的测试脚本同步使用新路径。

隔离空目录构建执行 `make -j4 all user matvec-disk CONSOLE_MODE=user` 成功。触碰 `user/worker/main.c` 后，`worker.elf`、`build/kernel/loader/user_entry.o` 与 `build/kernel.elf` 按依赖链重建。`make test` 的 4 项 CTest、`make test-qemu`、`make test-process` 的 27 项检查、`make test-stress` 的 500 轮压力均通过。挂盘 QEMU 执行 `/bin/worker`、`/disk/matvec` 和 `/disk/missing`：前者输出欢迎语，`matvec` 输出 `9`、`21`，缺失路径报告 exec 失败与退出 127 后回到提示符。 [loader 清单](../../kernel/loader/loader.mk) · [入口汇编](../../kernel/loader/user_entry.S) · [隔离验收日志](../../.cache/loader-migration-20261205/isolated-build.log) · [worker 重建](../../.cache/loader-migration-20261205/worker-touch-rebuild.log) · [挂盘串口](../../.cache/loader-migration-20261205/disk-serial.txt)

本批只更新 `test/verify_syscall_write.py` 的 `user_entry.S` 覆盖路径。该脚本第 363、370 行仍引用 `kernel/boot/main.c`；这是已知的既有失效项，本批按要求未改。

### 进程记录与执行体边界（2026-12-05）

用户地址空间、用户页和安全复制已归入 `kernel/mm/user_address_space/` 及对应公共头。阶段 4 收尾时沿实际调用核对了 fork、exec 和退出。fork 由 Process 和 Bind 准备地址空间与 FD 候选，用户任务代码安装执行现场。exec 由加载器准备候选映像，用户任务代码依次提交地址空间、trap frame 和切根。最后一条线程退出时，现有退出流程调用 Process 和 Bind 释放资源，调度器在切换后安排执行槽回收。

父子查询、收养和退出记录查找归入当前持有进程槽的 `TaskTable`。调用方使用父 PID 或子 PID，回收流程保留先成功写回用户缓冲区、再销毁进程记录的顺序。内核构建、4 项宿主测试、进程回归、两个 QEMU 回滚探针和 500 轮槽位压力通过。专项 QEMU 复验收养仍运行及已退出的孤儿，每条记录只收集一次；B55 重放验证线程栈复用、多条退出记录和单次收集。阶段 4 通过。 [进程记录操作](../../kernel/task/task_table.cpp#L85) · [收养串口](../../.cache/process-family-t1i48x0p/serial.log) · [线程复核](../../.cache/process-family-t1i48x0p/waittid/current-qemu.log) · [进程回归](../../.cache/process-regression/20261205-153110-4/results.json) · [槽位压力](../../.cache/task-table-stress/20261205-153113-73/results.json)

## 5. 内核堆与字符串

作者确定阶段 4 完成后先做 `kmalloc/kfree`。B59 从 rCore 的伙伴分配器出发，由 PMM 提供启动页。堆内部保留登记内存区域的入口，调用方通过 `kmalloc/kfree` 申请和释放小块。 [B59 任务与验收](BATCH59_KERNEL_HEAP.md)

内核堆可用后引入 `kstring_view` 与 `kstring`。`kstring_view` 借用指针和长度，可先用于文件路径比较或内核调试台的 token 比较。`kstring` 持有通过内核堆申请的存储，负责释放，并能把内容作为 `kstring_view` 交给只读调用方。先用实际调用点确定需要的操作与失败协议。共享的 `lib/string.c` 继续提供内核和用户程序链接所需的 C 基础函数。 [共享实现](../../lib/string.c) · [路径比较](../../kernel/fs/private/path.hpp)

## 验证与交接

阶段 0 的工作区、构建选项、QEMU 命令和串口记录作为比较起点。每个后续阶段单列触及的调用者、移过的文件、已测行为和遗留事项，保留可单独审查的差异。若首个样板回归，就在该阶段定位或撤回该小步，使用隔离目录对照上一步结果，保护作者的未提交工作。

先区分当前分支已知的探针路径问题与新回归。例如 `make test-qemu` 的历史记录里出现过查找旧 boot 源文件的问题，迁移前重放并记录实际结果，失败项单列、修好后复跑。构建阶段检查增量及多配置；shell 阶段检查用户行为；syscall 阶段检查参数、提交与返回；mm/task 阶段运行 `make test`、`make test-qemu`、`make test-process` 和相关槽位压力，再以共享线程、独立用户栈、单次收集做针对性 QEMU 对照。每次更新当前架构地图、有效测试和调试入口。历史批次的实测日志保留原路径说明。内核堆与字符串小批验收后，对照第一版路线回到并发与 I/O 主线。 [架构地图](TINYOS_ARCHITECTURE.md) · [测试入口](../../test/README.md)
