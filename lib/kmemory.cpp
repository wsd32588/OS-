#include "lib/kmemory.hpp"

#include <cstdint>

#include "lib/string.h"

namespace tinyos {

void* kmemcpy(void* destination, const void* source, std::size_t count) noexcept {
    return count == 0 || destination == source ? destination : ::memcpy(destination, source, count);
}

void* kmemmove(void* destination, const void* source, std::size_t count) noexcept {
    if (count == 0 || destination == source) {
        return destination;
    }

    auto* output = static_cast<unsigned char*>(destination);
    const auto* input = static_cast<const unsigned char*>(source);
    const auto out_address = reinterpret_cast<std::uintptr_t>(output);
    const auto in_address = reinterpret_cast<std::uintptr_t>(input);
    if (out_address > in_address && out_address - in_address < count) {
        // 目标覆盖源的后半段，从末尾复制可保住还没读到的字节。
        for (std::size_t i = count; i != 0; --i) {
            output[i - 1] = input[i - 1];
        }
    } else if (in_address > out_address && in_address - out_address < count) {
        for (std::size_t i = 0; i < count; ++i) {
            output[i] = input[i];
        }
    } else {
        return kmemcpy(destination, source, count);
    }
    return destination;
}

void* kmemset(void* destination, int value, std::size_t count) noexcept {
    return count == 0 ? destination : ::memset(destination, value, count);
}

}
