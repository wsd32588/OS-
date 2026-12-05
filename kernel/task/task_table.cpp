#include "task/private/task_table.hpp"

namespace tinyos {
namespace {
bool is_child(const Process& process, int parent_pid) noexcept {
    return process.pid() >= 0 && process.parent_id() == parent_pid;
}

bool has_exit_reason(TaskExitReason reason) noexcept {
    return reason == TASK_EXIT_REQUESTED || reason == TASK_EXIT_FAULT;
}
} // namespace

int TaskTable::reset() {
    for (int i = 0; i < kCapacity; ++i) {
        if (!process_[i].resources_empty()) {
            return -1;
        }
    }

    for (int i = 0; i < kCapacity; ++i) {
        if (process_[i].reset() != 0) {
            return -1;
        }

        tasks_[i].clear_metadata();
        tasks_[i].state = TASK_UNUSED;
    }

    high_water_ = 0;
    next_task_id_ = 0;
    return 0;
}

int TaskTable::find_slot(int task_id) const noexcept {
    if (task_id < 0) {
        return -1;
    }

    return tasks_.find_if(high_water_, [task_id](const task& candidate) {
        return candidate.state != TASK_UNUSED && candidate.task_id == task_id;
    });
}

int TaskTable::slot_of(const task* target) const noexcept {
    if (target == nullptr) {
        return -1;
    }

    return tasks_.find_if(kCapacity, [target](const task& candidate) {
        return target == &candidate;
    });
}

int TaskTable::find_slot_by_pid (int pid) const noexcept{
    if (pid < 0) {
        return -1;
    }

    return tasks_.find_if(high_water_, [pid](const task& candidate) {
        return candidate.proc != nullptr && candidate.proc->pid() == pid;
    });
}

int TaskTable::high_water() const noexcept{
    return high_water_;
}

task* TaskTable::at(int slot_index) noexcept {
    return tasks_.at(slot_index);
}

const task* TaskTable::at(int slot_index) const noexcept {
    return tasks_.at(slot_index);
}

Process* TaskTable::process_at(int slot_index) noexcept {
    return process_.at(slot_index);
}

const Process* TaskTable::process_at(int slot_index) const noexcept {
    return process_.at(slot_index);
}

bool TaskTable::has_children(int parent_pid) const noexcept {
    return process_.find_if(kCapacity, [parent_pid](const Process& process) {
        return is_child(process, parent_pid);
    }) >= 0;
}

void TaskTable::reparent_children(int parent_pid, int new_parent_pid) noexcept {
    for (int i = 0; i < kCapacity; ++i) {
        Process& child = process_[i];
        if (is_child(child, parent_pid)) {
            child.set_parent_id(new_parent_pid);
        }
    }
}

TaskPeekResult TaskTable::peek_child_exit(
    int parent_pid, int requested_pid, TaskExitInfo& result, int& matched_pid
) const noexcept {
    bool has_matching_child = false;
    for (int i = 0; i < kCapacity; ++i) {
        const Process& child = *process_.at(i);
        if (!is_child(child, parent_pid) ||
            (requested_pid >= 0 && child.pid() != requested_pid)) {
            continue;
        }

        has_matching_child = true;
        const TaskExitInfo& info = child.exit_info();
        if (info.reason == TASK_EXIT_NONE) {
            // A later matching child may already have exited.
            continue;
        }
        if (!child.resources_empty() || !has_exit_reason(info.reason)) {
            return TASK_PEEK_INVALID;
        }

        matched_pid = child.pid();
        result = info;
        return TASK_PEEK_FOUND;
    }
    return has_matching_child ? TASK_PEEK_RUNNING : TASK_PEEK_INVALID;
}

Process* TaskTable::find_exited_child(int parent_pid, int child_pid) noexcept {
    const int slot = process_.find_if(kCapacity, [=](const Process& child) {
        return is_child(child, parent_pid) && child.pid() == child_pid &&
               has_exit_reason(child.exit_info().reason);
    });
    return process_.at(slot);
}

TaskTable::RecycleResult TaskTable::recycle_dead_slot(int slot_index) {
    if (slot_index < 0 || slot_index >= high_water_) {
        return RecycleResult::InvalidSlot;
    }

    task& target = tasks_[slot_index];
    if (target.state != TASK_DEAD) {
        return RecycleResult::WrongState;
    }

    target.clear_metadata();
    target.state = TASK_UNUSED;

    return RecycleResult::Ok;
}

int TaskTable::allocate(task_kind kind, task** task_out, Process* existing_process) {
    if (task_out == nullptr ||
        next_task_id_ > (uint64_t)__INT_MAX__ ||
        (existing_process != nullptr && kind != TASK_KIND_USER)) {
        return -1;
    }

    int slot_index = tasks_.find_if(high_water_, [](const task& candidate) {
        return candidate.state == TASK_UNUSED;
    });

    if (slot_index < 0) {
        if (high_water_ >= kCapacity) {
            return -1;
        }
        slot_index = high_water_;
    }

    if (existing_process != nullptr) {
        const int process_slot = process_.find_if(kCapacity, [existing_process](const Process& p) {
            return &p == existing_process && p.pid() >= 0 &&
                   p.exit_info().reason == TASK_EXIT_NONE;
        });
        if (process_slot < 0) {
            return -1;
        }
    }

    Process* process = existing_process;
    if (kind == TASK_KIND_USER && process == nullptr) {
        const int process_slot = process_.find_if(kCapacity, [](const Process& candidate) {
            return candidate.pid() == -1;
        });
        if (process_slot < 0) {
            return -1;
        }

        process = &process_[process_slot];
        if (!process->bind_to(binds_.at(process_slot))) {
            return -1;
        }
    }

    task& target = tasks_[slot_index];
    target.clear_metadata();
    riscv_task_context_init(&target.context);
    target.kind = kind;
    target.proc = process;

    const int task_id = static_cast<int>(next_task_id_);
    target.task_id = task_id;

    if (process != nullptr && existing_process == nullptr) {
        process->set_pid(task_id);
    }
    target.state = TASK_READY;

    ++next_task_id_;
    if (slot_index == high_water_) {
        ++high_water_;
    }

    *task_out = &target;
    return task_id;
}

bool TaskTable::has_other_live_task(const task& current) const noexcept {
    if (current.proc == nullptr) {
        return false;
    }

    return tasks_.find_if(high_water_, [&current](const task& other) {
        return &other != &current && other.proc == current.proc &&
               (other.state == TASK_READY ||
                other.state == TASK_RUNNING ||
                other.state == TASK_BLOCKED);
    }) >= 0;
}

}
