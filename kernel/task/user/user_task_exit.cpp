#include "task/private/user_task.hpp"

#include "arch/riscv/trap.h"
#include "arch/riscv/vm_arch.h"
#include "drivers/uart.h"
#include "process/process.hpp"
#include "runtime/panic.h"
#include "task/private/task.hpp"
#include "task/private/task_table.hpp"

namespace tinyos::user_task {
namespace {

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
    const TaskExitInfo exit_info{
        .reason = reason,
        .status = reason == TASK_EXIT_REQUESTED ? status : 0,
        .fault_scause = reason == TASK_EXIT_FAULT ? frame.scause : 0,
    };

    if (table.has_other_live_task(current)) {
        if (current.user_stack_base != 0) {
            const int result =
                current.proc->release_thread_stack(current.user_stack_base);
            if (result != SV39_OK) {
                PANIC_KERNEL("thread stack release failed");
            }
        }

        if (auto* info = current.proc->thread_exit_info(current.task_id); info != nullptr) {
            *info = exit_info;
        }
        return;
    }
    const int current_pid = current.proc->pid();
    const bool is_reaper = current_pid == reaper_pid;

    if (is_reaper) {
        if (table.has_children(current_pid)) {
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

        table.reparent_children(current_pid, reaper_pid);
    }

    current.proc->record_exit(exit_info);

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
