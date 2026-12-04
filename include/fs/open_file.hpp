#ifndef TINYOS_FS_OPEN_FILE_HPP
#define TINYOS_FS_OPEN_FILE_HPP

#include <stddef.h>
#include <cstdint>
#include <span>

#include "fs/pipe_buffer.hpp"
#include "storage/block_cache.hpp"

namespace tinyos::storage {
struct SuperblockLayout;
}
namespace tinyos::fs {
struct BuiltinFile;

enum class OpenFileKind {
    None,
    Builtin,
    Console,
    Disk,
    Pipe,
};

enum class OpenFileAccess {
    ReadOnly,
    WriteOnly,
    ReadWrite,
};

struct DiskFile {
    storage::BlockCache* cache{};
    const storage::SuperblockLayout* layout{};
    std::uint32_t inode_id{};
    storage::BlockCacheIO io{};
};

class OpenFile {
public:
    constexpr OpenFile() = default;
    OpenFile(const OpenFile&) = delete;
    OpenFile& operator=(const OpenFile&) = delete;
    OpenFile(OpenFile&&) = delete;
    OpenFile& operator=(OpenFile&&) = delete;

    const BuiltinFile* file() const noexcept;
    size_t offset() const noexcept;
    size_t reference_count() const noexcept;
    // 读取待交付的字节。暂时为空返回 -2，EOF 或零长度返回 0。
    // 正数结果在交付后由 commit_read 提交。
    [[nodiscard]] long read_current(std::span<unsigned char> destination) const noexcept;
    [[nodiscard]] int commit_read(size_t count) noexcept;

    OpenFileAccess access() const noexcept;
    bool can_read() const noexcept;
    bool can_write() const noexcept;
    OpenFileKind kind() const noexcept;
    [[nodiscard]] long write(std::span<const unsigned char> source) noexcept;

private:
    friend class OpenFilePool;
    OpenFileAccess access_{OpenFileAccess::ReadOnly};
    OpenFileKind kind_{OpenFileKind::None};
    const BuiltinFile* file_{};
    PipeBuffer* pipe_{};
    ResourceId<PipeTag> pipe_id_{};
    DiskFile disk_file_{};
    size_t offset_{};
    size_t reference_count_{};
};

class OpenFilePool {
public:
    static constexpr size_t kCapacity = 40;
    constexpr OpenFilePool() = default;
    OpenFilePool (const OpenFilePool&) = delete;
    OpenFilePool& operator=(const OpenFilePool&) = delete;
    OpenFilePool (OpenFilePool&&) = delete;
    OpenFilePool& operator=(OpenFilePool&&) = delete;

    [[nodiscard]] OpenFile* acquire_console(
        OpenFileAccess access = OpenFileAccess::ReadWrite
    ) noexcept;
    [[nodiscard]] OpenFile* acquire(const BuiltinFile& file) noexcept;
    [[nodiscard]] OpenFile* acquire_disk(
        const DiskFile& file, OpenFileAccess access = OpenFileAccess::ReadOnly
    ) noexcept;
    [[nodiscard]] bool acquire_pipe(OpenFile*& reader, OpenFile*& writer) noexcept;
    [[nodiscard]] bool retain(OpenFile* file) noexcept;
    void release(OpenFile* file) noexcept;
    size_t in_use() const noexcept;

private:
    OpenFile files_[kCapacity]{};
    PipeResSlot<4> pipes_{};
};
}
#endif
