#pragma once

#include <cstdint>
#include <span>

#include "storage/block_cache.hpp"
#include "storage/superblock.hpp"

namespace tinyos::storage {

/*
 * 在根目录中按文件名查找一个条目。
 *
 * 当前教学文件系统只有一层根目录：
 *   - 根目录固定使用 inode 0；
 *   - 根目录内容是若干 32 字节目录项；
 *   - 每个目录项 = 28 字节 NUL 填充文件名 + 4 字节小端序 inode 编号。
 *
 * 文件名约束：
 *   - 非空；
 *   - 长度 < 28（最多 27 个可见字节 + 结尾 NUL）；
 *   - 不能是 "." 或 ".."；
 *   - 不能包含 '/' 或 '\0'。
 *
 * 成功返回 0，并通过 out_inode_id 返回目标 inode 编号；
 * 未找到、名字非法、根目录 inode/数据损坏、底层读失败均返回 -1。
 *
 * 注意：目前不递归解析子目录，也不做路径分量拆分。
 */
[[nodiscard]] int lookup_root_file(
    BlockCache& cache,
    const SuperblockLayout& layout,
    std::span<const char> name,
    std::uint32_t& out_inode_id
) noexcept;

[[nodiscard]] int create_empty_root_file(
    BlockCacheIO io,
    const SuperblockLayout& layout,
    std::span<const char> name,
    std::uint32_t& out_inode_id
) noexcept;

[[nodiscard]] int read_root_directory_entry(
    BlockCache& cache, const SuperblockLayout& layout,
    std::uint64_t index, std::span<char> out_name
) noexcept;
}
