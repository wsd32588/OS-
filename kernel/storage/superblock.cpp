#include "storage/superblock.hpp"

namespace tinyos::storage {
int decode_superblock(
    std::span<const unsigned char> bytes,
    std::uint64_t device_sector_count,
    SuperblockLayout &out
) noexcept {
    // 超级块固定占一个完整扇区，短读/长读都视为损坏。
    if (bytes.size() != 512) {
        return -1;
    }

    /*
     * 前 7 个字段是连续的小端序 u32：
     * magic/version/total/四个区间长度。
     *
     * 这里手动拼字节而不是直接做未对齐的 u32 指针转换，
     * 既避免对齐要求，也明确磁盘格式是小端序。
     */
    uint32_t buffer[7]{};
    for (size_t i = 0; i < 7; ++i) {
        const size_t offset = i * 4;
        buffer[i] =
            static_cast<uint32_t>(bytes[offset]) |
            static_cast<uint32_t>(bytes[offset + 1]) << 8 |
            static_cast<uint32_t>(bytes[offset + 2]) << 16 |
            static_cast<uint32_t>(bytes[offset + 3]) << 24;
    }

    // 魔数 "TOS1" 的小端序表示；版本目前只接受 1。
    if (buffer[0] != 0x31534f54U || buffer[1] != 1) {
        return -1;
    }

    // 第 28 字节之后是保留区，必须全 0，防止未来格式被误读。
    for (size_t i = 28; i < 512; ++i) {
        if (bytes[i] != 0) {
            return -1;
        }
    }

    uint32_t total_sectors = buffer[2];
    uint32_t inode_bitmap_sectors = buffer[3];
    uint32_t inode_table_sectors = buffer[4];
    uint32_t data_bitmap_sectors = buffer[5];
    uint32_t data_sectors = buffer[6];

    // 每个区间都必须至少占一个扇区；空磁盘布局没有意义。
    if (total_sectors != device_sector_count ||
        inode_bitmap_sectors <= 0 ||
        inode_table_sectors <= 0 ||
        data_bitmap_sectors <= 0 ||
        data_sectors <= 0) {
        return -1;
    }

    /*
     * 布局必须完整覆盖设备：
     *   1 个超级块 + inode bitmap + inode table
     *   + data bitmap + data 区 = total_sectors。
     *
     * 用 uint64_t 计算，避免四个 u32 相加时溢出。
     */
    const std::uint64_t layout_sectors =
        std::uint64_t{1} + inode_bitmap_sectors + inode_table_sectors
        + data_bitmap_sectors + data_sectors;
    if (layout_sectors != total_sectors) {
        return -1;
    }

    SuperblockLayout candidate{};
    candidate.total_sectors = total_sectors;

    /*
     * 从扇区 1 开始依次排列四个区间。
     * start 始终指向“下一个空闲扇区”，每登记一个区间就向后推进。
     */
    std::uint32_t start = 1;

    candidate.inode_bitmap = {start, inode_bitmap_sectors};
    start += inode_bitmap_sectors;

    candidate.inode_table = {start, inode_table_sectors};
    start += inode_table_sectors;

    candidate.data_bitmap = {start, data_bitmap_sectors};
    start += data_bitmap_sectors;

    candidate.data = {start, data_sectors};

    // 全部校验通过后才写 out，失败时保持调用方原值。
    out = candidate;
    return 0;
}

}
