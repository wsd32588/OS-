# BATCH53 管道缓冲区与两端状态

2026-11-28 进入第七章。先做一条固定容量的内存字节流。在宿主测试里，一个调用方写入 `00 41 ff`，另一个调用方按原顺序读到这三个字节。写端关闭后，读端仍能取走已排队的字节，读完才得到 EOF。

本批验收停在内核缓冲区。后续再把同一个对象交给一对 FD，通过 `fork` 让父子进程各用一端，最后接 shell 的 `|`。

从已有的 `< /etc/about` 一直追到两个进程通过 `|` 传字节，见 [第七章导读](PIPE_PRIMER.md)。

## 1. 一次读请求

1. 写端调用 `tinyos::fs::PipeBuffer::write()`，把字节追加到环形队列尾部。读端调用 `tinyos::fs::PipeBuffer::read_current()`，从队首取一个前缀，供调用方复制。
2. `read_current()` 只读取当前前缀。调用方交付成功后，才用 `tinyos::fs::PipeBuffer::commit_read()` 前移队首。交付失败时，同一次读取仍能重试。接 FD 后，[file_syscall.cpp](../../kernel/fs/file_syscall.cpp) 现有 `tinyos::fs::syscall_read()` 会继续负责先 `user_copy_to()` 再提交这两步。
3. 队列为空时，写端还开着就返回 `-2`，表示以后可能有数据。写端已经关闭才返回 `0`，表示真正的 EOF。写端关闭时，队列里已有的数据仍优先交付。

[input_queue.hpp](../../include/console/input_queue.hpp) 中的 `tinyos::console::InputQueue` 已经有 FIFO、回绕和先读后提交。管道复用这套队列算法，在外面加上读端和写端是否还开的状态。

## 2. 实现位置与约定

1. 把已有队列的声明和实现迁到 `include/lib/byte_queue.hpp`，定义为 `tinyos::ByteQueue<Capacity>`。队列对象自带 `Capacity` 字节数组，模板容量必须大于零。原有方法沿用，用 `using InputQueue = tinyos::ByteQueue<256>;` 保留控制台类型名。模板实现放在头文件里，在 [Makefile](../../Makefile) 和 [test/CMakeLists.txt](../../test/CMakeLists.txt) 移除旧的队列实现条目。既有控制台调用和测试继续使用原来的接口。
2. 在 `include/fs/pipe_buffer.hpp` 声明 `tinyos::fs::PipeBuffer`，在 `kernel/fs/pipe_buffer.cpp` 实现。加入现有内核与宿主构建。对象里面放一个 256 字节的 `ByteQueue` 和两个 `bool`，新对象的读写两端默认打开。

```cpp
#include <cstddef>
#include <span>

#include "lib/byte_queue.hpp"

namespace tinyos::fs {

class PipeBuffer {
public:
    static constexpr std::size_t kCapacity = 256;

    long write(std::span<const unsigned char> source) noexcept;
    long read_current(std::span<unsigned char> destination) const noexcept;
    int commit_read(std::size_t count) noexcept;
    void close_read_end() noexcept;
    void close_write_end() noexcept;

private:
    ByteQueue<kCapacity> queue_{};
    bool read_open_{true};
    bool write_open_{true};
};

}
```

| 操作 | 约定 |
| --- | --- |
| `write` | 自己的写端已关闭，返回 `-1`。有效写端接收空输入时返回 `0`。有字节要写时，读端已关闭返回 `-1`，队列已满返回 `SYSCALL_ERR_WOULD_BLOCK`（`-2`）。有空间时逐字节 `try_push`，返回实际写入的前缀长度，允许短写。 |
| `read_current` | 自己的读端已关闭，返回 `-1`。有效读端接收空目标时返回 `0`。目标非空时先调用队列的 `read_current()`，有数据就返回实际字节数。队列为空时，根据写端状态返回 `-2` 或 `0`。 |
| `commit_read` | 读端打开时转交队列检查和消费。调用方只提交已交付的字节数。请求超过队列字节数时返回 `-1`，保留队列。读端关闭后返回 `-1`。 |
| `close_read_end`、`close_write_end` | 清除各自的打开状态。重复调用仍保持关闭。写端关闭后，已排队的字节等待读端取完。 |

队列只负责存取字节，`PipeBuffer` 负责判断暂时空、EOF 和对端关闭。两端的状态属于同一个 `PipeBuffer`。后续接 FD 时，只有一个端点的最后一个打开文件引用释放，才调用对应的关闭方法。

## 3. 固定 P0

协作者负责宿主用例。先用独立对象验证以下场景，再复跑控制台与进程回归。

| 场景 | 预期 |
| --- | --- |
| 暂时为空、交付重试和 EOF | 新对象正长度读返回 `-2`。写入 `00 41 ff` 后读两字节，重复读仍得到 `00 41`。提交两字节后关闭写端，下一次读得到 `ff`，提交后才返回 `0`。 |
| 满队列、短写与回绕 | 写满 256 字节后再写一字节返回 `-2`。消费队首三字节后尝试写四字节，返回 `3`。剩余旧数据和新写入的三个字节按次序交付。 |
| 拒绝路径 | 关闭读端后写一个字节返回 `-1`。队列有三字节时提交四字节返回 `-1`，随后仍能读到原样的三字节。 |
| 既有回归 | `make -j4`、`make test`、`make test-process` 通过。控制台现有回绕、空读和复制失败后重试用例继续通过。 |

```bash
make -j4 kernel/fs/pipe_buffer.o
make -j4
make test
make test-process
```

## 4. 首轮检查（2026-11-29）

