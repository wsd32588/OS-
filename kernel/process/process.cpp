#include "process/process.hpp"
#include "mm/user_address_space.h"
#include "process/bind.hpp"

namespace tinyos {

const Sv39PageTable* Process::root() const noexcept {
    return user_space_.root;
}

const TaskExitInfo& Process::exit_info() const noexcept {
    return exit_info_;
}

Bind* Process::binding() noexcept {
    return bind_;
}

const Bind* Process::binding() const noexcept {
    return bind_;
}

void Process::set_pid(int pid) noexcept {
    pid_ = pid;
}

int Process::pid() const noexcept {
    return pid_;
}

bool Process::resources_empty() const noexcept {
    return (bind_ == nullptr || bind_->files_empty()) && user_space_.empty();
}

int Process::clone_address_space(UserAddressSpace& output) const {
    return user_address_space_clone(&user_space_, &output);
}

int Process::parent_id() const noexcept {
    return parent_id_;
}

void Process::set_parent_id(int parent_id) noexcept {
    parent_id_ = parent_id;
}

int Process::reset() {
    if (!resources_empty()) {
        return -1;
    }
    user_space_ = {};
    exit_info_ = {};
    parent_id_ = {kNoParentId};
    pid_ = -1;
    bind_ = nullptr;
    return 0;
}
void Process::adopt(UserAddressSpace& source) noexcept {
    user_space_ = source;
    source = {};
}

void Process::record_exit(TaskExitInfo res) noexcept {
    exit_info_ = res;
}

int Process::release_address_space() {
    int res = user_address_space_release(&user_space_);

    return res;
}

bool Process::bind_to(
    Bind* bind
) noexcept {
    if (bind == nullptr || bind_ != nullptr) {
        return false;
    }

    bind_ = bind;
    return true;
}
}
