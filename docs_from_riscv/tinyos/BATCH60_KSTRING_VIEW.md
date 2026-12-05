# B60 在内核调试台使用 KStringView

2026-12-05，实现及固定 P0 通过，三道理解题已归档。

## 1. 从 `cat /etc/about` 看要解决的问题

内核调试台收到这行命令后，`tinyos::debug::KernelConsole::execute_line()` 用 `line.subspan(start, i - start)` 找出第一个词，放进 `tokens[0]`。`tokens[0].data()` 指向 `c`，`tokens[0].size()` 是 3。原始行缓冲区的第 4 个字节是空格。原先的 `token_equals()` 已经按长度比较 token，本批把这条规则做成可复用的 `tinyos::KStringView`。 [当前分词和命令匹配](../../kernel/debug/console.cpp)

`KStringView` 只记录一段现有字符的地址和长度。复制一个视图只复制这两项。调试台在当前 `execute_line()` 里用完视图，随后可以复用行缓冲区。以后 `KString` 可以拥有堆上的字符，再用同样的方式借出一个视图。

## 2. 先在 `include/lib/kstring_view.hpp` 写类

下面是声明和字段，函数体留给作者写。`constexpr` 成员的定义也写在同一头文件，方便内核和宿主测试直接包含。

```cpp
#pragma once

#include <cstddef>

namespace tinyos {

class KStringView {
public:
    constexpr KStringView() noexcept = default;

    // 直接借用 size 个字符。size 为 0 时允许 data 为 nullptr。
    constexpr KStringView(const char* data, std::size_t size) noexcept;

    // text 由调用方保证有效且以 '\0' 结尾。视图的长度不算结尾的 '\0'。
    [[nodiscard]] static constexpr KStringView from_c_string(const char* text) noexcept;

    [[nodiscard]] constexpr const char* data() const noexcept;
    [[nodiscard]] constexpr std::size_t size() const noexcept;
    [[nodiscard]] constexpr bool operator==(KStringView other) const noexcept;

private:
    const char* data_{};       // 借用的首字符地址。
    std::size_t size_{};       // 调用方保证可读的字节数。
};

}
```

1. **先写双参数构造和两个访问器。** 用初始化列表保存 `data` 和 `size`，两个访问器分别读对应字段。拿 `const char bytes[] = {'c', 'a', 't'};` 自查，`KStringView{bytes, 3}` 的 `data()` 应等于 `bytes`，`size()` 应等于 3。默认构造得到空视图。双参数构造可以借用带空格或零字节的数据，由传入的长度决定范围。
2. **再写 `from_c_string()`，供固定命令名使用。** 从 `text[0]` 开始数到第一个 `\0`，把原来的 `text` 和数出的长度交给上一步的构造函数。`from_c_string("cat")` 得到长度 3，`from_c_string("")` 得到长度 0。调试台会把 `"help"`、`"cat"`、`"hex"` 传进来，这三个字面量都有结尾的 `\0`。
3. **最后写 `operator==()`。** 左边是当前对象，右边是 `other`。先比较 `size_` 和 `other.size_`，长度不同直接返回 `false`。长度相同就从下标 0 开始逐字节比较，到 `size_` 为止。遇到第一个不同字节返回 `false`，整段走完返回 `true`。两个空视图相等，此时循环读零个字节。先试 `{'c','a','t'}` 与 `"cat"`，再试 `"cat"` 与 `"cats"`、`"cat"` 与 `"cut"`，分别覆盖相等、长度不同、内容不同。

## 3. 接回 `KernelConsole::execute_line()`

