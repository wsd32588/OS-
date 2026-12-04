#pragma once

#include <cstdint>
#include <span>

namespace tinyos::storage {

/*
 * 磁盘上的连续扇区区间，单位固定为 512 字节扇区。
 *
 * start_sector : 第一个扇区的绝对扇区号；
 * sector_count : 连续扇区数量；
 * 区间是左闭右开 [start_sector, start_sector + sector_count)。
 */
struct SectorRange {
    std::uint32_t start_sector{};
    std::uint32_t sector_count{};
};

/*
 * 超级块解码后得到的磁盘布局。
 *
 * 本教学文件系统固定从扇区 0 开始，布局顺序如下：
 *
 *   sector 0       : 超级块
 *   inode_bitmap   : inode 分配位图
 *   inode_table    : inode 表
 *   data_bitmap    : 数据块分配位图
 *   data           : 普通文件和目录的数据块
 *
 * 各区间首尾相接，没有空洞；所有区间长度之和必须等于 total_sectors。
 * 后续 disk_inode / disk_file / disk_directory 都只使用这里的区间，
 * 不在代码里硬编码具体的扇区号。
 */
struct SuperblockLayout {
    std::uint32_t total_sectors{};
    SectorRange inode_bitmap{};
    SectorRange inode_table{};
    SectorRange data_bitmap{};
    SectorRange data{};
};

/*
 * 解码设备扇区 0 的 512 字节超级块。
 *
 * 磁盘格式（前 7 个 32 位字段均为小端序）：
 *   u32 magic                    = 0x31534F54 ("TOS1")
 *   u32 version                  = 1
 *   u32 total_sectors            = 设备总扇区数
 *   u32 inode_bitmap_sectors
 *   u32 inode_table_sectors
 *   u32 data_bitmap_sectors
 *   u32 data_sectors
 *   [28, 512)                    = 保留区，必须全为 0
 *
 * 成功返回 0，并把布局写入 out；
 * 失败返回 -1，且不修改 out。
 *
 * 校验项：
 *   - bytes 长度必须正好是 512；
 *   - magic / version 必须匹配；
 *   - 保留区必须全为 0；
 *   - 所有区间长度必须非 0；
 *   - total_sectors 必须等于设备实际扇区数；
 *   - 超级块 + 四个区间的总扇区数必须正好等于 total_sectors。
 */
[[nodiscard]] int decode_superblock(
    std::span<const unsigned char> bytes,
    std::uint64_t device_sector_count,
    SuperblockLayout& out
) noexcept;

}
