#include "process/bind.hpp"
#include "fs/file_service.hpp"
#include "task/private/task.hpp"

namespace tinyos {
bool Bind::has_other_live_task(const task& current) const noexcept {
    for (const task* other : members) {
        if (other != nullptr && other != &current &&
            (other->state == TASK_READY || other->state == TASK_RUNNING ||
             other->state == TASK_BLOCKED)) {
            return true;
        }
    }
    return false;
}

void Bind::close_files() noexcept {
    fs::close_all_files(files);
}

int Bind::clone_file_descriptors(
    fs::FileDescriptorTable& output
) const noexcept {
    return fs::inherit_files(files, output);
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
