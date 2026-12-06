#ifndef TINYOS_PROCESS_BIND_HPP
#define TINYOS_PROCESS_BIND_HPP

#include <array>

#include "fs/file_descriptor_table.hpp"
#include "process/process.hpp"

struct task;

namespace tinyos {

struct Bind {
    Process* process{};
    const UserAddressSpace* address_space{};
    // Slot zero is reserved for the main execution item.
    std::array<task*, kMaxThread + 1> members{};
    fs::FileDescriptorTable files{};

    const Sv39PageTable* root() const noexcept { return address_space->root; }
    bool has_other_live_task(const task& current) const noexcept;
    void close_files() noexcept;
    int clone_file_descriptors(fs::FileDescriptorTable& output) const noexcept;
    void adopt_file_descriptors(fs::FileDescriptorTable& source) noexcept;
    bool files_empty() const noexcept;
};

}

#endif
