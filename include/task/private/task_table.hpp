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

    int high_water() const noexcept;
    int find_slot(int task_id) const noexcept;
    int find_slot_by_pid(int pid) const noexcept;
    int slot_of(const task* target) const noexcept;
    // A supplied process must be a live user process in this table.
    [[nodiscard]] int allocate(task_kind kind, task** task_out, Process* existing_process = nullptr);
    [[nodiscard]] RecycleResult recycle_dead_slot(int slot_index);
    bool has_other_live_task(const task& current) const noexcept;

    private:
    FixedSlots<task, kCapacity> tasks_{};
    FixedSlots<Process, kCapacity> process_{};
    FixedSlots<Bind, kCapacity> binds_{};
    int high_water_{};
    uint64_t next_task_id_{};
};
}
