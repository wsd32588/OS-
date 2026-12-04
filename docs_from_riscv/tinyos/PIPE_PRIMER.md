# TinyOS 第七章入门：从标准输入到管道

第六章里，`/bin/worker --stdin` 可以从一个文件读取内容。第七章沿用这套 `read`、`write` 和 FD，让一个进程从**另一个进程正在写的字节流**读取内容。管道就是内核内存中的一条字节流，有一个读端、一个写端，以及两端共用的一份缓冲区。

## 1. 从已经能运行的命令出发

在 WSL 的 TinyOS 项目根目录启动用户 shell。

```bash
make qemu CONSOLE_MODE=user
```

出现 `tinyos>` 后，在 TinyOS 里输入下面第一行。

```text
tinyos> /bin/worker --stdin < /etc/about
TinyOS builtin fs
tinyos>
```

`/etc/about` 对应内核里的一段内置文本。这条命令由 shell 创建一个子进程，在子进程中打开 `/etc/about`，用 `dup2` 把子进程的 FD `0` 接到这个文件，再执行 worker。worker 从 `0` 读，把字节写给 `1`。它的 FD `1` 仍接着控制台，所以能在终端里看到 `TinyOS builtin fs`。父 shell 自己的 `0` 和 `1` 仍接着控制台。 [内置文件](../../kernel/boot/private/boot_stages.cpp#L40) · [shell 的重定向](../../user/shell/execute.c#L126) · [worker 的读写循环](../../user/worker/main.c#L34)

这条命令已用 B52 保留的内核复验。复验在 WSL 执行的是下面的命令，`-o kernel.elf` 让 Make 直接使用该副本中已有的内核。串口记录位于该工作区的 `.cache/pipe-primer-baseline.hbpa_mpj/serial.bin`。

```bash
make -C /home/asus/tinyos/.cache/batch52-qemu.l7qNQDQX/source \
    -o kernel.elf qemu CONSOLE_MODE=user
```

## 2. 把输入的来源换成另一个进程

接好 `|` 后，可以用下面这条 TinyOS 命令观察目标行为。左边的 worker 打印默认欢迎语，右边的 worker 从标准输入读到 EOF，再把收到的字节输出到终端。这是后续 shell 接线的示例。

```text
tinyos> /bin/worker | /bin/worker --stdin
Hello from TinyOS worker.
tinyos>
```

假设创建管道时，shell 拿到 `3` 和 `4` 两个空闲 FD，分别接到读端和写端。shell 让左进程把写端 `4` 接到自己的标准输出 `1`，让右进程把读端 `3` 接到自己的标准输入 `0`。接好后，字节走这条路线。

```text
左进程 write(1, ...)
  → 写端 OpenFile
  → 内核 PipeBuffer 里的 256 字节队列
  → 读端 OpenFile
  → 右进程 read(0, ...)
  → 右进程 write(1, ...)
  → 控制台
```

| 对象 | 它记住什么 |
| --- | --- |
| FD | 进程自己的表下标。左边的 `1` 和右边的 `1` 属于两张表，可以接到不同对象。 |
| `OpenFile` | 内核里的打开对象。按这条路线，管道的读端和写端各有一个打开对象，分别允许读和写，两者都关联同一个 `PipeBuffer`。 |
| `PipeBuffer` | 一条管道的内存对象，保存未读的字节和两端的开关状态。进程通过系统调用访问它。 |
| `ByteQueue<256>` | `PipeBuffer` 自己的环形队列。新字节进队尾，读端从队首取，消费过的槽可回绕复用。控制台用同一个模板，控制台和每条管道各有自己的数组。 |

`dup2` 复制的是对同一个打开对象的引用。例如 `dup2(4, 1)` 成功后，左进程的 `4` 和 `1` 暂时都接着同一个写端。关掉左进程的 `4` 后，`1` 仍可写。`fork` 也是复制引用到孩子自己的 FD 表，`exec` 换程序时保留这张表。 [现有 FD 继承和 dup2](../../kernel/fs/file_descriptor_table.cpp#L139) · [现有 exec](../../kernel/task/user_task_exec.cpp#L231)

## 3. 跟着三个字节走一遍 B53

假设写端写入 `A B C`。用户态和 FD 接线完成后，写系统调用会先用写进程的页表把用户字节复制到内核，再由写端把它们放进队尾。读端申请两个字节时，队列先把 `A B` 交给内核临时缓冲区。读系统调用用读进程的页表把它们复制到用户缓冲区，成功后才提交 `2`，队首这时才移到 `C`。用户复制若失败，队首仍是 `A`，读端可以重试。B53 在宿主直接调用 `PipeBuffer` 的方法，先验证这套取数和提交的顺序。 [现有用户复制和提交](../../kernel/fs/file_syscall.cpp#L67) · [写入口](../../kernel/fs/file_syscall.cpp#L140)

有了 `C`，可以看清「现在没数据」和「以后也没数据」的区别。下表都假设调用方请求读写至少一个字节。

| 发生什么 | B53 的结果 |
| --- | --- |
| 此时写端关闭，队里还有 `C` | 读端先得到 `C`。提交之后再读，返回 `0`，这表示 EOF。 |
| 队列已空，写端还开着 | `read_current()` 返回 `-2`，以后可能还有数据。 |
| 队列还剩两个空位，写端要写四个字节 | 接收前两个字节，返回 `2`。调用方后续从第三个字节继续。已经满了时返回 `-2`。 |
| 读端已关闭，写端还想写字节 | `write()` 返回 `-1`，这条管道已经没有接收者。 |

`-2` 是 TinyOS 已有的 `SYSCALL_ERR_WOULD_BLOCK`。现有 shell 在控制台暂时读空时会 `yield` 后再试。以后接管道时，右进程可能先运行，当前 worker 的 `--stdin` 循环会把任何负值当错误。如果示例里的 `read` 直接返回 `-2`，右进程就需要对它让出 CPU 后重试。B53 先把这两种空队列的情况区分清楚。 [shell 读取重试](../../user/shell/input.c#L31) · [worker 的读取重试](../../user/worker/main.c#L39)

## 4. 谁负责关掉哪一端

两边都从 shell `fork` 出来，最初会继承 `3` 和 `4`。接线后，FD 应该是下面这样，原始的 `3` 和 `4` 都已经关闭。

| 进程 | 仍然持有的管道引用 |
| --- | --- |
| 左进程 | 自己的 `1` 接写端。 |
| 右进程 | 自己的 `0` 接读端。 |
| 父 shell | 两端的原始 FD 都已关闭，可以等两个子进程退出。 |

左进程退出时，内核清理它的 FD。如果这时写端的最后一份引用被释放，右进程就可以在读空后得到 EOF。假如父 shell 或右进程自己还留着一个写端 FD，写端依然开着。右进程读空后拿到的是 `-2`，父 shell 可能一直在等它退出。这也是为什么 shell 要先让左右两个进程都能运行，关掉多余的 FD，再等它们。现有退出路径已经会清理进程的 FD，后续要把现有的引用释放与管道的端点状态接起来。 [进程退出](../../kernel/task/user/user_task_exit.cpp#L53) · [打开对象引用释放](../../kernel/fs/open_file.cpp#L173)

## 5. 第七章目前走哪几步

| 进度 | 做的是什么 | 到哪一步能看到什么 |
| --- | --- | --- |
| 已有基础 | 标准 FD、`read/write/close`、`fork/exec`、`dup2`、`<`。 | QEMU 里用 `/bin/worker --stdin < /etc/about` 看到内置文件内容。 |
| B53 已验收 | 将已有队列提成 `ByteQueue<Capacity>`，在 `PipeBuffer` 中加读端、写端和 EOF 的含义。 | WSL 的宿主测试直接构造一个管道缓冲区，观察进队、读取、提交、关闭和返回值。 |
| [B54 已验收](BATCH54_PIPE_FDS.md#固定-p0-通过2026-11-30) | `user_pipe()` 给调用者两个 FD。两端复用现有读写入口，`fork` 和 `close` 负责端点的引用寿命。 | QEMU 中用户程序通过两个 FD 写入和读回，父子进程验证最后一个写端关闭后读到 EOF。 |
| [B58 已验收](BATCH58_SHELL_PIPE.md) | shell 创建管道，启动左、右两个子进程，重绑各自的 `1` 和 `0`，关闭多余引用并等待退出。 | 在 TinyOS 提示符输入 `/bin/worker \| /bin/worker --stdin`，看到输出后返回提示符。 |

第七章的路线参考 rCore 的标准 I/O、管道和重定向。rCore 同章还讲信号，TinyOS 的第七章以 B58 的 shell 单管道收尾。 [TinyOS 路线图](../TINYOS_EVOLUTION.md) · [rCore 第七章目录](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter7/index.html)

B53 中，`ByteQueue` 先回答「下一批能拿到哪些字节」，`PipeBuffer` 再回答「队列空了，是等数据还是到 EOF」。B54 把这套行为接到进程自己的 FD 表。 [B53 实现和宿主验证](BATCH53_PIPE_BUFFER.md) · [B54 实现任务](BATCH54_PIPE_FDS.md)