`make -j4 kernel/fs/pipe_buffer.o`、`make -j4`、4 项既有 CTest 和 27 项 QEMU 进程回归通过。进程回归记录见 `.cache/process-regression/20261129-020111-3/results.json`。现有宿主构建尚未把 `kernel/fs/pipe_buffer.cpp` 加入 `tinyos_test_kernel`，所以单独把该源文件和宿主探针编译、链接后运行。探针通过 11/29 项，编译命令和输出见 `.cache/batch53-review.UXUAtInY/commands.log` 与 `host_probe.log`。

1. `PipeBuffer::write()` 写入三个字节后返回 `0`，只剩三个位置时写入四个字节会实际塞入三个却返回 `-1`。应返回成功入队的字节数，非空输入且一个字节也写不下时返回 `-2`。校验按写端关闭、空输入、读端关闭的顺序进行。输入长度可以超过容量，队列限制实际写入量。
2. `PipeBuffer::read_current()` 拒绝两字节的目标缓冲区，也把写端尚开的空队列当成 EOF。读端有效时，空目标直接返回 `0`。非空目标先交给队列，有数据就返回字节数。队列无数据且写端打开时返回 `-2`，写端已关闭时返回 `0`。
3. `PipeBuffer::commit_read()` 应检查 `read_open_`。当前写端关闭后仍能读出 `ff`，但提交失败，导致 `ff` 留在队首，读端到不了 EOF。当前读端关闭后也仍能消费数据。
4. 宿主构建的 `tinyos_test_kernel` 还需加入 `kernel/fs/pipe_buffer.cpp`。内核 Makefile 已包含该文件。

两端关闭的方法、队列回绕后读出的字节顺序，以及过量提交保留队列都符合预期。待上述问题集中修正后复验 B53。

### 第二轮复验（2026-11-29）

宿主 CMake 已接入 `pipe_buffer.cpp`。读取、重复读取与提交、关闭写端后排空及 EOF 均符合预期。内核构建、4 项 CTest、27 项 QEMU 进程回归通过。原定向探针通过 25/29 项，剩余问题集中在 `write()`。

- 只剩三个空位时写四个字节，队列实际入队三个，`pushed` 却计了四次。应在 `try_push` 返回 `false` 时结束循环，只对成功入队计数。
- 空管道写 257 字节应返回 256，当前容量校验提前返回 `0`。原探针随后的大缓冲区读取失败也源于此时队列仍空。
- 写端还开着时，空输入应先返回 `0`。当前读端关闭时返回 `-1`，补测满队列时返回 `-2`。顺序应是检查写端关闭、处理空输入、检查读端关闭，再尝试入队。

定向日志见 `.cache/batch53-recheck.ipIznTne/host_probe.log` 和 `empty-full.log`，进程回归见 `.cache/process-regression/20261129-115026-4/results.json`。

### 固定 P0 通过（2026-11-29）

写入先处理写端关闭、空输入和读端关闭，再逐字节尝试入队。每次成功才增加计数，首次入队失败就停。空管道收到 257 字节时返回 256，只剩三个槽时收到四字节返回 3，满队列接到空输入时返回 0。单独编译测试的命令在 WSL 的项目根目录执行。

```bash
c++ -std=c++20 -Wall -Wextra -Wpedantic -iquote include \
    .cache/batch53-review.UXUAtInY/host_probe.cpp kernel/fs/pipe_buffer.cpp \
    -o .cache/batch53-final.UZg1SS2y/host_probe
.cache/batch53-final.UZg1SS2y/host_probe
```

原宿主探针 29/29 项通过，满队列空写补测通过。`make -j4 kernel/fs/pipe_buffer.o`、`make -j4`、`make test` 的 4 项 CTest，以及 `make test-process` 的 27 项 QEMU 进程回归均通过。日志见 `.cache/batch53-final.UZg1SS2y/` 和 `.cache/process-regression/20261129-115538-4/results.json`。本批功能验收停在缓冲区，FD 接线排在下一步。

## 5. 验收后的三道理解题

1. 队列里有 `A B C`，读端先取两个字节，复制到用户空间失败。下一次读两个字节会得到什么？哪一步决定队首移动？
2. 写端关闭时队列里还有一个字节。读端连续读、提交、再读，哪一次返回 EOF？
3. 容量为 256，当前还剩两个空位。写端传四个字节，返回值是多少？调用方重试时从哪一个字节继续？

### 作者原答（2026-11-29）

> 下一次只会读到1个字节，commit才是负责提交的，这里负责队首移动
>
> 第二次就会返回EOF，因为第一次提交只会就无法写入，然后commit_read之后size = 0，队内为空
>
> 会直接return false然后然后2，因为pushed == 2,调试放重试时候从第三个字节开始继续

### 集中澄清

1. 下次仍得到 `A B`，返回 `2`。第一次从队列取出 `A B` 时，`read_current()` 只复制字节。用户复制失败时，`syscall_read()` 在调用 `commit_read()` 前返回，队列仍为 `A B C`。作者判断 `commit_read()` 决定队首移动是对的。只有成功提交 `2` 之后才剩下 `C`。 [用户复制与提交](../../kernel/fs/file_syscall.cpp#L112) · [队首与长度更新](../../include/lib/byte_queue.hpp#L44)
2. 第二次正长度读返回 `0`，即 EOF。第一次读返回 `1`，提交后队列长度变成 `0`。写端在题目起点已关闭，所以此时同时满足队列为空和写端已关。写端还开着时，同样的空读会返回 `-2`。 [EOF 条件](../../kernel/fs/pipe_buffer.cpp#L33)
3. `write()` 返回 `2`。第三个字节的 `try_push()` 返回 `false`，退出写入循环。实际成功入队两次，所以 `pushed == 2`。等队列有空间后，从第三个字节继续。 [短写实现](../../kernel/fs/pipe_buffer.cpp#L21)
