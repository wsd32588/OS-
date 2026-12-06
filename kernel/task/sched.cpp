#include "task/sched.h"

#include <stdint.h>

#include "arch/riscv/task_context.h"
#include "arch/riscv/trap.h"
#include "arch/riscv/vm_arch.h"
#include "drivers/uart.h"
#include "process/bind.hpp"
#include "runtime/panic.h"
#include "task/private/task_table.hpp"
#include "task/private/user_task.hpp"
#include "task/private/user_task_wait.hpp"
#include "task/task_exit_result.h"
#include "task/syscall.h"
#include "mm/user_address_space/user_access.h"
#include "task/private/syscall_context.hpp"


namespace {
constinit tinyos::TaskTable g_task_table{};
}
#define SSTATUS_SPIE (1UL << 5)
#define SSTATUS_SPP (1UL << 8)

#define IDLE_TASK_ID (-1)

static const Sv39PageTable* g_kernel_root;
static int g_user_reaper_id = tinyos::kNoParentId;

static int current_task;
// 单核调度器借用当前任务的 Bind。调度时校验句柄，解绑前清空。
static tinyos::Bind* g_current_bind;
static struct task idle_task;

static task* current_user_task_metadata(tinyos::Bind** binding_out = nullptr);
static int g_pending_recycle_slot = -1;

extern "C" void task_enter(
    struct trap_frame* frame
);

static void idle_entry(void) {
#if TINYOS_KERNEL_TRACE
    uart_puts("[idle] entered\n");
#endif

    for (;;) {
        asm volatile("wfi");
    }
}

[[noreturn]] static void sched_fatal(const char* reason) {
    uart_puts("[sched] fatal: ");
    uart_puts(reason);
    uart_putchar('\n');
    for (;;) {
        asm volatile("wfi");
    }
}

void task_exit(void)
{
    if (current_task >= 0) {
        g_task_table.at(current_task)->state = TASK_DEAD;
    }

    /*
     * 等下一次 timer interrupt
     * 把这个 DEAD task 换出去。
     */
    for (;;) {
        asm volatile("wfi");
    }
}

static void activate_context(int slot, const task& execution) {
    const Sv39PageTable* root = g_kernel_root;
    tinyos::Bind* bind = nullptr;

    if (execution.kind == TASK_KIND_USER) {
        bind = g_task_table.binding(execution.binding);
        if (bind == nullptr) {
            sched_fatal("user task has no Bind");
        }

        root = bind->root();
        if (root == nullptr) {
            sched_fatal("user task has no root");
        }
    }

    if (sv39_activate(root) != SV39_OK) {
        sched_fatal("activate page table failed");
    }
    current_task = slot;
    g_current_bind = bind;
}

static void wake_sleeping_tasks(void) {
    for (int i = 0; i < g_task_table.high_water(); ++i) {
        if (g_task_table.at(i)->state == TASK_BLOCKED &&
            g_task_table.at(i)->sleep_ticks > 0) {
            --g_task_table.at(i)->sleep_ticks;

            if (g_task_table.at(i)->sleep_ticks == 0) {
                g_task_table.at(i)->state = TASK_READY;
            }
        }
    }
}

int sched_init(const Sv39PageTable* kernel_root) {
    if (kernel_root == nullptr) {
        return -1;
    }

    const uintptr_t root_address = (uintptr_t)kernel_root;
    if ((root_address >> 56U) != 0 || //检查物理地址编码范围
        (root_address & (SV39_PAGE_SIZE - 1U)) != 0) { // 检查对齐情况
        return -1;
    }

    if (g_task_table.reset() != 0) {
        return -1;
    }

    g_kernel_root = kernel_root;
    g_user_reaper_id = -1;
    current_task = IDLE_TASK_ID;
    g_current_bind = nullptr;
    g_pending_recycle_slot = -1;

    idle_task.clear_metadata();
    idle_task.state = TASK_READY;
    riscv_task_context_init(&idle_task.context);

    idle_task.context.frame->sepc = (unsigned long)idle_entry;
    idle_task.context.frame->sstatus = SSTATUS_SPP | SSTATUS_SPIE;

    return 0;
}


