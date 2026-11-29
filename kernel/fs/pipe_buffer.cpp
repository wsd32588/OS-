#include "fs/pipe_buffer.hpp"

namespace tinyos::fs {
long PipeBuffer::write(
    std::span<const unsigned char> source
) noexcept {
    if (source.empty() || source.size() > kCapacity || !write_open_ || queue_.full()) {
        return -1;
    }

    for (size_t i = 0; i < source.size(); ++i) {
        if (!queue_.try_push(source[i])) {
            return -1;
        }
    }

    return 0;
}

long PipeBuffer::read_current(
    std::span<unsigned char> destination
) const noexcept {
    if (destination.empty() || destination.size() != kCapacity || !read_open_) {
        return -1;
    }

    return queue_.read_current(destination);
}

int PipeBuffer::commit_read(
    std::size_t count
) noexcept {
    if (!write_open_) {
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