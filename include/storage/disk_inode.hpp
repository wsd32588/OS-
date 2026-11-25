#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "storage/superblock.hpp"

namespace tinyos::storage {

/*
 * 磁盘 inode 记录大小：32 字节。
 * 一个 512 字节扇区刚好容纳 16 条 inode 记录。
 *
 * inode 记录布局（小端序）：
 *   offset 0  u32 kind        : 1 = 普通文件，2 = 目录
 *   offset 4  u32 size_bytes  : 内容长度，目录最多 512 字节
 *   offset 8  u32 data_sector : 连续数据扇区的起点，空内容时为 0
 *   offset 12..31             : 保留，必须全 0
 *
 * inode 0 是根目录，目录内容是一组 32 字节目录项。
 */
inline constexpr std::size_t kDiskInodeRecordSize = 32;

/*
 * 目录项大小：32 字节。
 *
 *   offset 0..27 : 文件名，NUL 填充，最大 27 字节 + NUL
 *   offset 28..31: 目标 inode 编号，小端序 u32
 */
inline constexpr std::size_t kDiskDirectoryEntrySize = 32;

/*
 * inode 记录在磁盘上的位置。
 *
 * sector      : 包含该 inode 记录的 inode table 扇区；
 * byte_offset : 记录在该扇区内的字节偏移，总是 32 的倍数。
 */
struct DiskInodeLocation {
    std::uint32_t sector{};
    std::size_t byte_offset{};
};

/*
 * 解码后的 inode。
 *
 * 注意：kind 在 decode 时被校验，但不保存在这个结构里；
 * 上层通过调用 decode_disk_inode（普通文件）或
 * decode_disk_directory_inode（目录）来选择期望类型。
 */
struct DiskInode {
    std::uint32_t size_bytes{};
    std::uint32_t data_sector{};
};

/*
 * 计算 inode_id 对应的 inode 记录位置。
 *
 * 公式：
 *   sector      = inode_table.start_sector + inode_id / 16
 *   byte_offset = (inode_id % 16) * 32
 *
 * 如果 inode_id 超出 inode table 的扇区范围，返回 -1。
 * 成功返回 0，并写入 out。
 */
int locate_disk_inode(
    const SuperblockLayout& layout,
    std::uint32_t inode_id,
    DiskInodeLocation& out
) noexcept;

/*
 * 解码一条普通文件 inode 记录（kind == 1）。
 *
 * 校验：
 *   - record 必须正好 32 字节；
 *   - kind 必须为 1；
 *   - 保留字节必须全 0；
 *   - size_bytes == 0 时 data_sector 必须为 0；
 *   - 非空时从 data_sector 开始的连续扇区必须全部落在 data_range 内。
 *
 * 成功返回 0 并写入 out；失败返回 -1，out 保持不变。
 */
int decode_disk_inode(
    std::span<const unsigned char> record,
    SectorRange data_range,
    DiskInode& out
) noexcept;

/*
 * 解码一条目录 inode 记录（kind == 2）。
 *
 * 除普通 inode 的校验外，还要求：
 *   - size_bytes 最多 512 字节，且必须是目录项大小 32 的整数倍。
 *
 * 成功返回 0 并写入 out；失败返回 -1，out 保持不变。
 */
int decode_disk_directory_inode(
    std::span<const unsigned char> reccord,
    SectorRange data_range,
    DiskInode& out
) noexcept;
}
