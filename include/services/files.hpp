#pragma once

#include <span>

namespace tinyos::fs {
struct BuiltinFile;
class FileDescriptorTable;

bool file_service_ready() noexcept;

// Prepare stdin, stdout, and stderr for an empty table in user console mode.
[[nodiscard]] int prepare_standard_streams(FileDescriptorTable& output) noexcept;

const BuiltinFile* lookup_file(std::span<const char> path) noexcept;
[[nodiscard]] long read_disk_file(
    std::span<const char> path,
    std::span<unsigned char> destination
) noexcept;
}