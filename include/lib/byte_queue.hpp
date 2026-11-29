#ifndef TINYOS_LIB_BYTE_QUEUE_HPP
#define TINYOS_LIB_BYTE_QUEUE_HPP

#include <cstddef>
#include <span>

namespace tinyos {
template <std::size_t Capacity>
class ByteQueue {
    static_assert(Capacity > 0);

public:
    static constexpr std::size_t kCapacity = Capacity;
    constexpr ByteQueue() noexcept = default;

    bool try_push(unsigned char byte) noexcept {
        if (full()) {
            return false;
        }

        const std::size_t position = (head_ + size_) % kCapacity;
        bytes_[position] = byte;
        ++size_;
        return true;
    }

    std::size_t read_current(std::span<unsigned char> destination) const noexcept {
        if (destination.empty()) {
            return 0;
        }

        const std::size_t count = size_ > destination.size()
            ? destination.size()
            : size_;

        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t position = (head_ + i) % kCapacity;
            destination[i] = bytes_[position];
        }

        return count;
    }

    int commit_read(std::size_t count) noexcept {
        if (count > size_) {
            return -1;
        }

        head_ = (head_ + count) % kCapacity;
        size_ -= count;
        return 0;
    }

    std::size_t size() const noexcept {
        return size_;
    }

    bool empty() const noexcept {
        return size_ == 0;
    }

    bool full() const noexcept {
        return size_ == kCapacity;
    }

private:
    unsigned char bytes_[kCapacity]{};
    std::size_t head_{}; // 队首下标
    std::size_t size_{}; // 尚未消费的字节数
};
}

#endif
