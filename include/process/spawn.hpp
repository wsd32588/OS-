#pragma once

#include <span>

#include "loader/user_loader.h"
#include "arch/riscv/vm.h"
#include "loader/user_elf.h"

namespace tinyos {
int configure_builtin_spawn(
    const Sv39PageTable* kernel_root,
    std::span<const unsigned char> image,
    const UserElfLayout& elf_layout,
    const UserMemoryLayout& memory_layout
);
}