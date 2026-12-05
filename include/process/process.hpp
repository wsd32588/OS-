#ifndef TINYOS_PROCESS_HPP
#define TINYOS_PROCESS_HPP

#include "mm/user_address_space/user_address_space.h"
#include "task/task_exit_info.h"
#include "lib/fixed_slots.hpp"

enum ThreadState : int {
    MUTEX_LOCK = -1,
    MUTEX_UNLOCK = -2
};

struct ThreadExitRecord {
    int tid{-1};
    TaskExitInfo info{};
};


namespace tinyos {
struct Bind;
inline constexpr int kNoParentId = -1;
inline constexpr int kMaxThread = 4;

inline constexpr int kMutexAbandoned = -1;
inline constexpr int kMutexUnlocked = -2;

class Process {
public:
    constexpr Process() = default;

    // 显式禁用拷贝(语义：禁止复制进程实体)
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    // 显式禁用移动(语义：进程栈与内部现场自指向，禁止搬移所有权)
    Process(Process&&) = delete;
    Process& operator=(Process&&) = delete;

    void adopt(UserAddressSpace& source) noexcept;
    const Sv39PageTable* root() const noexcept;

    void record_exit(TaskExitInfo res) noexcept;
    [[nodiscard]] int release_address_space();
    const TaskExitInfo& exit_info() const noexcept;
    [[nodiscard]] int clone_address_space(UserAddressSpace& output) const;
    int parent_id() const noexcept;
    void set_parent_id(int parent_id) noexcept;

    bool resources_empty() const noexcept;
    [[nodiscard]] int reset();
    int pid() const noexcept;
    void set_pid(int pid) noexcept;
    bool abandon_mutex(int tid) noexcept;

    // stack_base is a page-aligned user VA. Release requires a stack no task is using.
    [[nodiscard]] int allocate_thread_stack(uintptr_t stack_base) noexcept;
    [[nodiscard]] int release_thread_stack(uintptr_t stack_base) noexcept;
    int find_thread_by_tid(const int tid) const noexcept;
    TaskExitInfo* thread_exit_info(const int tid) noexcept;
    void reset_mutex() noexcept;

    [[nodiscard]] bool bind_to(Bind* bind) noexcept;
    Bind* binding() noexcept;
    const Bind* binding() const noexcept;
    [[nodiscard]] int find_empty_thread() const noexcept;
    [[nodiscard]] bool set_tid(int index, int tid) noexcept;
    [[nodiscard]] int owner_mutex_tid() const noexcept;
    ThreadExitRecord* thread_exit_record(int tid) noexcept;

    int mutex(int tid, ThreadState state) noexcept;
private:
    UserAddressSpace user_space_{};
    FixedSlots<ThreadExitRecord, kMaxThread> thread_exit_{};
    int mutex_owner_tid{kMutexUnlocked};
    TaskExitInfo exit_info_{};
    Bind* bind_{};
    int parent_id_{kNoParentId};
    int pid_{-1};
};

}

#endif
