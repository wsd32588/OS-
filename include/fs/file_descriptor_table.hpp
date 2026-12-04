#ifndef TINYOS_FS_FILE_DESCRIPTOR_TABLE_HPP
#define TINYOS_FS_FILE_DESCRIPTOR_TABLE_HPP

#include <stddef.h>
#include "fs/open_file.hpp"

namespace tinyos::fs {
struct BuiltinFile;
class OpenFile;
class OpenFilePool;

class FileDescriptorTable {
public:
    static constexpr size_t kCapacity = 8;
    constexpr FileDescriptorTable() = default;
    FileDescriptorTable(const FileDescriptorTable&) = delete;
    FileDescriptorTable& operator=(const FileDescriptorTable&) = delete;
    FileDescriptorTable (FileDescriptorTable&&) = delete;
    FileDescriptorTable& operator=(FileDescriptorTable&&) = delete;

    [[nodiscard]] int open(OpenFilePool& pool, const BuiltinFile& file) noexcept;
    [[nodiscard]] int close(OpenFilePool& pool, int fd) noexcept;
    void close_all(OpenFilePool& pool) noexcept;
    // 校验完整 FD 值。返回值借用当前槽指向的对象，使用期间须保持槽的绑定。
    OpenFile* get(long fd) noexcept;
    const OpenFile* get(long fd) const noexcept;
    bool empty() const noexcept;

    [[nodiscard]] int open_console(
        OpenFilePool& pool,
        OpenFileAccess access = OpenFileAccess::ReadWrite) noexcept;
    [[nodiscard]] int initialize_standard_stream(OpenFilePool& pool) noexcept;
    [[nodiscard]] int inherit_from(OpenFilePool& pool, const FileDescriptorTable& source) noexcept;

    [[nodiscard]] int first_free_fd() const noexcept;
    [[nodiscard]] int open_disk(
        OpenFilePool& pool, const DiskFile& file,
        OpenFileAccess access = OpenFileAccess::ReadOnly
    ) noexcept;
    [[nodiscard]] int open_pipe(OpenFilePool& pool, int (&out_fd)[2]) noexcept;
    [[nodiscard]] int duplicate_to(OpenFilePool& pool, int source_fd, int target_fd) noexcept;
    void adopt(FileDescriptorTable& source) noexcept;
private:
    OpenFile* entries_[kCapacity]{};
};
}


#endif
