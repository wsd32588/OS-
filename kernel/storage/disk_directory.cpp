#include "storage/disk_directory.hpp"

#include <cstddef>

#include "storage/disk_inode.hpp"
#include "storage/error_code.hpp"
#include "storage/data_bitmap.hpp"
#include "storage/disk_file.hpp"

namespace tinyos::storage {
namespace {

// 目录项中文件名字段占 28 字节，剩余 4 字节放 inode 编号。
constexpr std::size_t kNameFieldSize = 28;

/*
 * 校验一个文件名。
 *
 * 注意这里要求 name.size() < 28，而不是 <= 28：
 * 文件名最多 27 字节，第 28 字节必须留给结尾 NUL。
 */
template <typename Byte>
bool is_valid_name(std::span<const Byte> name) noexcept {
    if (name.empty() || name.size() >= kNameFieldSize) {
        return false;
    }

    // 不允许 "." 和 ".."，避免根目录查找引入目录项语义。
    if ((name.size() == 1 && name[0] == '.') ||
        (name.size() == 2 && name[0] == '.' && name[1] == '.')) {
        return false;
    }

    // 当前是单层目录，文件名不能包含路径分隔符或 NUL。
    for (const Byte byte : name) {
        if (byte == '/' || byte == '\0') {
            return false;
        }
    }
    return true;
}

int write_sector_and_flush(
    BlockCache& cache,
    std::uint64_t sector,
    std::span<const unsigned char> bytes
) noexcept {
    if (cache.write(sector, bytes) != 0) {
        return -1;
    }
    return cache.flush();
}

static void write_u32_le(
    std::span<unsigned char> buffer,
    std::size_t offset,
    std::uint32_t value
) noexcept {
    for (std::size_t i = 0; i < 4; ++i) {
        buffer[offset + i] =
            static_cast<unsigned char>((value >> (8 * i)) & 0xffU);
    }
}

static void encode_directory_entry(
    std::span<unsigned char> entry,
    std::span<const char> name,
    std::uint32_t inode_id
) noexcept {
    for (unsigned char& byte : entry) {
        byte = 0;
    }
    for (std::size_t i = 0; i < name.size(); ++i) {
        entry[i] = static_cast<unsigned char>(name[i]);
    }
    write_u32_le(entry, kNameFieldSize, inode_id);
}

static StorageErrorCode find_directory(
    const std::span<const unsigned char>directory,
    std::span<const char>name,
    const SuperblockLayout& layout,
    std::uint32_t& out_inode_id
)noexcept {

        /*
        * 1. 逐个扫描 32 字节目录项。
        *
        * 目录项布局：
        *   [0, 28)  文件名，NUL 填充
        *   [28, 32) 目标 inode 编号，小端序
        *
        * 先找名字字段中的第一个 NUL 得到实际名称长度，
        * 再检查 NUL 之后的填充是否全 0；损坏项直接返回 kcorruptMetadata。
        */
    for (std::size_t offset = 0; offset < directory.size();
         offset += kDiskDirectoryEntrySize) {
        const auto entry = directory.subspan(offset, kDiskDirectoryEntrySize);
        const auto name_field = entry.first(kNameFieldSize);

        std::size_t name_length = 0;
        while (name_length < name_field.size() && name_field[name_length] != 0) {
            ++name_length;
        }
        const auto entry_name = name_field.first(name_length);
        if (!is_valid_name(entry_name)) {
            return storage_error::kCorruptMetadata;
        }
        for (const unsigned char byte : name_field.subspan(name_length)) {
            if (byte != 0) {
                return storage_error::kCorruptMetadata;
            }
        }

        // 长度不同不可能是同一个名字。
        if (name_length != name.size()) {
            continue;
        }

        // 长度相同再逐字节比较。
        bool matches = true;
        for (std::size_t i = 0; i < name_length; ++i) {
            if (entry_name[i] != static_cast<unsigned char>(name[i])) {
                matches = false;
                break;
            }
        }
        if (!matches) {
            continue;
        }

        // 命中后读取目录项最后 4 字节的小端序 inode 编号。
        const auto target_inode_id = [entry]() -> std::uint32_t {
            return static_cast<std::uint32_t>(entry[kNameFieldSize]) |
                   (static_cast<std::uint32_t>(entry[kNameFieldSize + 1]) << 8) |
                   (static_cast<std::uint32_t>(entry[kNameFieldSize + 2]) << 16) |
                   (static_cast<std::uint32_t>(entry[kNameFieldSize + 3]) << 24);
        }();

        /*
         * inode 0 是根目录本身，不能作为文件目标；
         * 同时要求目标 inode 位于 inode table 范围内。
         */
        DiskInodeLocation target_location{};
        if (target_inode_id == 0 ||
            locate_disk_inode(layout, target_inode_id, target_location) != 0) {
            return storage_error::kCorruptMetadata;
        }

        out_inode_id = target_inode_id;
        return StorageErrorCode::ok();
    }

    // 扫描完有效目录内容仍未找到。
    return storage_error::kNotFound;
}

}

int lookup_root_file(
    BlockCache& cache,
    const SuperblockLayout& layout,
    std::span<const char> name,
    std::uint32_t& out_inode_id
) noexcept {
    // 1. 先校验调用方传入的文件名。
    if (!is_valid_name(name)) {
        return -1;
    }

    /*
     * 2. 根目录固定是 inode 0。
     * 先定位 inode 0，读它所在的 inode 表扇区。
     */
    DiskInodeLocation location{};
    if (locate_disk_inode(layout, 0, location) != 0) {
        return -1;
    }

    unsigned char buffer[512]{};
    if (cache.read(location.sector, buffer) != 0) {
        return -1;
    }

    // 3. 从扇区中截取 inode 0 的记录并解码成目录 inode。
    const auto record = std::span<const unsigned char>{buffer}.subspan(
        location.byte_offset, kDiskInodeRecordSize);

    DiskInode disk_out{};
    if (decode_disk_directory_inode(record, layout.data, disk_out) != 0) {
        return -1;
    }

    // 空目录没有可查找的条目。
    if (disk_out.size_bytes == 0) {
        return -1;
    }

    /*
     * 4. 读取根目录的数据扇区。
     * 目录内容长度必须已经是 32 的整数倍（decode 已校验），
     * 这里再用 first(size_bytes) 限定有效范围。
     */
    if (cache.read(disk_out.data_sector, buffer) != 0) {
        return -1;
    }

    const auto directory = std::span<const unsigned char>{buffer}.first(
        disk_out.size_bytes);

    return find_directory(directory, name, layout, out_inode_id).is_ok() ? 0 : -1;
}

int create_empty_root_file(
    BlockCacheIO io,
    const SuperblockLayout &layout,
    std::span<const char> name,
    std::uint32_t &out_inode_id
) noexcept {
    if (io.read == nullptr ||
        io.write == nullptr ||
        !is_valid_name(name)) {
        return -1;
    }

    /*
     * 整个操作使用同一个单槽缓存，但容量必须传磁盘总扇区数；
     * 不能传 inode 表扇区号，否则后续读写目录/位图会被误判越界。
     */
    BlockCache cache{layout.total_sectors, io};

    // 1. 读取根目录 inode 0，确认它是目录、长度合法且还能再放一条目录项。
    DiskInodeLocation root_location{};
    if (locate_disk_inode(layout, 0, root_location) != 0) {
        return -1;
    }

    unsigned char root_inode_sector[512]{};
    if (cache.read(root_location.sector, root_inode_sector) != 0) {
        return -1;
    }

    const auto root_record =
        std::span<const unsigned char>{root_inode_sector}.subspan(
            root_location.byte_offset, kDiskInodeRecordSize);

    DiskInode root{};
    if (decode_disk_directory_inode(root_record, layout.data, root) != 0) {
        return -1;
    }
    if (root.size_bytes == 0 ||
        root.size_bytes > 512 - kDiskDirectoryEntrySize) {
        return -1;
    }

    // 2. 读根目录数据扇区，并只在 root.size_bytes 有效范围内查重。
    unsigned char directory_sector[512]{};
    if (cache.read(root.data_sector, directory_sector) != 0) {
        return -1;
    }

    const auto directory =
        std::span<const unsigned char>{directory_sector}.first(root.size_bytes);

    std::uint32_t existing_inode_id{};
    const auto lookup_status =
        find_directory(directory, name, layout, existing_inode_id);
    if (lookup_status != storage_error::kNotFound) {
        /*
         * 命中 -> 重名；kCorruptMetadata -> 目录项损坏。
         * 两种情况都不能继续创建。
         */
        return -1;
    }

    // 3. 读 inode 位图，在内存副本里选一个空闲 inode 编号。
    unsigned char bitmap_sector[512]{};
    if (cache.read(layout.inode_bitmap.start_sector, bitmap_sector) != 0) {
        return -1;
    }

    std::uint32_t new_inode_id{};
    if (allocate_inode_bit(bitmap_sector, layout, new_inode_id) != 0) {
        return -1;
    }

    // 4. 读出目标 inode 所在表扇区，确认 32 字节槽全零。
    DiskInodeLocation new_location{};
    if (locate_disk_inode(layout, new_inode_id, new_location) != 0) {
        return -1;
    }

    unsigned char new_inode_sector[512]{};
    if (cache.read(new_location.sector, new_inode_sector) != 0) {
        return -1;
    }

    const auto new_record =
        std::span<const unsigned char>{new_inode_sector}.subspan(
            new_location.byte_offset, kDiskInodeRecordSize);
    for (const unsigned char byte : new_record) {
        if (byte != 0) {
            return -1;
        }
    }

    /*
     * 到这里写盘前验证和内存修改完成，开始提交。
     * 写回顺序与 B45 文档一致：
     *   1) inode 位图
     *   2) 新 inode 记录
     *   3) 目录数据扇区
     *   4) 根 inode 的新长度
     */

    // 5. 先写 inode 位图并 flush，预留编号。
    if (write_sector_and_flush(
            cache, layout.inode_bitmap.start_sector, bitmap_sector) != 0) {
        return -1;
    }

    // 6. 用 B43 的入口初始化并持久化空文件 inode。
    if (initialize_empty_file_inode(io, layout, new_inode_id) != 0) {
        return -1;
    }

    /*
     * 7. 重新读取根 inode 所在表扇区。
     * 样例中根 inode 0 和新 inode 1 都在扇区 2；必须重新读取，
     * 否则会把 B43 刚写好的 inode 1 覆盖掉。
     */
    if (cache.read(root_location.sector, root_inode_sector) != 0) {
        return -1;
    }

    // 8. 在旧目录长度的位置追加 32 字节目录项。
    const std::size_t entry_offset = root.size_bytes;
    auto entry = std::span<unsigned char>{directory_sector}.subspan(
        entry_offset, kDiskDirectoryEntrySize);
    encode_directory_entry(entry, name, new_inode_id);

    if (write_sector_and_flush(
            cache, root.data_sector, directory_sector) != 0) {
        return -1;
    }

    // 9. 最后扩大根目录长度；成功后才发布 out_inode_id。
    write_u32_le(
        std::span<unsigned char>{root_inode_sector},
        root_location.byte_offset + 4,
        root.size_bytes + kDiskDirectoryEntrySize);

    if (write_sector_and_flush(
            cache, root_location.sector, root_inode_sector) != 0) {
        return -1;
    }

    out_inode_id = new_inode_id;
    return 0;
}

int read_root_directory_entry(
    BlockCache &cache, const SuperblockLayout &layout,
    std::uint64_t index, std::span<char> out_name
) noexcept {
    if (out_name.size() < 28) {
        return -1;
    }

    DiskInodeLocation location{};
    if (locate_disk_inode(layout, 0, location) != 0) {
        return -1;
    }

    unsigned char buffer[BlockCache::kSectorSize]{};
    if (cache.read(location.sector, buffer) != 0) {
        return -1;
    }

    const auto root_record = std::span<const unsigned char>{buffer}.subspan(
        location.byte_offset, kDiskInodeRecordSize);

    DiskInode root{};
    if (decode_disk_directory_inode(root_record, layout.data, root) != 0) {
        return -1;
    }

    if (index >= root.size_bytes / kDiskDirectoryEntrySize) {
        return 0;  // 目录末尾
    }

    if (cache.read(root.data_sector, buffer) != 0) {
        return -1;
    }

    const auto entry = std::span<const unsigned char>{buffer}.subspan(
        static_cast<std::size_t>(index) * kDiskDirectoryEntrySize,
        kDiskDirectoryEntrySize);
    const auto name_field = entry.first(kNameFieldSize);
    
    for (size_t i = 0; i < kNameFieldSize; ++i) {
        const unsigned char byte = name_field[i];
        if(byte == '\0') {
            if (!is_valid_name(std::span<const unsigned char>{name_field}.subspan(0, i))) {
                return -1;
            }

            for (size_t j = i; j < kNameFieldSize; ++j) {
                if (name_field[j] != 0) {
                    return -1;
                }
            }

            const auto target_inode_id = [entry]() -> std::uint32_t {
                return static_cast<std::uint32_t>(entry[kNameFieldSize]) |
                    (static_cast<std::uint32_t>(entry[kNameFieldSize + 1]) << 8) |
                    (static_cast<std::uint32_t>(entry[kNameFieldSize + 2]) << 16) |
                    (static_cast<std::uint32_t>(entry[kNameFieldSize + 3]) << 24);
             }();

            DiskInodeLocation target_location{};
            if (target_inode_id == 0 ||
                locate_disk_inode(layout, target_inode_id, target_location) != 0) {
                return -1;
            }

            for (size_t count = 0; count < kNameFieldSize; ++count) {
                out_name[count] = static_cast<char>(name_field[count]);
            }
            return 1;
        }
    }
    return -1;
}
}