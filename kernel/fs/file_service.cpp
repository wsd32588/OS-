#include "services/files.hpp"
#include "fs/file_service.hpp"

#include "services/console.hpp"
#include "fs/open_flags.h"
#include "fs/open_file.hpp"
#include "private/path.hpp"
#include "runtime/panic.h"
#include "storage/disk_directory.hpp"
#include "storage/disk_file.hpp"
#include "storage/disk_inode.hpp"

namespace tinyos::fs {
namespace {
const BuiltinFileSystem* g_filesystem{};
constinit OpenFilePool g_open_files{};

storage::BlockCache* g_disk_cache{};
const storage::SuperblockLayout* g_disk_layout{};
storage::BlockCacheIO g_disk_io{};

std::span<const char> disk_file_name(std::span<const char> path) noexcept {
    constexpr char kPrefix[] = "/disk/";
    constexpr std::size_t kPrefixLength = sizeof(kPrefix) - 1;
    if (path.size() <= kPrefixLength ||
        !paths_equal(path.first(kPrefixLength), {kPrefix, kPrefixLength})) {
        return {};
    }
    return path.subspan(kPrefixLength);
}

// 调用方已确认磁盘挂载。目录项给出编号，inode 解码确认它是普通文件。
int lookup_disk_regular_file(
    std::span<const char> name, std::uint32_t& inode_id, storage::DiskInode& inode
) noexcept {
    if (storage::lookup_root_file(*g_disk_cache, *g_disk_layout, name, inode_id) != 0) {
        return -1;
    }
    return storage::read_disk_file_inode(*g_disk_cache, *g_disk_layout, inode_id, inode);
}
}

int configure_file_service(
    const BuiltinFileSystem& filesystem
) noexcept {
    if (!filesystem.initialized() ||
        g_filesystem != nullptr) {
        return -1;
    }

    g_filesystem = &filesystem;
    return 0;
}

bool file_service_ready() noexcept {
    return g_filesystem != nullptr;
}

const BuiltinFile* lookup_file(
    std::span<const char> path
) noexcept {
    if (!file_service_ready()) {
        return nullptr;
    }

    return g_filesystem->lookup(path);
}

int open_file(
    FileDescriptorTable& table,
    std::span<const char> path,
    std::uint64_t flags
) noexcept {
    constexpr std::uint64_t kCreateFlags = TINYOS_OPEN_WRONLY | TINYOS_OPEN_CREATE_NEW;
    if (path.empty() || !file_service_ready() ||
        (flags != 0 && flags != TINYOS_OPEN_WRONLY && flags != kCreateFlags)) {
        return -1;
    }

    const auto name = disk_file_name(path);
    if (!name.empty()) {
        const bool wants_write = (flags & TINYOS_OPEN_WRONLY) != 0;
        if (g_disk_cache == nullptr || g_disk_layout == nullptr ||
            (wants_write && g_disk_io.write == nullptr)) {
            return -1;
        }

        std::uint32_t inode_id{};
        if (flags == kCreateFlags) {
            // 同一次单 hart syscall 内，预检到安装 FD 之间不会让出执行。
            if (table.first_free_fd() < 0 || g_open_files.in_use() >= OpenFilePool::kCapacity) {
                return -1;
            }

            const int result = storage::create_empty_root_file(
                g_disk_io, *g_disk_layout, name, inode_id);
            g_disk_cache->invalidate_clean();
            if (result != 0) {
                return -1;
            }
        } else {
            storage::DiskInode inode{};
            if (lookup_disk_regular_file(name, inode_id, inode) != 0) {
                return -1;
            }
        }

        const DiskFile disk{
            .cache = g_disk_cache,
            .layout = g_disk_layout,
            .inode_id = inode_id,
            .io = g_disk_io,
        };
        const auto access = wants_write ? OpenFileAccess::WriteOnly : OpenFileAccess::ReadOnly;
        return table.open_disk(g_open_files, disk, access);
    }

    if (flags != 0) {
        return -1;
    }

    static constexpr char kConsolePath[] = "/dev/console";
    if (paths_equal(path, {kConsolePath, sizeof(kConsolePath) - 1})) {
        if (!console::console_user_io_enabled()) {
            return -1;
        }
        return table.open_console(g_open_files);
    }

    const BuiltinFile* file = lookup_file(path);
    if (file == nullptr) {
        return -1;
    }

    return table.open(g_open_files, *file);
}

int close_file(FileDescriptorTable& table, int fd) noexcept {
    if (!file_service_ready()) {
        return -1;
    }

    return table.close(g_open_files, fd);
}

void close_all_files(FileDescriptorTable& table) noexcept {
    if (table.empty()) {
        return;
    }

    if (!file_service_ready()) {
        PANIC_KERNEL("unconfigured file service owns a nonempty table");
    }

    table.close_all(g_open_files);
}

int inherit_files(
    const FileDescriptorTable& source,
    FileDescriptorTable& output
) noexcept {
    if (!file_service_ready()) {
        return -1;
    }

    return output.inherit_from(g_open_files, source);
}

int duplicate_file(
    FileDescriptorTable &table,
    int source_fd, int target_fd
) noexcept {
    if (!file_service_ready()) {
        return -1;
    }

    return table.duplicate_to(g_open_files, source_fd, target_fd);
}

int prepare_standard_streams(
    FileDescriptorTable& output
) noexcept {
    if (!file_service_ready() ||
        !console::console_user_io_enabled()) {
        return -1;
    }

    return output.initialize_standard_stream(g_open_files);
}

int configure_disk_file_service(
    storage::BlockCache& cache,
    const storage::SuperblockLayout& layout,
    storage::BlockCacheIO io
) noexcept {
    if (io.read == nullptr || g_disk_cache != nullptr || g_disk_layout != nullptr) {
        return -1;
    }

    g_disk_cache = &cache;
    g_disk_layout = &layout;
    g_disk_io = io;
    return 0;
}

long read_disk_file(
    std::span<const char> path,
    std::span<unsigned char> destination
) noexcept {
    if (!file_service_ready() || g_disk_cache == nullptr || g_disk_layout == nullptr) {
        return -1;
    }
    const auto name = disk_file_name(path);
    if (name.empty()) {
        return -1;
    }

    std::uint32_t inode_id{};
    storage::DiskInode inode{};
    if (lookup_disk_regular_file(name, inode_id, inode) != 0) {
        return -1;
    }

    const std::size_t size = inode.size_bytes;
    if (size > destination.size()) {
        return -1;
    }

    std::size_t total = 0;
    while (total < size) {
        const long count = storage::read_disk_file_at(
            *g_disk_cache, *g_disk_layout, inode_id, total, destination.subspan(total, size - total));
        if (count <= 0) {
            return -1;
        }
        total += static_cast<std::size_t>(count);
    }
    return static_cast<long>(total);
}

long open_pipe(
    FileDescriptorTable& table,
    int (&out_fd)[2]
) noexcept {
    if (!file_service_ready()) {
        return -1;
    }

    return table.open_pipe(g_open_files, out_fd);
}

long read_disk_root_entry(
    std::uint64_t index, std::span<char> out_name
) noexcept {
    if (out_name.size() < 28 ||
        !file_service_ready() ||
        g_disk_cache == nullptr ||
        g_disk_layout == nullptr) {
        return -1;
    }

    return storage::read_root_directory_entry(*g_disk_cache, *g_disk_layout, index, out_name);
}
}