static void task_trampoline(void)
{
    void (*entry)(void) =
        g_task_table.at(current_task)->entry;

    entry();

#if TINYOS_KERNEL_TRACE
    uart_puts("\n[task] entry returned\n");
#endif

    task_exit();
}

int task_create(void (*entry)(void)) {
    if (entry == nullptr) {
        return -1;
    }

    struct task* task = nullptr;

    int task_id = g_task_table.allocate(TASK_KIND_KERNEL, &task);

    if (task_id < 0) {
        return -1;
    }
    /*
     *设置函数为entry,等待状态为READY
     */
    task->entry = entry;

    /*
     *sret后从task_trampoine 开始执行
     */
    task->context.frame->sepc =
        (unsigned long)task_trampoline;
    /*
     *SPP = 1
     *sret后回到S-mode
     *
     *SPIE = 1
     *sret 后SIE恢复到1
     */
    task->context.frame->sstatus =
        SSTATUS_SPP |
        SSTATUS_SPIE;

    return task_id;
}

static bool supervisor_interrupts_disabled(void) {
    unsigned long sstatus_value{};
    asm volatile(
        "csrr %0, sstatus"
        : "=r"(sstatus_value)
        :
        : "memory"
    );
    return (sstatus_value & (1UL << 1)) == 0;
}

static bool is_boot_task_context(void) {
    if (!supervisor_interrupts_disabled() ||
        current_task != IDLE_TASK_ID ||
        g_task_table.high_water() > tinyos::TaskTable::kCapacity) {
        return false;
    }

    for (int i = 0; i < g_task_table.high_water(); ++i) {
        if (g_task_table.at(i)->state == TASK_RUNNING) {
            return false;
        }
    }
    return true;
}

static int user_creation_parent_id(int& parent_id_out) {
    if (g_user_reaper_id == tinyos::kNoParentId) {
        if (!is_boot_task_context()) {
            return -1;
        }
        parent_id_out = tinyos::kNoParentId;
        return 0;
    }

    if (!supervisor_interrupts_disabled()) {
        return -1;
    }

    tinyos::Bind* bind = nullptr;
    if (current_user_task_metadata(&bind) == nullptr ||
        tinyos::user_task::find_reaper(g_task_table, g_user_reaper_id) == nullptr) {
        return -1;
    }

    parent_id_out = bind->process->pid();
    return 0;
}

int task_create_user(uintptr_t entry, uintptr_t stack_top,
                     UserAddressSpace* space, uintptr_t argument) {
    if (space == nullptr) {
        return -1;
    }
    int parent_id = tinyos::kNoParentId;
    if (user_creation_parent_id(parent_id) != 0) {
        return -1;
    }
    return tinyos::user_task::create(
        g_task_table, g_kernel_root, entry, stack_top,
        *space, argument, parent_id);
}

static int find_next_runnable(void) {
    if (g_task_table.high_water() == 0) {
        return -1;
    }

    for (int offset = 1;
        offset <= g_task_table.high_water();
        ++offset) {
        int index =
            (current_task + offset) % g_task_table.high_water();

        if (g_task_table.at(index)->state == TASK_READY) {
            return index;
        }
    }
    /*
    *找到下一个可运行的task
    */

    return -1;
}

