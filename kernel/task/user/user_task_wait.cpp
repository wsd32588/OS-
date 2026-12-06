#include "task/private/user_task_wait.hpp"

#include "mm/user_address_space/user_access.h"
#include "process/bind.hpp"
#include "process/process.hpp"
#include "runtime/panic.h"
#include "task/private/task.hpp"
#include "task/private/task_table.hpp"
#include "task/syscall.h"
#include "task/task_exit_result.h"

namespace tinyos::user_task {
namespace {
bool encode_exit_result(const TaskExitInfo& info, TaskExitResult& result) noexcept {
    switch (info.reason) {
    case TASK_EXIT_REQUESTED:
        result = {
            .reason = TASK_RESULT_REQUESTED,
            .status = static_cast<int64_t>(info.status),
            .fault_scause = 0,
        };
        return true;
    case TASK_EXIT_FAULT:
        result = {
            .reason = TASK_RESULT_FAULT,
            .status = 0,
            .fault_scause = static_cast<uint64_t>(info.fault_scause),
        };
        return true;
    default:
        return false;
    }
}
}

long collect_child_exit(
    TaskTable& table, const Process& parent, long pid, uintptr_t result_address
) noexcept {
    if (pid < -1 || pid > __INT_MAX__) {
        return -1;
    }

    Process* child = nullptr;
    const auto peek = table.peek_child_exit(parent.pid(), static_cast<int>(pid), child);
    if (peek == TASK_PEEK_RUNNING) {
        return SYSCALL_ERR_WOULD_BLOCK;
    }
    if (peek != TASK_PEEK_FOUND) {
        return -1;
    }

    TaskExitResult result{};
    if (!encode_exit_result(child->exit_info(), result) ||
        user_copy_to(parent.root(), result_address, &result, sizeof(result)) != SV39_OK) {
        return -1;
    }

    // Writeback can fail. Keep the child's exit record until the result is delivered.
    const int matched_pid = child->pid();
    if (child->reset() != 0) {
        PANIC_KERNEL("exited child still owns resources");
    }
    return matched_pid;
}

long collect_thread_exit(
    const task& caller, Process& process, long tid, uintptr_t result_address
) noexcept {
    if (tid < 0 || tid > __INT_MAX__ || tid == caller.task_id) {
        return -1;
    }

    auto* record = process.thread_exit_record(static_cast<int>(tid));
    if (record == nullptr) {
        return -1;
    }
    if (record->info.reason == TASK_EXIT_NONE) {
        return SYSCALL_ERR_WOULD_BLOCK;
    }

    TaskExitResult result{};
    if (!encode_exit_result(record->info, result) ||
        user_copy_to(process.root(), result_address, &result, sizeof(result)) != SV39_OK) {
        return -1;
    }

    // Consume the record only after delivery so a failed copy can be retried.
    *record = {};
    return tid;
}

namespace {
void wake_mutex_waiters(const Bind& bind) noexcept {
    for (task* waiter : bind.members) {
        if (waiter != nullptr && waiter->state == TASK_BLOCKED && waiter->waiting_for_mutex) {
            waiter->waiting_for_mutex = false;
            waiter->state = TASK_READY;
        }
    }
}
}

int update_mutex(const Bind& bind, int tid, ThreadState state) noexcept {
    const int result = bind.process->mutex(tid, state);
    if (state == MUTEX_UNLOCK && result == 0) {
        wake_mutex_waiters(bind);
    }
    return result;
}

void notify_thread_exit(const Bind& bind, int tid) noexcept {
    if (bind.process->abandon_mutex(tid)) {
        wake_mutex_waiters(bind);
    }
    for (task* waiter : bind.members) {
        if (waiter != nullptr && waiter->state == TASK_BLOCKED && waiter->waiting_tid == tid) {
            waiter->waiting_tid = -1;
            waiter->state = TASK_READY;
        }
    }
}
}
