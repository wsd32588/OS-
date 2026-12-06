#ifndef TINYOS_TEST_TASK_FACTORY_HPP
#define TINYOS_TEST_TASK_FACTORY_HPP

#include "task/private/task_table.hpp"

#include "arch/riscv/trap.h"
#include "test_support.hpp"

namespace tinyos_test {

struct TestTask {
    int id;
    int slot;
    task* execution;
    tinyos::Process* process;
};

// This factory creates table records with empty user spaces. It never bypasses
// allocation/recycling, and does not claim to execute real user processes.
class TaskFactory {
public:
    TaskFactory() {
        require_equal(table_.reset(), 0, "initialize test task table");
    }

    TestTask create(int parent_id, unsigned long argument) {
        task* execution = nullptr;
        const int id = table_.allocate(TASK_KIND_USER, &execution);
        require(id >= 0 && execution != nullptr, "allocate a test task record");
        auto* bind = table_.binding(execution->binding);
        require(execution->kind == TASK_KIND_USER && bind != nullptr && bind->process != nullptr,
                "allocate binds a user task to its process");

        bind->process->set_parent_id(parent_id);
        execution->context.frame->a0 = argument;
        return {id, table_.slot_of(execution), execution, bind->process};
    }

    void finish(const TestTask& target, long status) {
        require_equal(table_.find_slot(target.id), target.slot,
                      "finish targets the current public identity");
        auto* bind = table_.binding(target.execution->binding);
        require(bind != nullptr && bind->files_empty() && bind->address_space->empty(),
                "metadata factory owns no files or physical user resources");
        target.process->record_exit({TASK_EXIT_REQUESTED, status, 0});
        target.execution->state = TASK_DEAD;
        require(table_.retire_binding(*target.execution, *bind),
                "retire the exited process binding");
    }

    void reap(const TestTask& target) {
        require_equal(table_.find_slot(target.id), target.slot,
                      "reap targets the current public identity");
        require_equal(target.process->reset(), 0, "reset exited process");
        require_equal(table_.recycle_dead_slot(target.slot), tinyos::TaskTable::RecycleResult::Ok,
                      "recycle a completed test record");
    }

    tinyos::TaskTable& table() noexcept { return table_; }

private:
    tinyos::TaskTable table_{};
};

} // namespace tinyos_test

#endif
