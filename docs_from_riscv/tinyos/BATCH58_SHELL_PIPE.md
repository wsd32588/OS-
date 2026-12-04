# B58 在 shell 中连接两个前台命令

本批接回第七章。B54 已经让两个进程通过一对管道 FD 交换字节。现在由用户态 shell 根据一行命令建立这条连接。shell 单管道固定 P0 已通过，三道理解题已归档。 [B54 验收](BATCH54_PIPE_FDS.md) · [管道运行模型](PIPE_PRIMER.md)

## 1. 跟一条命令

`/bin/worker | /bin/worker --stdin` 分成两个程序调用。左边只有一个参数 `argv[0] = "/bin/worker"`；右边有两个参数 `"/bin/worker", "--stdin"`。右边的 worker 从自己的 FD 0 读取，每次最多 16 字节，再把读到的字节写到自己的 FD 1。两边可以先后以任意顺序获得 CPU。 [worker 的入口](../../user/worker/main.c#L27)

假设 `user_pipe(ends)` 给 shell 写回 `{3, 4}`。每次 `fork` 都给孩子一份自己的 FD 表，其中的 3、4 引用相同的管道端点。接下来三个进程各改自己的表。

| 进程 | 接线 | 关闭哪些 FD，何时等待 |
| --- | --- | --- |
| 左孩子 | `user_dup2(ends[1], TINYOS_STDOUT_FILENO)`，使 FD 1 写管道 | 关掉原始两端，执行左边的程序。退出时 FD 1 的引用也会释放。 |
| 右孩子 | `user_dup2(ends[0], TINYOS_STDIN_FILENO)`，使 FD 0 读管道 | 关掉原始两端，执行右边的程序。FD 1 仍向控制台输出。 |
| 父 shell | FD 0、1 继续接控制台 | 创建两个孩子后关闭原始两端，再分别按 PID 收集两个孩子，最后打印提示符。 |

如果父进程仍持有写端，右边读完欢迎语后会一直得到“暂时没数据”。只有最后一个写端引用关闭，空队列才会让右边读到 EOF 并退出。 [读空与 EOF](../../kernel/fs/pipe_buffer.cpp)

## 2. 实现顺序

1. **先分左右参数。** 从 `user/main.c` 的 `main` 中现有分词循环出来，在扫描 `<` 和判断整行 `command_argc > 4` 之前，找独立的 `|` token。若其下标为 `i`，左边用 `command_argv, i`，右边用 `command_argv + i + 1, command_argc - i - 1`。现有 exec 接受显式数量，这两个视图可以共用原数组。分别用各自的 `argv[0]` 及其长度执行。每侧最多 4 个词，整行最多需容纳 9 个 token（含分隔符）；同步调整分词数组和容量判断。沿用 127 字节行长和 63 字节词长。 [当前分词与重定向解析](../../user/shell/parser.c#L5) · [exec 参数上限](../../kernel/task/user_task_exec.cpp#L34)
2. **给单管道接上两个外部命令。** 本批语法按空格分词，支持一个独立的 `|`。在创建管道前检查左右非空、只有一个分隔符、两侧参数数量合法。本批将管道与 `<` 混用、将现有 shell 内置 `exit` 或 `ls` 放进管道都作为无效行处理。单命令、内置命令和现有独立的 `<` 沿用原行为。复用已有子进程执行和等待逻辑，避免复制两套 `exec` 和三套 `waitpid` 循环。 [当前执行与收集](../../user/shell/execute.c#L86)
3. **接好端点，再处理失败。** 先 `user_pipe`，由父进程依次 fork 左右孩子，按上表接线。父进程第一次 fork 失败就关闭两端；第二次失败则先关闭两端，再收集已创建的左孩子。孩子接线或 exec 失败时向 FD 2 报错并退出，沿用 126、127 的约定。父进程按已创建的 PID 收集，避免留下仍占槽的孩子。 [用户接口](../../user/runtime/user_api.h) · [当前重定向失败路径](../../user/shell/execute.c#L126)
4. **让右边可以先运行。** 在 `user/worker/main.c` 的 `main` 中，`--stdin` 读到 `SYSCALL_ERR_WOULD_BLOCK` 时 yield 后重试，读到 0 才结束，其他负数仍按错误处理。管道写允许短写，写入方继续发送尚未写入的后缀，遇到暂满则 yield 后重试。只推进实际写入的字节数。 [worker](../../user/worker/main.c#L34) · [管道写入](../../kernel/fs/pipe_buffer.cpp#L6)

## 3. 验收

改前基线已于 2026-12-03 在正式用户 shell 的隔离 QEMU 副本复现。`/bin/worker | /bin/worker --stdin` 打印欢迎语后，还依次打印三行参数 `|`、`/bin/worker`、`--stdin`。这三个词全进了左边 worker 的 argv。原来的 `< /etc/about` 仍能读出文件并回到提示符。改后使用同一条管道命令应只出现一次欢迎语，三个多余参数行全部消失。 [改前串口记录](../../.cache/b58-shell-baseline-ub85ygLp/serial.log#L78)

**P0（协作者复验）。** 构建和进程回归用 `make -j4`、`make test`、`make test-process`。在 WSL 运行 `make qemu CONSOLE_MODE=user`，出现 TinyOS 提示符后，逐行输入下表中的命令。

| 在 TinyOS 中输入 | 观察结果 |
| --- | --- |
| `/bin/worker abc \| /bin/worker --stdin` | 收到一次欢迎语和一行 `[worker] arg: abc`，两个孩子退出，回到提示符。 |
| `/bin/missing \| /bin/worker --stdin` | 左边报告 exec 失败，右边读到 EOF，shell 回到提示符。随后再执行合法管道仍能成功。 |
| `/bin/worker \|` | 拒绝空右侧，回到提示符。 |
| `/bin/worker --stdin < /etc/about` | 仍输出 `TinyOS builtin fs` 并回到提示符。 |

协作者另在隔离副本中让左孩子推迟写入，观察右边先读空后依然收到完整数据；对照左右进程的退出记录，避免把左边直接写控制台误判为管道接通。P1 可验证第二次 fork 失败时的收集路径。

### 首次接线复核

正式 QEMU 中合法管道直接回到提示符。左孩子用 `!= 0` 检查 `user_dup2(ends[1], 1)`，而成功返回目标 FD 1，所以在 exec 前退出 126。隔离副本仅将这处判断改为 `< 0`，带参数的管道随即准确输出欢迎语和参数 abc，原输入重定向也通过。正式版本还需在创建管道前拒绝无效语法；空右侧在 `strlen` 触发了地址 0 的用户读异常。 [正式串口](../../.cache/b58-review-n76ybllf/serial.log) · [单行对照](../../.cache/b58-dup2-check-oaqhdjoj/serial.log)

2026-12-04 用当前源码隔离复验，空右侧已报 `[shell] invalid line`，原重定向已读到 `TinyOS builtin fs`。合法带参管道仍直接回到提示符，左孩子将 `dup2` 返回的 1 判作失败。固定 P0 待完成。 [本次串口](../../.cache/b58-pre-migration-bcivt3rg/serial.log)

### 提取 run_pipeline 后复验（2026-12-04）

正式 QEMU 中，两处 `dup2` 已按负值判断失败。单次带参管道和原输入重定向输出正确。同一 shell 连续执行六次带参管道，前三次输出正确，后三次只返回提示符。父 shell 成功收集左孩子后提前返回，右孩子的进程槽未收集。空右侧打印错误后仍启动孩子，右孩子在 `strlen(NULL)` 触发读异常；双管道仍执行，左命令不存在时无诊断。将 `ls` 当普通参数也被拒绝。内核构建、4 项宿主测试和进程回归通过。 [连续执行](../../.cache/b58-result-aronm2cv/repeated.log#L78) · [空右侧](../../.cache/b58-result-aronm2cv/empty-right.log#L78) · [进程回归](../../.cache/process-regression/20261204-173923-3/results.json)

宿主隔离探针让 worker 先读到一个字节，随后写入返回 `-2`。当前 `continue` 回到读取循环，导致下一次读到 EOF 后以 0 退出，写入只尝试了一次。待补对当前缓冲区的写入重试及短写处理。 [探针记录](../../.cache/b58-result-aronm2cv/worker-write-probe.log)

### 固定 P0 通过（2026-12-04）

父 shell 在创建管道前检查两个命令，分别接好两个孩子的标准输出和标准输入。父进程关闭自己的管道两端，按 PID 收集已创建的孩子。左右任一侧 exec 失败都会向控制台的 FD 2 报错。worker 遇到短写时只推进已发送的字节数，遇到暂满则保留同一段缓冲区，yield 后重试。

- 正式 shell 在同一次 QEMU 启动里执行 22 条命令。连续六次带参管道均准确输出欢迎语和参数。两侧 exec 失败、空命令、重复管道、参数上限、内置命令作为普通参数和原有输入重定向的结果均符合预期。 [正式串口](../../.cache/b58-final-FWRkB302/regular-serial.log#L78)
- 在隔离副本中让左孩子延迟两个 tick，右孩子先读到暂空，随后收到完整输出；父 shell 在返回提示符前收集 PID 1 和 2。 [延迟写入与收集](../../.cache/b58-final-FWRkB302/delayed-serial.log#L79)
- 宿主探针模拟短写与暂满，逐字节核对了 19 字节二进制输入和 63 字节欢迎语及参数输出。内核构建、4 项宿主测试和进程回归通过。 [worker 探针](../../.cache/b58-worker-complete-ATXiG45k/results.log) · [进程回归](../../.cache/process-regression/20261204-175609-129/results.json)

另外验证了 P1。在隔离副本中让第二次 fork 第一次返回失败，父 shell 打印错误、关闭两端并收集唯一的左孩子，随后在同一 shell 再运行正常管道，输出完整并收集两个孩子。 [故障注入串口](../../.cache/b58-second-fork-2ciax7nk/forkfail-serial.log#L78)

## 4. 验收后的理解题

1. 左孩子已执行 `dup2(4, 1)`，再关闭 4，为什么还能通过 1 写？这时父 shell 的 1 通往哪里？
2. 左孩子退出后，右孩子已经读完缓冲区。父 shell 若还持有 4，右孩子下一次读会得到什么？父 shell 关闭 4 后呢？
3. 如果父 shell 创建左孩子后立刻等待它退出，左孩子又要写超过 256 字节，谁能读走已写入的字节？应该把等待移到哪里？

### 作者原答与核对（2026-12-04）

1. **FD 引用。** 原答：“close(4) 只是删掉左孩子 FD 表里的 4 号槽，并减少一次引用计数，只要 FD 1 还指向同一个 OpenFile，管道写端就还活着，父 shell 的 FD 1 仍然指向控制台”。正确。左孩子的 `dup2` 和 `close` 都只改自己的 FD 表。
2. **暂空与 EOF。** 原答：“再读一次只会WOULD_BLOCK,读不到数据，可是依然开着写端口，关掉FD4就是EOF”。正确。在题设中，管道已读空，父 shell 的 FD 4 是最后一个写端引用。右孩子请求读至少一个字节时，关闭前返回 `-2`，关闭后再次读返回 `0`。 [管道读取](../../kernel/fs/pipe_buffer.cpp#L34)
3. **创建与等待的顺序。** 原答：“左孩子等待数据被取走之后再次写入父进程等待左孩子退出，右孩子没有创建，应该左右孩子都被创建之后父进程关闭自己的读写再等待”。正确。写满 256 字节后，左孩子重试剩余的 44 字节。此时父进程若一直等待，便执行不到创建右孩子的那一步，管道始终腾不出空间。先创建两个孩子，父进程就可以关闭两端并依次收集两个 PID，右孩子在父进程等待期间也能运行。 [shell 接线和等待](../../user/shell/execute.c#L86)
