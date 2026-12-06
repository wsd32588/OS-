// Appended only to the isolated scheduler translation unit.
#include "process/bind.hpp"

extern "C" const task* regression_task(int slot) {
    return g_task_table.at(slot);
}
extern "C" const tinyos::Process* regression_task_process(const task* execution) {
    const auto* bind = execution == nullptr ? nullptr : g_task_table.binding(execution->binding);
    return bind == nullptr ? nullptr : bind->process;
}
extern "C" int regression_current_slot() {
    return current_task;
}
