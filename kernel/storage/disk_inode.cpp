#include "storage/disk_inode.hpp"

namespace tinyos::storage {
// 从字节流中读取一个小端序 u32，避免未对齐指针访问。
static std::uint32_t read_u32_le(
    std::span<const unsigned char> record,
    std::size_t offset
) noexcept {
    std::uint32_t result{};
    for (std::size_t i = 0; i < 4; ++i) {
        result |= static_cast<std::uint32_t>(record[offset + i]) << (8 * i);
    }
    return result;
}

/*
 * 普通文件和目录共用的 inode 校验。
 *
 * expected_kind 决定这是普通文件（1）还是目录（2）。
 * 所有检查通过后才写 out，保证失败时输出参数不被污染。
 */
static int check_disk(
    std::span<const unsigned char> record,
    SectorRange data_range,
    DiskInode& out,
    uint32_t expected_kind
) noexcept {
    if (record.size() != kDiskInodeRecordSize) {
        return -1;
    }

    DiskInode disk_out{};

    // 字段顺序必须与磁盘格式一致：kind / size / data_sector。
    const auto kind = read_u32_le(record, 0);
    disk_out.size_bytes = read_u32_le(record, 4);
    disk_out.data_sector = read_u32_le(record, 8);

    // 目录内容必须由完整的 32 字节目录项组成，不能有半个目录项。
    if (expected_kind == 2) {
        if (disk_out.size_bytes % kDiskDirectoryEntrySize != 0 ||
            disk_out.size_bytes > 512) {
            return -1;
        }
    }

    if (kind != expected_kind) {
        return -1;
    }

    // inode 记录尾部 20 字节（offset 12..31）必须全 0，留给未来扩展。
    for (size_t i = 12; i < record.size(); ++i) {
        if (record[i] != 0) {
            return -1;
        }
    }

    // 非空内容的连续扇区必须全部落在数据区内。
    if (disk_out.size_bytes == 0) {
        if (disk_out.data_sector != 0) {
            return -1;
        }
    } else {
        const std::uint64_t needed =
            (std::uint64_t{disk_out.size_bytes} + 511) / 512;
        const std::uint64_t first = disk_out.data_sector;
        const std::uint64_t begin = data_range.start_sector;
        const std::uint64_t end = begin + data_range.sector_count;

        if (first < begin || first + needed > end) {
            return -1;
        }
    }

    out = disk_out;
    return 0;
}

int locate_disk_inode(
    const SuperblockLayout &layout,
    std::uint32_t inode_id,
    DiskInodeLocation &out
) noexcept {
    /*
     * 每扇区 16 条 inode，每条 32 字节。
     * inode_id / 16 得到表内扇区偏移；
     * inode_id % 16 得到该扇区内的记录槽位。
     */
    size_t sector_offset = inode_id / 16;

    if (sector_offset >= layout.inode_table.sector_count) {
        return -1;
    }

    out.sector = layout.inode_table.start_sector + sector_offset;
    out.byte_offset = (inode_id % 16) * kDiskInodeRecordSize;

    return 0;
}

int decode_disk_inode(
    std::span<const unsigned char> record,
    SectorRange data_range, DiskInode &out
) noexcept {
    // kind == 1: 普通文件。
    return check_disk(record, data_range, out, 1);
}

int decode_disk_directory_inode(
    std::span<const unsigned char> reccord,
    SectorRange data_range, DiskInode &out
) noexcept {
    // kind == 2: 目录；check_disk 会额外检查目录项大小整除。
    return check_disk(reccord, data_range, out, 2);
}
}