static struct trap_frame* sched_reschedule(
    struct trap_frame* frame
) {

    if (current_task >= g_task_table.high_water()) {
        return frame;
    }

    if (current_task >= 0) {
        g_task_table.at(current_task)->context.frame = frame;

        if (g_task_table.at(current_task)->state == TASK_RUNNING) {
            g_task_table.at(current_task)->state = TASK_READY;
        }
    }
    else {
        idle_task.context.frame = frame;
    }

    int next = find_next_runnable();

    if (next >= 0) {
        task& execution = *g_task_table.at(next);
        execution.state = TASK_RUNNING;
        // 选回原任务时，当前页表和已解析的 Bind 仍属于这次 trap 的任务。
        if (next == current_task) {
            return frame;
        }
        activate_context(next, execution);
        return execution.context.frame;
    }

    /*
     *切换到下一个任务
    *返回值是下一个任务的TrapFrame
    *trap_entry操作会:
    *sp = 返回值(returned_value)
    *restore registers
    *sret
    */
    activate_context(IDLE_TASK_ID, idle_task);
    return idle_task.context.frame;
}

static task* current_user_task_metadata(tinyos::Bind** binding_out) {
    if (g_task_table.high_water() <= 0 || g_task_table.high_water() > tinyos::TaskTable::kCapacity ||
        current_task < 0 || current_task >= g_task_table.high_water()) {
        return nullptr;
    }

    struct task* current = g_task_table.at(current_task);
    if (current->state != TASK_RUNNING ||
        current->kind != TASK_KIND_USER ||
        current->task_id < 0) {
        return nullptr;
    }

    auto* bind = g_current_bind;
    if (bind == nullptr || bind->root() == nullptr) {
        return nullptr;
    }
    if (binding_out != nullptr) {
        *binding_out = bind;
    }
    return current;
}

struct trap_frame* sched_on_timer(
    struct trap_frame* frame
) {

    if (frame == nullptr) {
        return nullptr;
    }

    wake_sleeping_tasks();

    return sched_reschedule(frame);
}

struct trap_frame* sched_on_yield(
    struct trap_frame* frame
) {
    if (g_task_table.high_water() == 0 ||
        current_task < 0 ||
        frame == nullptr
    ) {
        return frame;
    }

    return sched_reschedule(frame);
}

static task* current_user_task_for_syscall(
    trap_frame* frame, tinyos::Bind** binding_out = nullptr
) {
    if (frame == nullptr || (frame->sstatus & SSTATUS_SPP) != 0 ||
        !supervisor_interrupts_disabled()) {
        return nullptr;
    }
    return current_user_task_metadata(binding_out);
}

tinyos::FileSyscallResources tinyos::current_file_syscall_resources(trap_frame* frame) noexcept {
    Bind* bind = nullptr;
    if (current_user_task_for_syscall(frame, &bind) == nullptr) {
        return {};
    }
    return {&bind->files, bind->root()};
}

int sched_fork_current(trap_frame* frame) {
    tinyos::Bind* bind = nullptr;
    if (current_user_task_for_syscall(frame, &bind) == nullptr) {
        return -1;
    }

    return tinyos::user_task::fork(g_task_table, *bind, *frame);
}

template <auto Exec, typename... Args>
static int exec_current(trap_frame* frame, Args... args) {
    tinyos::Bind* bind = nullptr;
    task* current = current_user_task_for_syscall(frame, &bind);
    if (current == nullptr || bind->has_other_live_task(*current)) {
        return -1;
    }
    return Exec(*current, *bind->process, *frame, g_kernel_root, args...);
}

int sched_exec_current(trap_frame* frame, uint64_t program_id, uintptr_t user_argument) {
    return exec_current<tinyos::user_task::exec>(frame, program_id, user_argument);
}

int sched_exec_path(
    trap_frame* frame, uintptr_t path_address, uint64_t path_length, uintptr_t user_argument
) {
    return exec_current<tinyos::user_task::exec_path>(
        frame, path_address, path_length, user_argument);
}

int sched_exec_path_args(
    trap_frame* frame, uintptr_t path_address, uint64_t path_length,
    uintptr_t argv_address, uint64_t argc
) {
    return exec_current<tinyos::user_task::exec_path_args>(
        frame, path_address, path_length, argv_address, argc);
}

