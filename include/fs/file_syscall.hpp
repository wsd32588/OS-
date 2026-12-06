#ifndef TINYOS_FS_FILE_SYSCALL_HPP
#define TINYOS_FS_FILE_SYSCALL_HPP

#include <stdint.h>

struct Sv39PageTable;

namespace tinyos::fs {

class FileDescriptorTable;

long syscall_open_file(
    FileDescriptorTable& files, const Sv39PageTable* root, uintptr_t path_address,
    uint64_t path_length, uint64_t flags = 0) noexcept;

// On WOULD_BLOCK, a supplied output tells the caller whether the console IRQ can wake a read.
long syscall_read(
    FileDescriptorTable& files, const Sv39PageTable* root, long requested_fd,
    uintptr_t destination_address, uint64_t length, bool* wait_for_console = nullptr) noexcept;

long syscall_close(
    FileDescriptorTable& files, long requested_fd) noexcept;

long syscall_write_fd(
    FileDescriptorTable& files, const Sv39PageTable* root, long requested_fd,
    uintptr_t source_address, uint64_t length
) noexcept;

long syscall_dup2(FileDescriptorTable& files, long source_fd, long target_fd) noexcept;

long syscall_pipe(
    FileDescriptorTable& files, const Sv39PageTable* root, uintptr_t fd_address) noexcept;

long syscall_read_disk_dir(
    const Sv39PageTable* root, uint64_t index, uintptr_t destination_address) noexcept;
}

#endif
