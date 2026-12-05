#ifndef TINYOS_CONSOLE_CONSOLE_IO_HPP
#define TINYOS_CONSOLE_CONSOLE_IO_HPP

#include <span>

namespace tinyos::console {
struct ConsoleIo {
    void* context{};
    int (*try_read)(void*) noexcept{};
    void (*write) (
        void*, std::span<const unsigned char>
    ) noexcept{};
};
}

#endif
