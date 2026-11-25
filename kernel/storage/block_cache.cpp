#include "storage/block_cache.hpp"

namespace tinyos::storage {
void BlockCache::invalidate_clean() noexcept {
    if (!dirty_) {
        valid_ = false;
    }
}

int BlockCache::flush() noexcept {
    // 干净槽没有需要落盘的内容。
    if (!dirty_) {
        return 0;
    }

    /*
     * 只有 dirty_ 为真才写设备。
     * 写失败时保留 dirty_，下一次 flush/换槽可以重试。
     */
    if (io_.write(sector_,
            std::span<const unsigned char>{data_, kSectorSize}) != 0) {
        return -1;
    }

    dirty_ = false;
    return 0;
}

int BlockCache::read(
    std::uint64_t sector,
    std::span<unsigned char> destination
) noexcept {
    // 缓存以完整扇区为单位，不能只读部分字节。
    if (destination.size() != kSectorSize ||
        sector >= sector_count_) {
        return -1;
    }

    /*
     * 未命中：
     *   1. 如果当前槽是脏的，先写回旧扇区；
     *   2. 再从设备读入新扇区到 data_。
     *
     * 命中时直接跳过设备 I/O。
     */
    if (!valid_ || sector_ != sector) {
        if (flush() < 0) {
            return -1;
        }
        if (io_.read(sector,
            std::span<unsigned char>{data_, kSectorSize}) != 0) {
            return -1;
        }
    }

    // 把槽内容完整复制给调用方。
    for (size_t i = 0; i < destination.size(); ++i) {
        destination[i] = data_[i];
    }

    // 只有读成功后才更新槽身份。
    sector_ = sector;
    valid_ = true;

    return 0;
}

int BlockCache::write(
    std::uint64_t sector,
    std::span<const unsigned char> source
) noexcept {
    // 写缓存也要求完整扇区，并且底层必须提供 write 回调。
    if (source.size() != kSectorSize ||
        io_.write == nullptr ||
        sector >= sector_count_) {
        return -1;
    }

    /*
     * 要覆盖另一个扇区时，先把旧脏槽写回。
     * 如果写回失败，不能丢弃旧槽，直接返回错误。
     */
    if (!valid_ || sector_ != sector) {
        if (flush() < 0) {
            return -1;
        }
    }

    // 把新内容复制进缓存槽，但不立即访问设备。
    for (size_t i = 0; i < source.size(); ++i) {
        data_[i] = source[i];
    }

    valid_ = true;
    dirty_ = true;
    sector_ = sector;

    return 0;
}
}
