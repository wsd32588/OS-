#include "services/console.hpp"

#include "console/console_device.hpp"
#include "console/console_irq.h"

namespace tinyos::console {
    
namespace {
constinit ConsoleDevice g_console_device{}; 
constinit ConsoleInputMode g_input_mode{ConsoleInputMode::KernelDebugger};
constinit bool g_irq_input_enabled{false};
}
bool console_user_io_enabled() noexcept {
    return g_console_device.ready() &&
        g_input_mode == ConsoleInputMode::UserProcesses;
}

int configure_console(
    ConsoleIo io,
    ConsoleInputMode mode
) noexcept {
    if (mode != ConsoleInputMode::UserProcesses &&
        mode != ConsoleInputMode::KernelDebugger) {
        return -1;
    }

    int res = g_console_device.configure(io);
    if (res == -1) {
        return res;
    }

    g_input_mode = mode;
    return 0;
}

bool console_ready() noexcept {
    return g_console_device.ready();
}

long poll_console_input() noexcept {
    if (g_irq_input_enabled) {
        return 0;
    }
    return g_console_device.poll_input();
}

long read_console_current(
    std::span<unsigned char> destination
) noexcept {
    return g_console_device.read_current(destination);
}

int commit_console_read(
    size_t count
) noexcept {
    return g_console_device.commit_read(count);
}

long write_console(
    std::span<const unsigned char> source
) noexcept {
    return g_console_device.write(source);
}

bool enable_irq_input() noexcept {
    if (!console_user_io_enabled()) {
        return false;
    }

    g_irq_input_enabled = true;
    return true;
}

bool irq_input_enabled() noexcept {
    return g_irq_input_enabled;
}

extern "C" bool console_enqueue_irq_byte(unsigned char byte) {
    return g_irq_input_enabled && g_console_device.enqueue_input(byte);
}
}
