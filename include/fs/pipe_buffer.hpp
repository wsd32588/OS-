#ifndef TINYOS_FS_PIPE_BUFFER_HPP
#define TINYOS_FS_PIPE_BUFFER_HPP

#include <cstddef>
#include <span>

#include "lib/byte_queue.hpp"
#include "lib/resource_slots.hpp"

namespace tinyos::fs {

class PipeBuffer {
public:
    static constexpr std::size_t kCapacity = 256;

    [[nodiscard]] long write(std::span<const unsigned char> source) noexcept;
    [[nodiscard]] long read_current(std::span<unsigned char> destination) const noexcept;
    [[nodiscard]] int commit_read(std::size_t count) noexcept;
    void close_read_end() noexcept;
    void close_write_end() noexcept;

private:
    ByteQueue<kCapacity> queue_{};
    bool read_open_{true};
    bool write_open_{true};
};

struct PipeSlot {
    PipeBuffer buffer{};
    unsigned live_ends{};
};

struct PipeTag;

template <std::size_t Capacity>
using PipeResSlot = ResourceSlots<PipeSlot, PipeTag, Capacity>;

}
#endif
