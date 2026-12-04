#pragma once

#include <cstdint>
#include <span>
#include "storage/superblock.hpp"

namespace tinyos::storage {

/*
 * 数据块分配位图。
 *
 * 位图固定占一个 512 字节扇区，共 4096 个 bit：
 *   bit i == 1 -> data 区的第 i 个扇区已被占用
 *   bit i == 0 -> 空闲
 *
 * bit i 对应绝对扇区：
 *   layout.data.start_sector + i
 *
 * 位在字节内按 LSB-first 排列：bit 0 是 bytes[0] 的 bit 0，
 * bit 8 是 bytes[1] 的 bit 0，依此类推。
 *
 * data_sector_count 是数据区可分配扇区数，必须 <= 4096。
 */

/*
 * 从位图中分配第一个空闲 bit。
 *
 * 成功：返回 0，把 bit 置 1，并通过 out_bit 返回该 bit 的下标。
 * 失败：返回 -1，位图保持不变。
 *
 * 失败原因包括：
 *   - bitmap 不是正好 512 字节；
 *   - data_sector_count 为 0 或超过 4096；
 *   - 数据区已经没有空闲 bit。
 */
[[nodiscard]] int allocate_data_bit(
    std::span<unsigned char> bitmap,
    std::uint32_t data_sector_count,
    std::uint32_t& out_bit
) noexcept;

/*
 * 释放一个数据 bit。
 *
 * 成功：返回 0，把 bit_index 对应的 bit 清 0。
 * 失败：返回 -1，位图保持不变。
 *
 * 失败原因包括：
 *   - bitmap 不是正好 512 字节；
 *   - data_sector_count 为 0 或超过 4096；
 *   - bit_index 越界；
 *   - bit_index 本来就是 0（重复释放）。
 */
[[nodiscard]] int free_data_bit(
    std::span<unsigned char> bitmap,
    std::uint32_t data_sector_count,
    std::uint32_t bit_index
) noexcept;

[[nodiscard]] int allocate_inode_bit(
    std::span<unsigned char> bitmap,
    const SuperblockLayout& layout,
    std::uint32_t& out_inode_id
)noexcept;

}
