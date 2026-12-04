#pragma once

#include <stdint.h>

#include "task/task_exit_info.h"

struct task;
struct trap_frame;
typedef struct Sv39PageTable Sv39PageTable;
typedef struct UserAddressSpace UserAddressSpace;
namespace tinyos { class TaskTable; }
namespace tinyos {class Process; }
namespace tinyos::user_task {
// Maps a new stack page below stack_top. The caller keeps scheduling disabled.
int create_thread(TaskTable& table, Process& process,
                  uintptr_t entry, uintptr_t stack_top, uintptr_t argument);
int create(TaskTable& table, const Sv39PageTable* kernel_root,
           uintptr_t entry, uintptr_t stack_top, UserAddressSpace& source,
           uintptr_t argument, int parent_id);
int fork(TaskTable& table, task& parent, const trap_frame& frame);
int exec(task& current, trap_frame& frame,
         const Sv39PageTable* kernel_root,uint64_t program_id,  uintptr_t argument);
void finish(TaskTable& table, task& current, const trap_frame& frame,
            const Sv39PageTable* kernel_root, int reaper_pid,
            TaskExitReason reason, long status);
TaskPeekResult peek_exit(
    const TaskTable& table, const task& parent, int requested_id,
    TaskExitInfo& result, int& matched_id) noexcept;
Process* find_exited_child(TaskTable& table, const task& parent, int pid) noexcept;
int find_reaper(const TaskTable& table, int reaper_pid) noexcept;
int exec_path(
    task& current, trap_frame& frame, const Sv39PageTable* kernel_root,
    uintptr_t path_address, uint64_t path_length, uintptr_t argument);

int exec_path_args(
    task& current, trap_frame& frame, const Sv39PageTable* kernel_root,
    uintptr_t path_address, uint64_t path_length, uintptr_t argv_address, uint64_t argc);
}
