#include "storage/data_bitmap.hpp"
#include "storage/disk_inode.hpp"
namespace tinyos::storage {

static constexpr int find_first_zero(
    std::span<unsigned char> bitmap,
    std::size_t inode_count,
    std::uint32_t& out_bit
) noexcept {
    // 简单 first-fit：从低 bit 开始找第一个 0。
    for (std::size_t i = 0; i < inode_count; ++i) {
        const std::size_t byte_index = i / 8;
        const unsigned mask = 1U << (i % 8);

        // bit 为 0 表示该数据扇区空闲。
        if ((bitmap[byte_index] & mask) == 0) {
            // 先置位，再通过 out_bit 发布，保证返回成功时位图已经生效。
            bitmap[byte_index] =
                static_cast<unsigned char>(bitmap[byte_index] | mask);
            out_bit = i;
            return 0;
        }
    }

    // 所有 bit 都是 1，数据区耗尽。
    return -1;
}

int allocate_data_bit(
    std::span<unsigned char> bitmap,
    std::uint32_t data_sector_count,
    std::uint32_t& out_bit
) noexcept {
    // 位图必须正好是一个 512 字节扇区，最多描述 4096 个数据扇区。
    if (bitmap.size() != 512 ||
        data_sector_count == 0 ||
        data_sector_count > 4096) {
        return -1;
    }

    return find_first_zero(bitmap, static_cast<std::size_t>(data_sector_count), out_bit);
}

int free_data_bit(
    std::span<unsigned char> bitmap,
    std::uint32_t data_sector_count,
    std::uint32_t bit_index
) noexcept {
    if (bitmap.size() != 512 ||
        bit_index >= data_sector_count ||
        data_sector_count == 0 ||
        data_sector_count > 4096) {
        return -1;
    }

    const size_t byte_index = bit_index / 8;
    const unsigned mask = 1U << (bit_index % 8);

    // bit 为 0 说明本来就没分配；重复释放按错误处理。
    if ((bitmap[byte_index] & mask) == 0) {
        return -1;
    }

    bitmap[byte_index] =
        static_cast<unsigned char>(bitmap[byte_index] & ~mask);

    return 0;
}

int allocate_inode_bit(
    std::span<unsigned char> bitmap,
    const SuperblockLayout& layout,
    std::uint32_t &out_bit
) noexcept {
    if (bitmap.size() != 512 || layout.inode_bitmap.sector_count != 1) {
        return -1;
    }

    constexpr std::uint64_t inodes_per_sector = 512 / kDiskInodeRecordSize;
    const auto inode_count =
        std::uint64_t{layout.inode_table.sector_count} * inodes_per_sector;

    if (inode_count == 0 || inode_count > 4096 || (bitmap[0] & 1U) == 0) {
        return -1;
    }

    return find_first_zero(bitmap, static_cast<std::size_t>(inode_count), out_bit);
}

}
