#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

#include "storage/error_code.hpp"
#include "storage/block_cache.hpp"
#include "storage/superblock.hpp"
namespace tinyos::storage {

struct DiskInode;

// 读取并解码普通文件的 inode。成功返回 0，失败返回 -1，并保留 out。
[[nodiscard]] int read_disk_file_inode(
    BlockCache& cache,
    const SuperblockLayout& layout,
    std::uint32_t inode_id,
    DiskInode& out
) noexcept;

/*
 * 从磁盘 inode 读取普通文件内容。
 *
 * 参数：
 *   cache       : 该设备的块缓存，必须以完整 512 字节扇区读写；
 *   layout      : 已经从超级块成功解码的布局；
 *   inode_id    : 普通文件 inode 编号（kind == 1）；
 *   offset      : 文件内字节偏移，不是磁盘扇区偏移；
 *   destination : 调用方目标缓冲区。
 *
 * 返回值：
 *   > 0 : 实际复制到 destination 的字节数；
 *   = 0 : 目标为空、文件为空，或 offset 已经到达/越过文件末尾；
 *   -1  : inode 定位/解码失败，或底层扇区读取失败。
 *
 * 目标缓冲区语义：
 *   - 失败时 destination 完全不修改；
 *   - 成功时只修改前缀 [0, 返回值)，其余字节保持原值。
 *
 * 普通文件内容位于连续扇区。本次最多交付 512 字节。
 * 需要更多数据时，调用方用返回的字节数推进偏移后继续读取。
 *
 * 典型顺序：
 *   1. 定位 inode 所在扇区；
 *   2. 读 inode 表扇区并解码；
 *   3. 检查空目标/EOF，将所需内容逐扇区读入暂存区；
 *   4. 读盘全部成功后交付 min(文件剩余, 目标容量, 512) 字节。
 */
[[nodiscard]] long read_disk_file_at(
    BlockCache& cache,
    const SuperblockLayout& layout,
    std::uint32_t inode_id,
    std::size_t offset,
    std::span<unsigned char> destination
) noexcept;

[[nodiscard]] int initialize_empty_file_inode(
    BlockCacheIO io,
    const SuperblockLayout& layout,
    std::uint32_t inode_id
) noexcept;

[[nodiscard]] StorageErrorCode write_empty_disk_file(
    BlockCacheIO io,
    const SuperblockLayout& layout,
    std::uint32_t inode_id,
    std::span<const unsigned char> source
) noexcept;
}
