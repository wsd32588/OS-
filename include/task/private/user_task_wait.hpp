#pragma once

#include <stdint.h>

struct task;
enum ThreadState : int;

namespace tinyos {
struct Bind;
class Process;
class TaskTable;

namespace user_task {
// The caller has validated the parent and keeps scheduling disabled through writeback.
long collect_child_exit(TaskTable& table, const Process& parent, long pid,
                        uintptr_t result_address) noexcept;
long collect_thread_exit(const task& caller, Process& process, long tid,
                         uintptr_t result_address) noexcept;
int update_mutex(const Bind& bind, int tid, ThreadState state) noexcept;
void notify_thread_exit(const Bind& bind, int tid) noexcept;
}
}