int sched_configure_user_reaper(int reaper_pid) {

    if (g_user_reaper_id != tinyos::kNoParentId ||
        !is_boot_task_context()) {
        return -1;
    }

    for (int i = 0; i < g_task_table.high_water(); ++i) {
        const task& target = *g_task_table.at(i);
        if (target.state != TASK_UNUSED && target.state != TASK_READY) {
            return -1;
        }
        if (target.state != TASK_UNUSED && target.kind == TASK_KIND_USER) {
            const auto* bind = g_task_table.binding(target.binding);
            if (bind == nullptr || bind->process->parent_id() != tinyos::kNoParentId) {
                return -1;
            }
        }
    }

    if (tinyos::user_task::find_reaper(g_task_table, reaper_pid) == nullptr) {
        return -1;
    }

    for (int i = 0; i < tinyos::TaskTable::kCapacity; ++i) {
        auto* process = g_task_table.process_at(i);
        if (process->pid() >= 0 && process->pid() != reaper_pid) {
            process->set_parent_id(reaper_pid);
        }
    }

    g_user_reaper_id = reaper_pid;
    return 0;
}

long sched_create_thread(
    struct trap_frame* frame,
    uintptr_t entry,
    uintptr_t stack_top,
    uintptr_t argument
) {
    tinyos::Bind* bind = nullptr;
    if (current_user_task_for_syscall(frame, &bind) == nullptr) {
        return -1;
    }
    return tinyos::user_task::create_thread(g_task_table, *bind, entry, stack_top, argument);
}

long sched_waitpid(trap_frame* frame, long pid, uintptr_t result_address) {
    tinyos::Bind* bind = nullptr;
    if (current_user_task_for_syscall(frame, &bind) == nullptr) {
        return -1;
    }
    return tinyos::user_task::collect_child_exit(g_task_table, *bind->process, pid, result_address);
}

long sched_waittid(trap_frame* frame, long tid, uintptr_t result_address) {
    tinyos::Bind* bind = nullptr;
    const task* current = current_user_task_for_syscall(frame, &bind);
    if (current == nullptr) {
        return -1;
    }
    return tinyos::user_task::collect_thread_exit(*current, *bind->process, tid, result_address);
}

static trap_frame* block_and_retry_syscall(task& current, trap_frame* frame) {
    current.state = TASK_BLOCKED;
    frame->sepc -= 4;
    return sched_reschedule(frame);
}

trap_frame* sched_block_console_read(trap_frame* frame) {
    task* current = current_user_task_for_syscall(frame);
    if (current == nullptr) {
        if (frame != nullptr) {
            frame->a0 = static_cast<unsigned long>(-1);
        }
        return frame;
    }

    // External interrupts stay disabled from the empty read through registration.
    current->waiting_for_console_input = true;
    return block_and_retry_syscall(*current, frame);
}

trap_frame* sched_on_console_input(trap_frame* frame) {
    bool woke_reader = false;
    for (int i = 0; i < g_task_table.high_water(); ++i) {
        task& reader = *g_task_table.at(i);
        if (reader.state == TASK_BLOCKED && reader.waiting_for_console_input) {
            reader.waiting_for_console_input = false;
            reader.state = TASK_READY;
            woke_reader = true;
        }
    }
    return woke_reader ? sched_reschedule(frame) : frame;
}

trap_frame* sched_waittid_blocking(
    trap_frame* frame, long tid, uintptr_t result_address
) {
    if (frame == nullptr) {
        return nullptr;
    }

    tinyos::Bind* bind = nullptr;
    task* current = current_user_task_for_syscall(frame, &bind);
    const long result = current == nullptr ? -1 :
        tinyos::user_task::collect_thread_exit(*current, *bind->process, tid, result_address);
    if (result != SYSCALL_ERR_WOULD_BLOCK) {
        frame->a0 = static_cast<unsigned long>(result);
        return frame;
    }

    current->waiting_tid = static_cast<int>(tid);
    return block_and_retry_syscall(*current, frame);
}

