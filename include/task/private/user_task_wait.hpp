#pragma once

#include <stdint.h>

struct task;
struct TaskExitInfo;
struct TaskExitResult;
enum ThreadState : int;

namespace tinyos {
struct Bind;
class Process;

namespace user_task {
bool encode_exit_result(const TaskExitInfo& info, TaskExitResult& result) noexcept;
long collect_thread_exit(const task& caller, Process& process, long tid,
                         uintptr_t result_address) noexcept;
int update_mutex(const Bind& bind, int tid, ThreadState state) noexcept;
void notify_thread_exit(const Bind& bind, int tid) noexcept;
}
}