在 `kernel/debug/console.cpp` 引入 `lib/kstring_view.hpp`。找到 `token_count == 0` 的检查，在它后面，用 `tokens[0].data()` 和 `tokens[0].size()` 建一个 `command`。这时已经确认有第一个词，可以访问 `tokens[0]`。 [命令匹配位置](../../kernel/debug/console.cpp#L74)

先改 `is_cat` 一处，接线可以写成下面这样：

```cpp
// 第一个词已经由分词逻辑给出了指针和长度。
const KStringView command{tokens[0].data(), tokens[0].size()};
constexpr KStringView kCatCommand = KStringView::from_c_string("cat");
const bool is_cat = command == kCatCommand;
```

接着把 `is_help` 和 `is_hex` 改用同一个 `command`，删掉失去调用点的 `token_equals()`。这里的 `tokens[1]` 仍作为路径传给文件服务。改完后，`cat /etc/about` 的 `command.size()` 是 3，命中 `cat` 分支。`cats /etc/about` 的 `command.size()` 是 4，应走未知命令分支。本批落点是新头文件和这三处命令比较，编译规则沿用现有配置。

## 4. 固定 P0

协作者集中验证，作者可以先用现有入口自查。

| 在哪里看 | 输入与预期 |
| --- | --- |
| 宿主检查 `KStringView` | 用一个没有零结尾的三字节数组借出 `cat`，视图地址与数组一致，比较等于字面量 `cat`。`cat` 与 `cats`、`cut` 都不等。两个空视图相等。 |
| 现有宿主控制台用例 | `help`、带空格的 `cat /etc/about` 和 `hex /etc/about` 仍命中原命令。未知命令继续返回原错误。 [现有用例](../../test/test_kernel_console.cpp#L177) |
| QEMU `kdbg` | `cat /etc/about` 输出 `TinyOS builtin fs`。紧接着输入 `cats /etc/about`，得到 `error: unknown command`。两次都回到 `kdbg>`。 |

```sh
make -j4
make test
make qemu CONSOLE_MODE=kdbg
```

## 5. 实现收尾与验收

作者完成了 `KStringView` 和调试台接线。首稿调用 C 版 `strlen()`，C++ 目标请求带参数类型的符号，与 C 目标导出的符号不同。共享头已加 C 语言链接保护。B60 收尾时，`from_c_string()` 改为就地数到结尾零字节，以便三条固定命令名能在编译期构建。 [共享 C 接口](../../include/lib/string.h) · [视图实现](../../include/lib/kstring_view.hpp) · [调试台调用](../../kernel/debug/console.cpp#L74)

- RISC-V 构建通过。宿主的编译期断言覆盖三字节非零结尾数组的地址和长度、相等、不同长度、不同内容以及空视图。4 项 CTest 全部通过。 [构建日志](../../.cache/b60-kstring-view-oMJkru/build.log) · [宿主日志](../../.cache/b60-kstring-view-oMJkru/host.log)
- QEMU 逐条核对 `help`、`cat /etc/about`、`cats /etc/about`、`hex /etc/about` 的完整输出和提示符。`cat` 打印内置文件，`cats` 报未知命令。 [串口日志](../../.cache/b60-kstring-view-oMJkru/serial.log)

## 6. 理解题

1. 输入 `  hex /etc/about`。分词结束时，`command.data()` 指向第几个字节，`command.size()` 是多少？构造 `command` 时，长度从哪里来？
2. 同一数组 `{'a', '\0', 'b', '\0'}` 分别传给 `KStringView{bytes, 3}` 和 `KStringView::from_c_string(bytes)`。两个视图的长度各是多少，比较相等吗？
3. 假设把 `command` 复制进一个全局变量，下一条命令覆盖控制台行缓冲区。全局变量的指针和长度会怎样？此时它所指向的字符是否还能代表旧命令？

### 作者原答

```text
command.data()指向"hex“的'h'， command.size()来自于from_c_string里的length
不等长，地址加长度的长度是3，但是使用函数的是2，因为遇到了'\0'
不能，因为存的是地址不是值
```

### 集中澄清

1. `command.data()` 指向 `h`，也就是下标 2 的第三个字节。分词时 `start = 2`，`i` 停在下标 5 的空格，`line.subspan(start, i - start)` 给 `tokens[0]` 的长度为 `3`。构造 `command` 时直接用 `tokens[0].size()`。右边用于匹配的 `kHexCommand` 才通过 `from_c_string("hex")` 数出长度。 [分词和匹配](../../kernel/debug/console.cpp#L55)
2. 两个视图的长度分别是 `3` 和 `1`。第一个 `\0` 在 `bytes[1]`，`from_c_string()` 读到它时就停，所以只计入前面的 `a`。`operator==()` 在长度检查处返回 `false`。 [视图构造与比较](../../include/lib/kstring_view.hpp#L17)
3. 复制出来的视图依旧保存原来的地址和长度。下一条命令覆盖那段缓冲区后，从这个地址读到的字节取决于新的缓冲区内容。要保存一份旧命令，需要由拥有存储的对象复制那几个字节。
