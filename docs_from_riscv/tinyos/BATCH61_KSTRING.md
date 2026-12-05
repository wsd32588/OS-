# B61 用 KString 保存字符串副本

2026-12-05，实现及固定 P0 通过。

## 1. 先看一次保存路径

假设调试台从一段会被复用的字符缓冲区读到 `/etc/about`。调用方可以直接写 `KString saved{path, 10}` 来保存这条路径。构造函数经 `KString::assign()` 申请 11 字节，把 10 个字符复制进去，再写入末尾的 `\0`。之后 `saved.view()` 借用的是新副本，`saved` 离开作用域时归还这块内存。以 `\0` 结尾的输入可以直接写成 `KString saved{"/etc/about"}`。 [B60 字符串视图](BATCH60_KSTRING_VIEW.md) · [内核堆接口](../../include/mm/heap.hpp)

真实内核验证用隔离版 `kdbg`。探针在 `task_a()` 里覆盖原路径后，用 `saved.view()` 查找 `/etc/about`。这样能用现有文件服务验证副本的寿命，调试台的命令集可以继续沿用现有入口。 [调试台任务](../../kernel/boot/private/demo_tasks.cpp#L59) · [文件查找声明](../../include/services/files.hpp)

## 2. 从已有的 `include/lib/kstring.hpp` 开始

把占位类 `String` 命名为 `tinyos::KString`，与 `KStringView` 对应。头文件定义完整类型，函数体写在 `lib/kstring.cpp`。

```cpp
#pragma once

#include <cstddef>

#include "lib/kstring_view.hpp"

namespace tinyos {

class KString {
public:
    KString() noexcept = default;
    explicit KString(const char* text) noexcept;
    KString(const char* data, std::size_t size) noexcept;
    ~KString() noexcept;

    KString(const KString&) = delete;
    KString& operator=(const KString&) = delete;

    // 失败构造与有效空串都能安全读取，valid() 区分两者。
    [[nodiscard]] bool valid() const noexcept;

    // 修改旧字符串需要先准备好副本。失败时保留旧状态。
    [[nodiscard]] bool assign(const char* text) noexcept;
    [[nodiscard]] bool assign(KStringView source) noexcept;

    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] const char* c_str() const noexcept;

    // 借用当前字符。成功改写字符串或销毁对象后，需要重新取视图。
    [[nodiscard]] KStringView view() const noexcept;

private:
    char* data_{};         // 指向自己拥有的堆块，空状态用 nullptr。
    std::size_t size_{};  // 内容字节数，末尾的 '\0' 另占一字节。
    bool valid_{true};     // 默认构造和成功写入后均为有效。
};

}
```

`KString{"cat"}` 和 `KString{data, size}` 都能直接构造。TinyOS 的内核禁用异常，因此构造失败由 `valid()` 返回 `false` 表示，此时对象持有零字节。合法空串的 `valid()` 为 `true`。已有对象用 `assign()`，调用方可直接检查返回值。`assign(nullptr)` 或非空长度配空指针返回 `false`。需要在之后恢复一个构造失败的对象时，可再次调用 `assign()`。

`source.size()` 由视图提供。长度大于零时，调用方保证对应字节在 `assign()` 复制期间可读。视图中的零字节也按长度复制，`size()` 和 `view()` 给出完整内容，`c_str()` 供按 `\0` 读的调用方使用。`KString` 使用 B59 的内核堆，当前调用沿用单一运行上下文的约定。

## 3. 按顺序写 `lib/kstring.cpp`

1. **先写空对象和析构。** `valid()` 读 `valid_`，`size()` 读 `size_`，`c_str()` 在 `data_` 为空时返回字面量 `""`，有存储时返回 `data_`。`view()` 用 `c_str()` 和 `size_` 构造视图。默认对象应满足 `valid()`、`size() == 0` 和 `c_str()[0] == '\0'`。析构把 `data_` 交给 `tinyos::mm::kfree()`，它接受空指针。 [堆函数声明](../../include/mm/heap.hpp)
2. **写 `assign(KStringView)` 的起始检查。** 先读 `source.size()`。长度为零时，释放旧块，把 `data_` 和 `size_` 恢复为空状态，令 `valid_ = true`，返回 `true`。长度非零时检查 `source.data()`，并防止 `length + 1` 溢出，可用 `<limits>` 中的 `std::numeric_limits<std::size_t>::max()` 判断。再用 `tinyos::mm::kmalloc<char>(length + 1)` 申请一块候选内存。申请失败直接返回 `false`，此时还没写对象的字段。 [目标机的 `<limits>`](../../freestanding/limits) · [类型分配接口](../../include/mm/heap.hpp)
3. **候选块分配成功后，再复制和提交。** 用 `kcstrcpy(source.data(), candidate, length)` 复制恰好 `length` 个字节，并在下标 `length` 写 `\0`。直到这里，才释放 `data_` 原来指向的块，再把候选地址和长度保存进对象，令 `valid_ = true`。这个顺序允许 `saved.assign(saved.view())`。因为复制完成前旧块仍有效，`source.data()` 就算指向旧块也能正常读取。 [复制函数](../../include/lib/kcstring.hpp)
4. **把直接构造接到已经写好的 `assign()`。** `assign(const char*)` 检查空指针，再用 `KStringView::from_c_string(text)` 转给 `assign(KStringView)`。三个字段完成默认初始化后，在单参数构造函数体写 `valid_ = assign(text)`，在双参数构造函数体写 `valid_ = assign(KStringView{data, size})`。用 `KString{"cat"}` 和 `KString{bytes, 3}` 自查，后者的 `bytes` 可以是 `{'c', 'a', 't'}`。两种构造成功后都应有长度 3 和末尾的零字节。 [视图声明](../../include/lib/kstring_view.hpp)
5. **登记构建。** 在 `lib/lib.mk` 的 `KERNEL_SRCS` 加 `lib/kstring.cpp`，在 `test/CMakeLists.txt` 的 `tinyos_test_kernel` 里也加入同一源文件。已有宿主控制台测试会初始化一页内核堆，验收可以直接复用这个夹具。 [内核清单](../../lib/lib.mk) · [宿主清单](../../test/CMakeLists.txt#L18) · [宿主堆初始化](../../test/test_kernel_console.cpp#L372)

如果第一次改写就失败，检查堆是否初始化、`kmalloc()` 收到的是否是 `length + 1`。如果 `saved.assign(saved.view())` 读到了旧块之外的数据，先检查旧块是在复制之前还是之后释放的。

## 4. 固定 P0

由协作者集中验证。实现时可以用下面的结果自查。

| 场景 | 预期 |
| --- | --- |
| 用 `KString{"cat"}` 和 `KString{bytes, 3}` 直接构造，随后改写 `bytes` | 两者均有效，`view()` 仍等于 `cat`，长度为 3，`c_str()[3]` 为零。 |
| `saved.assign(saved.view())` | 成功，仍能读到原内容。再用空视图赋值，得到长度 0 的空串。 |
| `saved` 持有 `cat`，再传入一段有 4095 个可读字节的视图 | 新申请需要完整一页。旧块仍占用堆内空间，本次返回 `false`，旧地址、长度和字节都能继续使用。 |
| 占满堆后直接构造 `KString{"cat"}` 和 `KString{""}` | 前者 `valid()` 为 `false`，后者仍是有效空串。释放占用的堆块后，可以用 `assign("cat")` 恢复失败对象。 |
| `saved` 离开作用域 | 在这个只有该测试对象占用的堆里，下一次 `kmalloc(4096)` 能拿回整页，检查完再归还。 |
| 隔离 QEMU 探针 | 在 `task_a()` 中保存 `/etc/about` 后覆盖源数组，用 `saved.view().data()` 和 `.size()` 构造路径 `span`。`tinyos::fs::lookup_file()` 仍能找到原文件。探针结束归还字符串，随后 `kdbg` 正常接收 `cat /etc/about`。 |

```sh
make -j4 CONSOLE_MODE=kdbg
make test
make qemu CONSOLE_MODE=kdbg
```

## 验收记录

- RISC-V 构建与 4 项宿主 CTest 通过。验证了两种直接构造、原缓冲区覆盖、含内嵌 `\0` 的赋值、自身视图赋值、分配失败时旧内容保留、空串和析构后整页回收。 [宿主验证代码](../../test/test_kernel_console.cpp#L165) · [构建日志](../../.cache/b61-kstring-tE4Ed1/build.log) · [宿主日志](../../.cache/b61-kstring-tE4Ed1/host.log)
- 隔离 QEMU 中，`KString{path, size}` 保存路径后覆盖了源数组，仍能查到 `/etc/about`。探针确认作用域退出后整页可以分配，并区分占满堆时构造失败与有效空串，随后 `kdbg` 正常执行 `cat /etc/about`。 [串口日志](../../.cache/b61-kstring-tE4Ed1/probe-serial.log)
- 2026-12-06 恢复作者的 `kcstrlen` 和 `kcstrcpy`，共用在 `KStringView::from_c_string()` 和 `KString::assign()`。两参数 `kcstrcpy` 按 C 字符串复制，带长度的重载保留长度范围内的零字节，两者都写入末尾 `\0`。目标编译期检查、4 项宿主 CTest、隔离 QEMU 路径探针均复验通过。 [共用头](../../include/lib/kcstring.hpp) · [宿主复验](../../.cache/b61-kcstring-nTXHio/host.log) · [串口复验](../../.cache/b61-kcstring-nTXHio/probe-serial.log)
