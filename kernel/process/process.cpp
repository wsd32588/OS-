#include "process/process.hpp"

#include "arch/riscv/vm_arch.h"
#include "mm/physical/pmm.h"
#include "mm/user_address_space/user_address_space.h"
#include "process/bind.hpp"

namespace tinyos {
namespace {

bool is_user_stack_page(uintptr_t address) noexcept {
    constexpr uintptr_t kUserStart = uintptr_t{USER_ADDRESS_SPACE_ROOT_INDEX} << 30;
    constexpr uintptr_t kUserEnd = kUserStart + (uintptr_t{1} << 30);
    return address >= kUserStart && address < kUserEnd &&
           (address & (SV39_PAGE_SIZE - 1U)) == 0;
}

} // namespace

const Sv39PageTable* Process::root() const noexcept {
    return user_space_.root;
}

const TaskExitInfo& Process::exit_info() const noexcept {
    return exit_info_;
}

Bind* Process::binding() noexcept {
    return bind_;
}

const Bind* Process::binding() const noexcept {
    return bind_;
}

void Process::set_pid(int pid) noexcept {
    pid_ = pid;
}

bool Process::abandon_mutex(int tid) noexcept {
    if (tid < 0 || mutex_owner_tid != tid) {
        return false;
    }

    mutex_owner_tid = kMutexAbandoned;
    return true;
}

void Process::reset_mutex() noexcept {
    mutex_owner_tid = kMutexUnlocked;
}

int Process::pid() const noexcept {
    return pid_;
}

int Process::find_thread_by_tid(int tid) const noexcept {
    if (tid < 0) {
        return -1;
    }

    return thread_exit_.find_if(kMaxThread, [tid](const ThreadExitRecord& record) {
        return record.tid == tid;
    });
}

TaskExitInfo* Process::thread_exit_info(int tid) noexcept {
    auto* record = thread_exit_.at(find_thread_by_tid(tid));
    return record == nullptr ? nullptr : &record->info;
}

int Process::find_empty_thread() const noexcept {
    return thread_exit_.find_if(kMaxThread, [](const ThreadExitRecord& record) {
        return record.tid == -1;
    });
}

ThreadExitRecord* Process::thread_exit_record(int tid) noexcept {
    return thread_exit_.at(find_thread_by_tid(tid));
}

bool Process::set_tid(int index, int tid) noexcept {
    auto* record = thread_exit_.at(index);
    if (record == nullptr || record->tid != -1 || tid < 0) {
        return false;
    }

    *record = ThreadExitRecord{.tid = tid};
    return true;
}

[[nodiscard]]
int Process::owner_mutex_tid() const noexcept {
    return mutex_owner_tid;
}

int Process::mutex(int tid, ThreadState state) noexcept {
    if (tid < 0) {
        return -1;
    }

    switch (state) {
    case MUTEX_LOCK:
        if (mutex_owner_tid == kMutexAbandoned || mutex_owner_tid == tid) {
            return -1;
        }
        if (mutex_owner_tid != kMutexUnlocked) {
            return -2; // 另一条线程持锁，调度器应挂起调用者。
        }
        mutex_owner_tid = tid;
        return 0;

    case MUTEX_UNLOCK:
        if (mutex_owner_tid != tid) {
            return -1;
        }
        mutex_owner_tid = kMutexUnlocked;
        return 0;
    }

    return -1;
}

bool Process::resources_empty() const noexcept {
    return (bind_ == nullptr || bind_->files_empty()) && user_space_.empty();
}

int Process::clone_address_space(UserAddressSpace& output) const {
    return user_address_space_clone(&user_space_, &output);
}

int Process::parent_id() const noexcept {
    return parent_id_;
}

void Process::set_parent_id(int parent_id) noexcept {
    parent_id_ = parent_id;
}

int Process::allocate_thread_stack(uintptr_t stack_base) noexcept {
    auto& memory = user_space_.user_memory;
    auto* root = user_space_.root;

    if (root == nullptr || memory.root != root || !is_user_stack_page(stack_base)) {
        return SV39_ERR_INVALID_ARGUMENT;
    }
    if (memory.page_count >= USER_MEMORY_MAX_PAGE) {
        return SV39_ERR_NO_MEMORY;
    }
    if (user_memory_find_page(&memory, stack_base) != nullptr) {
        return SV39_ERR_ALREADY_MAPPED;
    }

    void* page = pmm_alloc_page();
    if (page == nullptr) {
        return SV39_ERR_NO_MEMORY;
    }

    constexpr uint64_t kStackFlags =
        SV39_PTE_U | SV39_PTE_R | SV39_PTE_W | SV39_PTE_A | SV39_PTE_D;

    const int result = sv39_map_page(
        root, stack_base, reinterpret_cast<uintptr_t>(page), kStackFlags);
    if (result != SV39_OK) {
        if (pmm_free_page(page) != 0) {
            return SV39_ERR_PAGE_FREE_FAILED;
        }
        if (result == SV39_ERR_NO_MEMORY) {
            // 页表建立到一半时，可能已经分配了空的中间表。
            sv39_flush_all();
            const int cleanup = root->reclaim_empty_tables(stack_base);
            sv39_flush_all();
            if (cleanup != SV39_OK && cleanup != SV39_ERR_NOT_MAPPED) {
                return cleanup;
            }
        }
        return result;
    }
    // Mapping a stack may also install a non-leaf PTE.
    sv39_flush_all();
    memory.pages[memory.page_count++] = {stack_base, page};

    return SV39_OK;
}

int Process::release_thread_stack(uintptr_t stack_base) noexcept {
    auto& memory = user_space_.user_memory;
    auto* root = user_space_.root;

    if (root == nullptr || memory.root != root || !is_user_stack_page(stack_base) ||
        memory.page_count > USER_MEMORY_MAX_PAGE) {
        return SV39_ERR_INVALID_ARGUMENT;
    }

    const UserMemoryPage* page = user_memory_find_page(&memory, stack_base);
    if (page == nullptr) {
        return SV39_ERR_NOT_MAPPED;
    }

    const size_t index = static_cast<size_t>(page - memory.pages);
    UserMemoryPage& record = memory.pages[index];

    const int unmap = sv39_unmap_page(root, stack_base);
    if (unmap != SV39_OK && unmap != SV39_ERR_NOT_MAPPED) {
        return unmap;
    }
    // The stack address was validated before changing the leaf PTE.
    (void)sv39_flush_page(stack_base);

    if (record.physical_page != nullptr) {
        if (pmm_free_page(record.physical_page) != 0) {
            return SV39_ERR_PAGE_FREE_FAILED;
        }
        record.physical_page = nullptr;
    }

    const int cleanup = root->reclaim_empty_tables(stack_base);
    sv39_flush_all();
    if (cleanup != SV39_OK && cleanup != SV39_ERR_NOT_MAPPED) {
        return cleanup;
    }

    for (size_t i = index + 1; i < memory.page_count; ++i) {
        memory.pages[i - 1] = memory.pages[i];
    }
    memory.pages[--memory.page_count] = {};
    return SV39_OK;
}

int Process::reset() {
    if (!resources_empty()) {
        return -1;
    }
    mutex_owner_tid = kMutexUnlocked;
    user_space_ = {};
    exit_info_ = {};
    for (int index = 0; index < kMaxThread; ++index) {
        thread_exit_[index] = {};
    }
    parent_id_ = {kNoParentId};
    pid_ = -1;
    bind_ = nullptr;
    return 0;
}
void Process::adopt(UserAddressSpace& source) noexcept {
    user_space_ = source;
    source = {};
}

void Process::record_exit(TaskExitInfo res) noexcept {
    exit_info_ = res;
}

int Process::release_address_space() {
    int res = user_address_space_release(&user_space_);

    return res;
}

bool Process::bind_to(
    Bind* bind
) noexcept {
    if (bind == nullptr || bind_ != nullptr) {
        return false;
    }

    bind_ = bind;
    return true;
}
}