static struct trap_frame* finish_user_task(
    struct trap_frame* frame,
    TaskExitReason reason,
    long status
) {
    tinyos::Bind* bind = nullptr;
    task* exiting = current_user_task_for_syscall(frame, &bind);
    if (exiting == nullptr) {
        return frame;
    }
    const int exited_slot = current_task;
    tinyos::user_task::finish(
        g_task_table, *exiting, *bind, *frame, g_kernel_root,
        g_user_reaper_id, reason, status);

    tinyos::user_task::notify_thread_exit(*bind, exiting->task_id);
    g_current_bind = nullptr;
    if (!g_task_table.retire_binding(*exiting, *bind)) {
        PANIC_KERNEL("cannot detach exiting task from Bind");
    }

    struct trap_frame* next_frame = sched_reschedule(frame);
    g_pending_recycle_slot = exited_slot;
    return next_frame;
}

trap_frame* sched_mutex(trap_frame* frame, ThreadState state) {
    if (frame == nullptr) {
        return nullptr;
    }

    tinyos::Bind* bind = nullptr;
    task* current = current_user_task_for_syscall(frame, &bind);
    if (current == nullptr) {
        frame->a0 = static_cast<unsigned long>(-1);
        return frame;
    }

    const int result = tinyos::user_task::update_mutex(*bind, current->task_id, state);
    if (result == SYSCALL_ERR_WOULD_BLOCK) {
        current->waiting_for_mutex = true;
        return block_and_retry_syscall(*current, frame);
    }

    frame->a0 = static_cast<unsigned long>(result);
    return frame;
}

void sched_recycle_pending_task(void) {
    if (g_pending_recycle_slot < 0) {
        return;
    }
    using RecycleResult = tinyos::TaskTable::RecycleResult;
    if (g_task_table.recycle_dead_slot(g_pending_recycle_slot) != RecycleResult::Ok) {
        sched_fatal("cannot recycle exited task slot");
    }

    g_pending_recycle_slot = -1;
}

struct trap_frame* sched_on_exit(
    struct trap_frame* frame,
    long status
) {
    return finish_user_task(frame, TASK_EXIT_REQUESTED, status);
}

struct trap_frame* sched_on_user_fault(
    struct trap_frame* frame
) {
    return finish_user_task(frame, TASK_EXIT_FAULT, 0);
}

struct trap_frame* sched_on_sleep(
    struct trap_frame* frame,
    unsigned long ticks
) {
    if (g_task_table.high_water() == 0 ||
        current_task < 0 ||
        frame == nullptr ||
        ticks == 0) {
            return frame;
        }

    g_task_table.at(current_task)->state = TASK_BLOCKED;
    g_task_table.at(current_task)->sleep_ticks = ticks;

    return sched_reschedule(frame);
}


const Sv39PageTable* sched_current_user_root(void) {
    tinyos::Bind* bind = nullptr;
    return current_user_task_metadata(&bind) == nullptr ? nullptr : bind->root();
}

int scheduler_start(void) {
    if (g_task_table.high_water() == 0) {
        return -1;
    }

    if (g_user_reaper_id == tinyos::kNoParentId) {
        for (int i = 0; i < g_task_table.high_water(); ++i) {
            if (g_task_table.at(i)->state != TASK_UNUSED &&
                g_task_table.at(i)->kind == TASK_KIND_USER) {
                return -1;
            }
        }
    }

    int first = -1;

    for (int i = 0; i < g_task_table.high_water(); ++i) {
        if (g_task_table.at(i)->state == TASK_READY) {
            first = i;
            break;
        }
    }

    if (first < 0) {
        return -1;
    }

    task& execution = *g_task_table.at(first);
    execution.state = TASK_RUNNING;
    activate_context(first, execution);
    task_enter(execution.context.frame);

    /*
    *task_enter最后返回执行sret
    *正常情况下永远不会返回
    */
    __builtin_unreachable();
}
