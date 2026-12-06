#pragma once

#include "lib/fixed_slots.hpp"
#include "process/bind.hpp"
#include "task/private/task.hpp"

namespace tinyos {
class TaskTable {
    public:
    static constexpr int kCapacity = 5;

    enum class RecycleResult {
        Ok,
        InvalidSlot,
        WrongState,
    };

    constexpr TaskTable() = default;

    TaskTable(const TaskTable&) = delete;
    TaskTable& operator=(const TaskTable&) = delete;
    TaskTable(TaskTable&&) = delete;
    TaskTable& operator=(TaskTable&&) = delete;

    [[nodiscard]] int reset();
    task* at(int slot_index) noexcept;
    const task* at(int slot_index) const noexcept;
    Process* process_at(int slot_index) noexcept;
    const Process* process_at(int slot_index) const noexcept;
    const Process* find_process(int pid) const noexcept;
    Bind* binding(BindHandle handle) noexcept;
    const Bind* binding(BindHandle handle) const noexcept;

    bool has_children(int parent_pid) const noexcept;
    void reparent_children(int parent_pid, int new_parent_pid) noexcept;
    // The result borrows the child until scheduling resumes. Only FOUND writes child_out.
    TaskPeekResult peek_child_exit(
        int parent_pid, int requested_pid, Process*& child_out
    ) noexcept;

    int high_water() const noexcept;
    int find_slot(int task_id) const noexcept;
    int slot_of(const task* target) const noexcept;
    // Supplied Bind objects are short-lived borrows already resolved from this table.
    [[nodiscard]] int allocate(task_kind kind, task** task_out, Bind* existing_bind = nullptr);
    [[nodiscard]] bool retire_binding(task& execution, Bind& bind) noexcept;
    [[nodiscard]] RecycleResult recycle_dead_slot(int slot_index);

    private:
    void release_binding(BindHandle handle, Bind& bind) noexcept;
    FixedSlots<task, kCapacity> tasks_{};
    FixedSlots<Process, kCapacity> process_{};
    ResourceSlots<Bind, BindTag, kCapacity> binds_{};
    int high_water_{};
    uint64_t next_task_id_{};
};
}
