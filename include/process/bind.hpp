#ifndef TINYOS_PROCESS_BIND_HPP
#define TINYOS_PROCESS_BIND_HPP

#include <cstdint>
#include <span>

#include "fs/file_descriptor_table.hpp"

namespace tinyos {

// 同一进程的线程通过 Bind 共用进程的 FD 表。
struct Bind {
    fs::FileDescriptorTable files{};

    int open_file(std::span<const char> path, std::uint64_t flags = 0) noexcept;
    fs::OpenFile* find_open_file(long fd) noexcept;
    const fs::OpenFile* find_open_file(long fd) const noexcept;
    int close_file(int fd) noexcept;
    int duplicate_file(int source_fd, int target_fd) noexcept;

    long open_pipe(int (&out_fd)[2]) noexcept;
    void close_files() noexcept;
    int clone_file_descriptors(fs::FileDescriptorTable& output) const noexcept;
    void adopt_file_descriptors(fs::FileDescriptorTable& source) noexcept;
    bool files_empty() const noexcept;
};

}

#endif
