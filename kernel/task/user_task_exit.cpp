#include "task/private/user_task.hpp"

#include "arch/riscv/trap.h"
#include "arch/riscv/vm_arch.h"
#include "drivers/uart.h"
#include "process/process.hpp"
#include "task/private/task.hpp"
#include "task/private/task_table.hpp"

namespace tinyos::user_task {
namespace {
/*
bool is_child_of(const task& candidate, int parent_id) noexcept {
    return candidate.state != TASK_UNUSED && candidate.kind == TASK_KIND_USER &&
           candidate.proc != nullptr && candidate.proc->parent_id() == parent_id;
}
*/

bool has_exit_reason(TaskExitReason reason) noexcept {
    return reason == TASK_EXIT_REQUESTED || reason == TASK_EXIT_FAULT;
}

bool _is_have_child(int parent_pid, TaskTable& table) {
    for (int i = 0; i < table.kCapacity; ++i) {
        const Process& child = *table.process_at(i);
        if (child.pid() >= 0 && child.parent_id() == parent_pid) {
            return true;
        }
    }

    return false;
}

void reparent_children(int old_parent_id, int new_parent_id, TaskTable& table) {
    for (int i = 0; i < table.kCapacity; ++i) {
        Process& child = *table.process_at(i);
        if (child.pid() >= 0 && child.parent_id() == old_parent_id) {
            child.set_parent_id(new_parent_id);
        }
    }
}

void release_process_resources(Process& process, const Sv39PageTable* kernel_root) {
    if (sv39_activate(kernel_root) != SV39_OK) {
        uart_puts("[sched] activating kernel root failed\n");
        for (;;) {
            asm volatile("wfi");
        }
    }

    process.binding()->close_files();
    const int res = process.release_address_space();

    if (res != SV39_OK) {
        uart_puts("[user memory] release failed: ");
        uart_put_hex((unsigned long)res);
        uart_puts("\n");
        for (;;) {
            asm volatile("wfi");
        }
    }
}
} // namespace

TaskPeekResult peek_exit(
    const TaskTable& table, const task& parent, int requested_id,
    TaskExitInfo& result, int& matched_id
) noexcept {
    bool has_matching_child = false;
    const int parent_id = parent.proc->pid();

    for (int i = 0; i < TaskTable::kCapacity; ++i) {
        const Process& child = *table.process_at(i);

        if (child.pid() < 0 || child.parent_id() != parent_id) {
            continue;
        }

        if (requested_id >= 0 && child.pid() != requested_id) {
            continue;
        }

        has_matching_child = true;
        const TaskExitInfo& info = child.exit_info();
        if (info.reason == TASK_EXIT_NONE) {
            // Keep scanning in case another matching child has exited.
            continue;
        }

        if (!child.resources_empty() || !has_exit_reason(info.reason)) {
            return TASK_PEEK_INVALID;
        }

        matched_id = child.pid();
        result = info;
        return TASK_PEEK_FOUND;
    }

    return has_matching_child ? TASK_PEEK_RUNNING : TASK_PEEK_INVALID;
}

Process* find_exited_child(TaskTable& table, const task& parent, int pid) noexcept {
    for (int i = 0; i < TaskTable::kCapacity; ++i) {
        Process* proc = table.process_at(i);
        if (proc->parent_id() == parent.proc->pid() && proc->pid() == pid &&
            has_exit_reason(proc->exit_info().reason)) {
            return proc;
        }
    }

    return nullptr;
}

int find_reaper(const TaskTable& table, int reaper_pid) noexcept {
    const int slot_index = table.find_slot_by_pid(reaper_pid);
    if (slot_index < 0) {
        return -1;
    }

    const struct task& reaper = *table.at(slot_index);
    if (reaper.kind != TASK_KIND_USER || reaper.state == TASK_DEAD || reaper.proc == nullptr ||
        reaper.proc->root() == nullptr || reaper.proc->parent_id() != tinyos::kNoParentId) {
        return -1;
    }

    return slot_index;
}

void finish(
    TaskTable& table,
    task& current,
    const trap_frame& frame,
    const Sv39PageTable* kernel_root,
    int reaper_pid,
    TaskExitReason reason,
    long status
) {
    current.state = TASK_DEAD;

    for (int i = 0; i < table.high_water(); ++i) {
        const task& other = *table.at(i);
        if (other.proc == current.proc &&
            (other.state == TASK_READY ||
            other.state == TASK_RUNNING ||
            other.state == TASK_BLOCKED)) {
            return;
        }
    }
    const int current_pid = current.proc->pid();
    const bool is_reaper = current_pid == reaper_pid;

    if (is_reaper) {
        if (_is_have_child(current_pid, table)) {
            uart_puts("[task] reaper cannot exit while children remain\n");
            for (;;) {
                asm volatile("wfi");
            }
        }
    } else {
        if (find_reaper(table, reaper_pid) < 0) {
            uart_puts("[task] invalid user reaper\n");
            for (;;) {
                asm volatile("wfi");
            }
        }

        reparent_children(current_pid, reaper_pid, table);
    }

    current.proc->record_exit(
        TaskExitInfo{
            .reason = reason,
            .status = reason == TASK_EXIT_REQUESTED ? status : 0,
            .fault_scause = reason == TASK_EXIT_FAULT ? frame.scause : 0
        }
    );

    if (reason == TASK_EXIT_FAULT) {
        uart_puts("\n[user fault]\n");
        uart_puts("scause = ");
        uart_put_hex(frame.scause);
        uart_putchar('\n');

        uart_puts("sepc = ");
        uart_put_hex(frame.sepc);
        uart_putchar('\n');

        uart_puts("stval = ");
        uart_put_hex(frame.stval);
        uart_putchar('\n');
    }

    const int task_id = current.task_id;
    release_process_resources(*current.proc, kernel_root);

    if (current.proc->exit_info().reason == TASK_EXIT_REQUESTED) {
#if TINYOS_KERNEL_TRACE
        uart_puts("[task] user exit id=");
        uart_put_hex((unsigned long)task_id);
        uart_puts(" status=");
        uart_put_hex((unsigned long)current.proc->exit_info().status);
        uart_putchar('\n');
#endif
    } else {
        uart_puts("[task] user fault id=");
        uart_put_hex((unsigned long)task_id);
        uart_puts(" scause=");
        uart_put_hex(current.proc->exit_info().fault_scause);
        uart_putchar('\n');
    }
}

} // namespace tinyos::user_task
