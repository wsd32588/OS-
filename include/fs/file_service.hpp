#ifndef TINYOS_FS_FILE_SERVICE_HPP
#define TINYOS_FS_FILE_SERVICE_HPP

#include <cstdint>
#include <span>
#include "fs/builtin_fs.hpp"
#include "fs/file_descriptor_table.hpp"

namespace tinyos::storage {
struct BlockCacheIO;
}

namespace tinyos::fs {
[[nodiscard]] int configure_file_service(const BuiltinFileSystem& filesystem) noexcept;
bool file_service_ready() noexcept;
const BuiltinFile* lookup_file(std::span<const char> path) noexcept;
[[nodiscard]] int open_file(
    FileDescriptorTable& table, std::span<const char> path, std::uint64_t flags = 0
) noexcept;
[[nodiscard]] int close_file(FileDescriptorTable& table, int fd) noexcept;
void close_all_files(FileDescriptorTable& table) noexcept;
[[nodiscard]] int inherit_files(
    const FileDescriptorTable& source, FileDescriptorTable& output) noexcept;
[[nodiscard]] int prepare_standard_streams(FileDescriptorTable& output) noexcept;
[[nodiscard]] int duplicate_file(FileDescriptorTable& table, int source_fd, int target_fd) noexcept;
// cache 和 layout 在挂载期间保持有效。io.write 为空表示只读挂载。
[[nodiscard]] int configure_disk_file_service(
    storage::BlockCache& cache,
    const storage::SuperblockLayout& layout,
    storage::BlockCacheIO io
) noexcept;
[[nodiscard]] long read_disk_file(
    std::span<const char> path,
    std::span<unsigned char> destination
) noexcept;

[[nodiscard]] long read_disk_root_entry(
    std::uint64_t index,
    std::span<char> out_name
) noexcept;

[[nodiscard]] long open_pipe(FileDescriptorTable& table, int (&out_fd)[2]) noexcept;
}

#endif
