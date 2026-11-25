#include "storage/disk_file.hpp"
#include "storage/disk_inode.hpp"
#include "storage/data_bitmap.hpp"

namespace tinyos::storage{

int read_disk_file_inode(
    BlockCache& cache,
    const SuperblockLayout& layout,
    std::uint32_t inode_id,
    DiskInode& out
) noexcept {
    // 1. 算出 inode 在 inode table 中的扇区和扇区内偏移。
    DiskInodeLocation location{};
    if (locate_disk_inode(
        layout, inode_id, location) != 0) {
        return -1;
    }

    /*
     * 2. 读 inode 表扇区。
     *
     * 块缓存只支持完整 512 字节扇区，所以先用一个完整局部数组
     * 把整个扇区读进来；后面只取其中的 inode 记录。
     */
    unsigned char buffer[512]{};
    if (cache.read(location.sector, buffer) != 0) {
        return -1;
    }

    // 3. 从扇区中截取 32 字节的 inode 记录视图。
    const auto record = std::span<const unsigned char>{buffer}.subspan(
        location.byte_offset, kDiskInodeRecordSize);

    return decode_disk_inode(record, layout.data, out);
}

long read_disk_file_at(
    BlockCache &cache,
    const SuperblockLayout &layout,
    std::uint32_t inode_id,
    std::size_t offset,
    std::span<unsigned char> destination
) noexcept {
    DiskInode disk_out{};
    if (read_disk_file_inode(cache, layout, inode_id, disk_out) != 0) {
        return -1;
    }

    // 先判断 EOF，再用无符号减法计算文件剩余长度。
    if (destination.empty() || offset >= disk_out.size_bytes) {
        return 0;
    }

    constexpr std::size_t kSectorSize = BlockCache::kSectorSize;
    unsigned char sector_buffer[kSectorSize]{};
    // 全部扇区都读成功后才修改调用方的目标。
    unsigned char staged[512]{};

    const std::size_t file_remaining = disk_out.size_bytes - offset;
    std::size_t count = file_remaining < destination.size() ? file_remaining : destination.size();
    if (count > sizeof(staged)) {
        count = sizeof(staged);
    }

    std::size_t copied = 0;
    do {
        const std::size_t position = offset + copied;
        const auto sector =
            std::uint64_t{disk_out.data_sector} + position / kSectorSize;
        const std::size_t start = position % kSectorSize;

        if (cache.read(sector, sector_buffer) != 0) {
            return -1;
        }

        const std::size_t remaining = count - copied;
        const std::size_t available = kSectorSize - start;
        const std::size_t take = remaining < available ? remaining : available;

        for (std::size_t i = 0; i < take; ++i) {
            staged[copied + i] = sector_buffer[start + i];
        }
        copied += take;
    } while (copied < count);

    for (std::size_t i = 0; i < count; ++i) {
        destination[i] = staged[i];
    }

    return static_cast<long>(count);
}

int initialize_empty_file_inode(
    BlockCacheIO io,
    const SuperblockLayout &layout,
    std::uint32_t inode_id
) noexcept {
    if (inode_id == 0 ||
        io.read == nullptr ||
        io.write == nullptr) {
        return -1;
    }

    DiskInodeLocation location{};
    if (locate_disk_inode(layout, inode_id, location) != 0) {
        return -1;
    }

    BlockCache cache{layout.total_sectors, io};

    unsigned char buffer[512]{};
    if (cache.read(location.sector, buffer) != 0) {
        return -1;
    }

    auto record =
        std::span<unsigned char>{buffer}.subspan(location.byte_offset, kDiskInodeRecordSize);

    for (const auto& byte : record) {
        if (byte != 0) {
            return -1;
        }
    }

    record[0] = 1;

    if (cache.write(location.sector, std::span<const unsigned char>{buffer}) != 0) {
        return -1;
    }
    return cache.flush();
}

StorageErrorCode write_empty_disk_file(
    BlockCacheIO io,
    const SuperblockLayout &layout,
    std::uint32_t inode_id,
    std::span<const unsigned char> source
) noexcept {
    if (inode_id == 0 ||
        io.read == nullptr || io.write == nullptr ||
        source.empty() || source.size() > 512) {
        return storage_error::kInvalidArgument;
    }
    if (layout.data_bitmap.sector_count != 1 ||
        layout.data.sector_count == 0 || layout.data.sector_count > 4096) {
        return storage_error::kCorruptMetadata;
    }
    DiskInodeLocation location{};
    if (locate_disk_inode(layout, inode_id, location) != 0) {
        return storage_error::kInvalidArgument;
    }

    unsigned char buffer[512]{};
    BlockCache cache{layout.total_sectors, io};
    if (cache.read(location.sector, buffer) != 0) {
        return storage_error::kIoError;
    }

    std::span<const unsigned char> record = std::span<const unsigned char>(buffer).
        subspan(location.byte_offset, kDiskInodeRecordSize);

    DiskInode out{};
    if (decode_disk_inode(record, layout.data, out) != 0) {
        return storage_error::kCorruptMetadata;
    }

    if (out.size_bytes != 0) {
        return storage_error::kFileNotEmpty;
    }

    unsigned char bitmap_buffer[512]{};
    if (cache.read(layout.data_bitmap.start_sector, bitmap_buffer) != 0) {
        return storage_error::kIoError;
    }

    std::uint32_t out_bit{};
    if (allocate_data_bit(bitmap_buffer, layout.data.sector_count, out_bit) != 0) {
        return storage_error::kOutOfDataSectors;
    }

    if (cache.write(layout.data_bitmap.start_sector, bitmap_buffer) != 0) {
        return storage_error::kIoError;
    }
    if (cache.flush() != 0){
        return storage_error::kIoError;
    }

    unsigned char data_buffer[512]{};
    for (size_t i = 0; i < source.size(); ++i){
        data_buffer[i] = source[i];
    }
    if (cache.write(layout.data.start_sector + out_bit, data_buffer) != 0) {
        return storage_error::kIoError;
    }
    if (cache.flush() != 0){
        return storage_error::kIoError;
    }

    auto writable_record = std::span<unsigned char>{buffer}.subspan(
    location.byte_offset, kDiskInodeRecordSize);

    const auto write_u32_le = [writable_record](
        std::size_t offset, std::uint32_t value
    ) noexcept {
        for (std::size_t i = 0; i < 4; ++i) {
            writable_record[offset + i] =
                static_cast<unsigned char>((value >> (8 * i)) & 0xffU);
        }
    };

    write_u32_le(4, static_cast<std::uint32_t>(source.size()));
    write_u32_le(8, layout.data.start_sector + out_bit);
    if (cache.write(location.sector, buffer) != 0) {
        return storage_error::kIoError;
    }

    if (cache.flush() != 0) {
        return storage_error::kIoError;
    }

    return StorageErrorCode::ok();
}
}
