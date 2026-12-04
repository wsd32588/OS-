#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace tinyos::storage {

/*
 * BlockCache 与底层块设备的接口。
 *
 * read(sector, destination)：
 *   - destination 必须正好是 512 字节；
 *   - 成功返回 0，失败返回 -1。
 *
 * write(sector, source)：
 *   - source 必须正好是 512 字节；
 *   - 成功返回 0，失败返回 -1。
 *
 * 当前实现直接对接 TinyOS 的 virtio_block_read / virtio_block_write，
 * 也可以替换成宿主测试里的假设备。
 */
struct BlockCacheIO {
    int (*read)(std::uint64_t, std::span<unsigned char>) noexcept;
    int (*write)(std::uint64_t, std::span<const unsigned char>) noexcept;
};

/*
 * 单槽写回式（write-back）块缓存。
 *
 * 当前只缓存一个 512 字节扇区：
 *   - valid_ == true 表示槽内有有效数据；
 *   - sector_ 表示槽内是哪一块；
 *   - dirty_ == true 表示槽内内容比磁盘新，换出前必须先写回；
 *   - data_ 是槽内的 512 字节副本。
 *
 * 访问规则：
 *   - read(sector, dest)：
 *       命中 -> 直接从 data_ 复制给调用方；
 *       未命中 -> 如果旧槽是脏的，先 flush() 写回旧槽，
 *                 再从设备读新扇区；
 *   - write(sector, src)：
 *       如果目标不是当前槽，先 flush() 旧槽，
 *       再把新内容复制到槽内并标记 dirty_；
 *   - flush()：脏槽才真正调用 io_.write，成功后清 dirty_。
 *
 * 约束：
 *   - 所有读写接口都要求完整的 512 字节 span，
 *     上层若只想要部分字节，需要自己准备完整扇区缓冲再切片；
 *   - sector 必须 < sector_count_；
 *   - 当前没有并发保护，只适合单 hart、调用方串行访问。
 */
class BlockCache {
public:
    static constexpr std::size_t kSectorSize = 512;

    constexpr BlockCache(std::uint64_t sector_count, BlockCacheIO io) noexcept
        : sector_count_(sector_count), io_(io) {};

    // 单槽缓存不能被复制/移动，否则槽号和底层设备绑定关系会乱。
    BlockCache(const BlockCache&) = delete;
    BlockCache& operator=(const BlockCache&) = delete;
    BlockCache(BlockCache&&) = delete;
    BlockCache& operator=(BlockCache&&) = delete;

    /*
     * 读一个完整扇区。
     * destination.size() 必须等于 512；成功返回 0，失败返回 -1。
     * 失败时不保证 destination 内容。
     */
    [[nodiscard]] int read(std::uint64_t sector, std::span<unsigned char> destination) noexcept;

    /*
     * 写入一个完整扇区到缓存槽。
     * 只修改缓存，不立即写盘；真正落盘由后续 flush() 或换槽触发。
     * 成功返回 0，失败返回 -1。
     */
    [[nodiscard]] int write(std::uint64_t sector, std::span<const unsigned char> source) noexcept;

    /*
     * 把当前脏槽写回设备。
     * 槽不脏时直接返回 0；写失败返回 -1 并保留 dirty_，允许重试。
     */
    [[nodiscard]] int flush() noexcept;

    // 丢弃干净槽里的副本，让下次读取重新访问设备。
    void invalidate_clean() noexcept;

private:
    std::uint64_t sector_count_{};
    BlockCacheIO io_{};
    std::uint64_t sector_{};
    bool valid_{};
    bool dirty_{};
    unsigned char data_[kSectorSize]{};
};
}
