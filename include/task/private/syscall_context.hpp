#ifndef TINYOS_TASK_PRIVATE_SYSCALL_CONTEXT_HPP
#define TINYOS_TASK_PRIVATE_SYSCALL_CONTEXT_HPP

struct trap_frame;
struct Sv39PageTable;

namespace tinyos {
namespace fs {
class FileDescriptorTable;
}

struct FileSyscallResources {
    fs::FileDescriptorTable* files{};
    const Sv39PageTable* root{};
};

// These resources are borrowed only for the synchronous syscall.
FileSyscallResources current_file_syscall_resources(trap_frame* frame) noexcept;
}

#endif
