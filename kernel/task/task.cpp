#include "task/private/task.hpp"

void task::clear_metadata() noexcept {
    context.frame = nullptr;
    entry = nullptr;
    task_id = -1;
    waiting_tid = -1;
    waiting_for_mutex = false;
    waiting_for_console_input = false;
    kind = TASK_KIND_KERNEL;
    sleep_ticks = 0;
    user_stack_base = 0;
    binding = {};
}
