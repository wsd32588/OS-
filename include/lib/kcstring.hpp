#pragma once

#include <cstddef>

namespace tinyos {

[[nodiscard]] constexpr std::size_t kcstrlen(const char* data) noexcept {
    if (data == nullptr) {
        return 0;
    }

    std::size_t length = 0;
    while (data[length] != '\0') {
        ++length;
    }
    return length;
}

// 复制 length 个字节并补结束符。两个范围须分开，目标要有 length + 1 字节。
constexpr void kcstrcpy(const char* source, char* destination, std::size_t length) noexcept {
    for (std::size_t i = 0; i < length; ++i) {
        destination[i] = source[i];
    }
    destination[length] = '\0';
}

// 从 C 字符串复制，目标容量由调用方保证。空源指针沿用原来的空操作。
constexpr void kcstrcpy(const char* source, char* destination) noexcept {
    if (source != nullptr) {
        kcstrcpy(source, destination, kcstrlen(source));
    }
}

}
