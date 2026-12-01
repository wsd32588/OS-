#include "process/bind.hpp"
#include "fs/file_service.hpp"

namespace tinyos {
fs::OpenFile* Bind::find_open_file(long fd) noexcept {
    return files.get(fd);
}

const fs::OpenFile* Bind::find_open_file(long fd) const noexcept {
    return files.get(fd);
}

int Bind::open_file(
    std::span<const char> path,
    std::uint64_t flags
) noexcept {
    return fs::open_file(files, path, flags);
}

int Bind::close_file(
    int fd
) noexcept {
    return fs::close_file(files, fd);
}

void Bind::close_files() noexcept {
    fs::close_all_files(files);
}

int Bind::clone_file_descriptors(
    fs::FileDescriptorTable& output
) const noexcept {
    return fs::inherit_files(files, output);
}

int Bind::duplicate_file(
    int source_fd, int target_fd
)  noexcept {
    return fs::duplicate_file(files, source_fd, target_fd);
}

long Bind::open_pipe(int (&out_fd)[2]) noexcept {
    return fs::open_pipe(files, out_fd);
}

void Bind::adopt_file_descriptors(
    fs::FileDescriptorTable& source
) noexcept {
    files.adopt(source);
}


bool Bind::files_empty() const noexcept {
    return files.empty();
}
}