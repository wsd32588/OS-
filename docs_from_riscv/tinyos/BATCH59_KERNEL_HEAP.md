# B59 内核堆与伙伴分配

2026-12-05，实现及固定 P0 通过。

目标是让内核按运行时的大小申请工作缓冲区。以前 `cat_file()` 在栈上放一个固定的 64 字节数组，本批让它向内核堆申请缓冲区。先把整个调用链走通，再用同一套接口支撑 `kstring`。

## 1. 一页内存分成谁来管

rCore 启动时把一段固定内存交给伙伴分配器。TinyOS 也在启动时划出一段内存，来源是 `pmm_alloc_page()` 给的一页。页交给堆以后，`kmalloc()` 可以把这一页拆成许多小块，同时交给不同的调用方。`kfree()` 归还块，整页继续由堆持有。 [本地 rCore 第四章笔记](../rcore/CHAPTER04_ADDRESS_SPACES.md#3-内核堆动态使用固定区域) · [TinyOS PMM](../../include/mm/physical/pmm.h)

| 去哪里看 | 哪一步用到 |
| --- | --- |
| [`kernel/boot/main.cpp`](../../kernel/boot/main.cpp) | `kernel_main` 初始化 PMM，启用内核页表，然后调用 `tinyos::mm::initialize_heap()`。 |
| [`include/mm/heap.hpp`](../../include/mm/heap.hpp) | 堆的启动入口和供调用方使用的分配、释放声明。 |
| [`include/mm/heap/buddyarea.hpp`](../../include/mm/heap/buddyarea.hpp) | `tinyos::mm::BuddyArena` 的完整类声明，含字段和私有搜索函数。 |
| [`kernel/mm/heap/heap.cpp`](../../kernel/mm/heap/heap.cpp) | 文件内的 `g_arena` 管理启动页。堆的入口和 `BuddyArena` 的函数都在这里实现。 |
| [`kernel/debug/file_view.cpp`](../../kernel/debug/file_view.cpp) | `tinyos::debug::cat_file()` 申请工作缓冲区，边读边输出，结束时释放。 |
| [`kernel/mm/mm.mk`](../../kernel/mm/mm.mk) · [`test/CMakeLists.txt`](../../test/CMakeLists.txt) | 内核和宿主的 `tinyos_test_kernel` 都编译同一份 `heap.cpp`。 |

## 2. 函数声明和字段

`include/mm/heap.hpp` 中的三个入口：

```cpp
namespace tinyos::mm {
// 启用内核页表后调用，从 PMM 取一页。重复调用复用已经登记的页。
bool initialize_heap() noexcept;

// bytes 是请求字节数。返回 16 字节对齐的地址，无法分配时返回 nullptr。
void* kmalloc(std::size_t bytes) noexcept;

// ptr 是仍有效的分配起点。nullptr 可以直接交回。
void kfree(void* ptr) noexcept;
}
```

`include/mm/heap/buddyarea.hpp` 中的类声明，下面把每个函数和字段放在一起：

```cpp
#pragma once

#include <cstddef>

namespace tinyos::mm {

class BuddyArena {
public:
    BuddyArena() noexcept = default;
    BuddyArena(const BuddyArena&) = delete;
    BuddyArena& operator=(const BuddyArena&) = delete;

    // base 是页首地址，bytes 是整段区域的容量。本批只接收一页。
    bool attach_region(void* base, std::size_t bytes) noexcept;
    [[nodiscard]] bool attached() const noexcept { return base_ != nullptr; }

    // bytes 是调用方请求的字节数，ptr 是先前返回的块起点。
    void* allocate(std::size_t bytes) noexcept;
    void release(void* ptr) noexcept;

private:
    enum class BlockState : unsigned char { Free, Split, Used };

    static constexpr std::size_t kPageSize = 4096;
    static constexpr std::size_t kMinBlockSize = 16;
    static constexpr std::size_t kNodeCount =
        2 * (kPageSize / kMinBlockSize) - 1;

    // 从 blocks_[node] 开始找。offset 和 block_size 定位当前块，
    // wanted 是向上取整之后的目标块大小。
    std::byte* allocate_from(std::size_t node, std::size_t offset,
                             std::size_t block_size, std::size_t wanted) noexcept;

    std::byte* base_{};                 // 借用的页首地址，空值表示尚未登记。
    BlockState blocks_[kNodeCount]{};   // 每个槽只存一段内存当前的状态。
};

}
```

`blocks_` 有 511 个槽。整页可以拆到 256 个最小块，连同这 256 个叶槽的各级父槽，一共 `2 * 256 - 1` 个槽。每个槽的下标就能推导出位置关系和范围：

| 槽位 | 管的页内范围 | 大小 |
| --- | --- | ---: |
| `blocks_[0]` | `[0, 4096)` | 4096 |
| `blocks_[1]` | `[0, 2048)` | 2048 |
| `blocks_[2]` | `[2048, 4096)` | 2048 |
| `blocks_[3]` | `[0, 1024)` | 1024 |
| `blocks_[4]` | `[1024, 2048)` | 1024 |

下标 `node` 的左右子槽是 `2 * node + 1` 和 `2 * node + 2`。`Free` 表示这段内存可以整块分配，`Used` 表示它已经作为一次分配交出，`Split` 表示两半各自有状态。即使两半分别被占用，父槽也保持 `Split`，这样释放其中一半时还能定位到原来的分配。只有父槽是 `Split` 时才读取子槽。页里装的是调用方的数据，所有状态都放在 `BuddyArena` 对象的 `blocks_` 中。

## 3. 动手顺序

### 第一步 登记一块测试内存

先在 `kernel/mm/heap/heap.cpp` 写 `BuddyArena::attach_region()`。在宿主测试里用 `alignas(4096) std::byte page[4096]{};` 当作启动页，调用 `arena.attach_region(page, sizeof(page))`。`page` 要活到 `arena` 用完为止。

函数体先检查 `base` 是否有效且整页对齐、`bytes` 是否等于 `kPageSize`，以及 `attached()` 是否已经为真。检查通过后，将 `base` 存入 `base_`，把 `blocks_[0]` 标为 `Free`。第一次传入测试页应返回 `true`，再登记一次应返回 `false`。此时整页是一块可分配空间，分配搜索可以从槽 0 开始。

### 第二步 从能分整页做到能分半页

在同一文件写 `BuddyArena::allocate()` 和它调用的 `allocate_from()`。入口先检查区域是否已登记、请求是否在 `1..4096` 之间，然后把 `wanted` 从 16 翻倍到能容纳 `bytes` 的最小块大小。用 `allocate_from(0, 0, kPageSize, wanted)` 进入搜索。

`allocate_from()` 可以按三段组织：

1. **处理当前块。** 先看 `blocks_[node]`。`Used` 就返回空。当前块大小等于 `wanted` 时，`Free` 可以取走并标成 `Used`，`Split` 则返回空。先用 `allocate(4096)` 验证这一段，第一次得到 `page`，再次申请得到 `nullptr`。
2. **准备两半。** 当前块更大时计算 `half = block_size / 2`。若当前块是 `Free`，把它改成 `Split`，两边的子槽初始化为 `Free`。本来就是 `Split` 时，保留子槽已有的状态。
3. **挑一半递归。** 左半传当前 `offset`，右半传 `offset + half`，两边块大小都传 `half`，`wanted` 继续沿用。左边找到就直接返回它给出的指针，左边返回空才查右边。

换一个新登记的 `arena` 来试 `allocate(1024)`。第一次应到 `allocate_from(3, 0, 1024, 1024)`，返回 `page`。第二次槽 3 已是 `Used`，应到 `allocate_from(4, 1024, 1024, 1024)`，返回 `page + 1024`。如果第一次写成 `base_ + wanted`，入口就会偏右 1024 字节。定位这种偏差时，先核对命中的 `node` 和 `offset`，再看返回地址的计算。

### 第三步 先定位释放，再合并

写 `BuddyArena::release()` 时先做定位。调用方给 `ptr`，函数检查地址在页内后，算出 `target_offset`。从槽 0 开始，沿途保存 `node`、`block_start` 和 `block_size`。遇到 `Split` 就以 `block_start + block_size / 2` 为分界决定往哪半边走，更新下标、起点和块大小。停下时，只有 `Used` 且 `target_offset == block_start` 才能把这个槽标为 `Free`。

沿用上面的两块 1024 字节。释放 `page + 1025` 应保留槽 4 的 `Used`，释放 `page + 1024` 应走 `0 → 1 → 4` 并释放槽 4。槽 3 仍在使用，这时尝试申请 4096 字节会返回空。

定位写通后，在 `blocks_[node]` 已经变成 `Free` 的地方加向上合并。只要当前槽有父槽，就用 `(node - 1) / 2` 找它，再检查这个父槽的左右子槽。两边都是 `Free` 才能把父槽设为 `Free`，并从父槽继续往上。释放 `page` 后应依次合回槽 1 和槽 0，`allocate(4096)` 应重新返回 `page`。

### 第四步 接到真实启动和调用方

前面三个函数通过宿主验证后，在 `heap.cpp` 接 `initialize_heap()`、`kmalloc()` 和 `kfree()`。`initialize_heap()` 先查 `g_arena.attached()`，已登记则复用。首次调用时用 `pmm_alloc_page()` 取页，将地址和 `PAGE_SIZE` 交给 `g_arena.attach_region()`。取页失败返回 `false`，登记失败先归还 PMM，归还失败触发 panic。`kmalloc()` 和 `kfree()` 分别把字节数和指针交给同一个 `g_arena` 的 `allocate()` 和 `release()`。`kernel_main` 在启用内核页表后调用初始化，`cat_file()` 的接法见下一节。 [分配与释放实现](../../kernel/mm/heap/heap.cpp) · [宿主验证](../../test/test_kernel_console.cpp)

## 4. 首个调用方与扩展位置

`cat_file()` 用 `min(file.bytes.size(), 64)` 得到 `capacity`，一次申请一块工作缓冲区。`data` 保存交回给 `kfree()` 的原始指针，`buffer` 是覆盖 `capacity` 个字节的视图。这里的 `offset` 是文件内偏移。每次 `read_at(offset, buffer)` 返回正数 `count`，`cat_file()` 就输出这 `count` 个字节并把文件偏移推进 `count`。EOF 或读失败后都释放 `data`。空文件直接返回 `0`，申请失败返回 `-1` 且输出为空。 [现有 `cat_file`](../../kernel/debug/file_view.cpp)

`attach_region()` 是区域登记入口。当前 `g_arena` 只登记一页，运行期由 `kdbg` 的单个控制台任务调用堆。以后增加容量时，堆可以管理多个 arena，分配时选择有空间的区域，释放时按地址找到所属区域，继续使用相同的 `kmalloc/kfree` 调用。单次跨页分配需要一段连续的虚拟地址，可在堆内增加由 VM 供给的路径。增加调用上下文时也要明确同步方式。

## 5. 固定 P0

由协作者集中验证，作者可以用同一组观察点自查。

- 宿主分配多个小块，检查起点 16 字节对齐，写入各自请求范围后逐一读回。归还一块后，仍存活的小块数据完整。
- 在新的一页内申请两个 2048 字节块。只释放其中一个时，4096 字节申请失败。两个都释放后，同一页能重新分配完整的 4096 字节。验证 `kmalloc(0)` 和 `kmalloc(SIZE_MAX)` 返回空，`kfree(nullptr)` 不改变堆状态。
- QEMU 启动时在页表启用后记录堆初始化前后的 PMM 可用页数，差值为一页。进入 `kdbg` 后重复运行 `cat /etc/about`，输出和原来一致，每次都回到提示符。隔离探针检查命令前后的堆页数和 PMM 可用页数相同。

常规验证运行 `make test` 和 `make test-process`。真实入口运行 `make qemu CONSOLE_MODE=kdbg`，在串口输入 `cat /etc/about` 两次。

## 验收记录

- 宿主 4 项 CTest 通过。37 字节申请占 64 字节块，释放时保留相邻块数据。两个 2048 字节块都释放后，原地址可重新分配整页。覆盖未登记、空申请、超大申请、块内指针及 `cat` 耗尽时无输出。 [宿主日志](../../.cache/b59-heap-86pdUg/host/Testing/Temporary/LastTest.log)
- QEMU 原版和隔离探针各输入两次 `cat /etc/about`，两次均输出 `TinyOS builtin fs` 后回到提示符。探针记录堆初始化前后的 PMM 可用页数为 31613 和 31612，每次 `cat` 都恢复整页可用，命令期间的 PMM 可用页数相同。 [原版串口](../../.cache/b59-heap-86pdUg/kdbg-serial.log) · [探针串口](../../.cache/b59-heap-86pdUg/probe-serial.log)
- `make test-process` 的 27 项进程回归及 `make test-qemu` 的两个回滚探针通过。 [进程回归](../../.cache/process-regression/20261205-183013-3/results.json)

## B61 开始时补充类型分配接口

`kmalloc(bytes)` 和 `kfree(ptr)` 继续管理字节块。`kmalloc<T>(bytes)` 返回类型化的原始存储，省略 `bytes` 时取 `sizeof(T)`，小于 `alignof(T)` 的非零申请会扩大到满足对齐。`knew<T>(args...)` 取块后用 placement new 调用构造函数，`kdelete(ptr)` 先析构完整对象再还块。目标机的 `<new>` 提供原地构造所需的 placement 重载。 [堆接口](../../include/mm/heap.hpp) · [目标机 `<new>`](../../freestanding/new)

内核构建、4 项宿主 CTest 和进程回归通过。宿主与隔离 QEMU 均验证了构造、析构、整页回收和耗尽时返回空。宿主另外检查了 64 字节对齐和小于 `sizeof(T)` 的原始存储请求。 [宿主日志](../../.cache/heap-object-GIIbuz/host.log) · [QEMU 探针](../../.cache/heap-object-GIIbuz/probe-serial.log) · [进程回归](../../.cache/process-regression/20261205-232902-4/results.json)
