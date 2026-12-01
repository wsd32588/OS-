#include "fs/pipe_buffer.hpp"

#include "task/syscall.h"

namespace tinyos::fs {
long PipeBuffer::write(
    std::span<const unsigned char> source
) noexcept {
    if (!write_open_) {
        return -1;
    }

    if (source.empty()) {
        return 0;
    }

    if (!read_open_) {
        return -1;
    }

    long pushed = 0;
    for (const unsigned char byte : source) {
        if (!queue_.try_push(byte)) {
            break;
        }

        ++pushed;
    }

    return pushed == 0 ? SYSCALL_ERR_WOULD_BLOCK : pushed;
}

long PipeBuffer::read_current(
    std::span<unsigned char> destination
) const noexcept {
    if (!read_open_) {
        return -1;
    }

    if (destination.empty()) {
        return 0;
    }

    if (queue_.empty()) {
        if (!write_open_) {
            return 0;
        }
        return SYSCALL_ERR_WOULD_BLOCK;
    }

    return queue_.read_current(destination);
}

int PipeBuffer::commit_read(
    std::size_t count
) noexcept {
    if (!read_open_) {
        return -1;
    }

    return queue_.commit_read(count);
}

void PipeBuffer::close_read_end() noexcept {
    read_open_ = false;
}

void PipeBuffer::close_write_end() noexcept {
    write_open_ = false;
}
}
