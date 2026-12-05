#pragma once

#include <cstddef>

namespace tinyos {

// 操作 count 个字节。kmemcpy 的两个范围须分开，kmemmove 允许重叠。
void* kmemcpy(void* destination, const void* source, std::size_t count) noexcept;
void* kmemmove(void* destination, const void* source, std::size_t count) noexcept;
void* kmemset(void* destination, int value, std::size_t count) noexcept;

template <typename T>
T* kmemcpy(T* destination, const void* source, std::size_t count) noexcept {
    return static_cast<T*>(tinyos::kmemcpy(static_cast<void*>(destination), source, count));
}

template <typename T>
T* kmemmove(T* destination, const void* source, std::size_t count) noexcept {
    return static_cast<T*>(tinyos::kmemmove(static_cast<void*>(destination), source, count));
}

template <typename T>
T* kmemset(T* destination, int value, std::size_t count) noexcept {
    return static_cast<T*>(tinyos::kmemset(static_cast<void*>(destination), value, count));
}

}
