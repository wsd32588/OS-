#ifndef TINYOS_CONSOLE_CONSOLE_DEVICE_HPP
#define TINYOS_CONSOLE_CONSOLE_DEVICE_HPP
#include <span>
#include "console/console_io.hpp"
#include "console/input_queue.hpp"

namespace tinyos::console {
class ConsoleDevice {
public:
    constexpr ConsoleDevice() noexcept = default;

    // Complete providers can be installed at construction time. An
    // incomplete provider leaves the device unready so callers can check
    // ready() instead of using a separate configure() step.
    constexpr explicit ConsoleDevice(ConsoleIo io) noexcept
        : io_((io.try_read != nullptr && io.write != nullptr) ? io : ConsoleIo{}) {}

    ConsoleDevice (const ConsoleDevice&) = delete;
    ConsoleDevice& operator=(const ConsoleDevice&) = delete;
    ConsoleDevice (ConsoleDevice&&) = delete;
    ConsoleDevice& operator=(ConsoleDevice&&) = delete;

    int configure(ConsoleIo io) noexcept;
    bool ready() const noexcept;
    long poll_input() noexcept;
    long read_current(std::span<unsigned char> destination) const noexcept;
    int commit_read(size_t count) noexcept;
    long write(std::span<const unsigned char> source) const noexcept;
    bool enqueue_input(unsigned char byte) noexcept;
private:
    InputQueue input_{};
    ConsoleIo io_{};
};
}
#endif
