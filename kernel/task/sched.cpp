#include "task/sched.h"

#include <stdint.h>

#include "arch/riscv/task_context.h"
#include "arch/riscv/trap.h"
#include "arch/riscv/vm_arch.h"
#include "drivers/uart.h"
#include "task/private/task_table.hpp"
#include "task/private/user_task.hpp"
#include "task/task_exit_result.h"
#include "task/syscall.h"
#include "mm/user_access.h"
#include "fs/file_syscall.hpp"


namespace {
constinit tinyos::TaskTable g_task_table{};
}
#define SSTATUS_SPIE (1UL << 5)
#define SSTATUS_SPP (1UL << 8)

#define IDLE_TASK_ID (-1)

static const Sv39PageTable* g_kernel_root;
static int g_user_reaper_id = tinyos::kNoParentId;

static int current_task;
static struct task idle_task;

static struct task* current_user_task_metadata(void);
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

// 调用前，关联的 Process 已完成安全重置。


static void change_page(const struct task* task) {
    const Sv39PageTable* root = g_kernel_root;

    if (task->kind == TASK_KIND_USER) {
        if (task->proc == nullptr) {
            sched_fatal("user task has no process");
        }

        root = task->proc->root();
        if (root == nullptr) {
            sched_fatal("user task has no root");
        }
    }

    if (sv39_activate(root) != SV39_OK) {
        sched_fatal("activate page table failed");
    }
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

    const struct task* parent = current_user_task_metadata();
    const int reaper_slot =
        tinyos::user_task::find_reaper(g_task_table, g_user_reaper_id);

    if (parent == nullptr || reaper_slot < 0) {
        return -1;
    }

    parent_id_out = parent->proc->pid();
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
        current_task = next;
        g_task_table.at(next)->state = TASK_RUNNING;
        change_page(g_task_table.at(next));
        return g_task_table.at(next)->context.frame;
    }

    /*
     *切换到下一个任务
    *返回值是下一个任务的TrapFrame
    *trap_entry操作会:
    *sp = 返回值(returned_value)
    *restore registers
    *sret
    */
    change_page(&idle_task);

    current_task = IDLE_TASK_ID;
    return idle_task.context.frame;
}

static struct task* current_user_task_metadata(void) {
    if (g_task_table.high_water() <= 0 || g_task_table.high_water() > tinyos::TaskTable::kCapacity ||
        current_task < 0 || current_task >= g_task_table.high_water()) {
        return nullptr;
    }

    struct task* current = g_task_table.at(current_task);
    if (current->state != TASK_RUNNING ||
        current->kind != TASK_KIND_USER ||
        current->task_id < 0 ||
        current->proc == nullptr ||
        current->proc->root() == nullptr) {
        return nullptr;
    }

    return current;
}

static struct task* current_user_task_for_collection(void) {
    struct task* current = current_user_task_metadata();
    if (current == nullptr) {
        return nullptr;
    }

    if (!supervisor_interrupts_disabled()) {
        return nullptr;
    }

    return current;
}

TaskPeekResult task_peek_exit(
    int requested_id,
    TaskExitInfo* result_out,
    int* matched_id_out
) {
    if (requested_id < -1 ||
        result_out == nullptr || matched_id_out == nullptr) {
        return TASK_PEEK_INVALID;
    }

    const struct task* parent = current_user_task_for_collection();
    if (parent == nullptr) {
        return TASK_PEEK_INVALID;
    }

    return tinyos::user_task::peek_exit(
        g_task_table, *parent, requested_id, *result_out, *matched_id_out);
}


int task_reap(int pid) {
    if (pid < 0) {
        return -1;
    }

    const struct task* parent = current_user_task_for_collection();
    if (parent == nullptr) {
        return -1;
    }

    tinyos::Process* process = tinyos::user_task::find_exited_child(g_task_table, *parent, pid);
    if (process == nullptr) {
        return -1;
    }
    if (process->reset() != 0) {
        sched_fatal("exited process still owns resources");
    }
    return 0;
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

static struct task* current_user_task(struct trap_frame* frame) {
    if (frame == nullptr ||
        (frame->sstatus & SSTATUS_SPP) != 0) {
        return nullptr;
    }

    return current_user_task_metadata();
}

static struct task* current_user_task_for_syscall(struct trap_frame* frame) {
    if (!supervisor_interrupts_disabled()) {
        return nullptr;
    }

    return current_user_task(frame);
}

long sched_open_fd(
    struct trap_frame* frame,
    uintptr_t path_address,
    uint64_t path_length,
    uint64_t flags
) {
    task* current = current_user_task_for_syscall(frame);
    if (current == nullptr) {
        return -1;
    }

    return tinyos::fs::syscall_open_file(*current->proc, path_address, path_length, flags);
}

long sched_read_fd(
    struct trap_frame* frame,
    long fd,
    uintptr_t destination,
    uint64_t length
) {
    task* current = current_user_task_for_syscall(frame);
    if (current == nullptr) {
        return -1;
    }

    return tinyos::fs::syscall_read(*current->proc, fd, destination, length);
}

int sched_fork_current(trap_frame* frame) {
    task* parent = current_user_task_for_syscall(frame);
    if (parent == nullptr) {
        return -1;
    }

    return tinyos::user_task::fork(
        g_task_table, *parent, *frame);
}

int sched_exec_current(
    struct trap_frame* frame,
    uint64_t program_id,
    uintptr_t user_argument
) {
    task* current = current_user_task_for_syscall(frame);
    if (current == nullptr ||
        g_task_table.has_other_live_task(*current)) {
        return -1;
    }

    return tinyos::user_task::exec(*current,
        *frame, g_kernel_root, program_id, user_argument);
}

int sched_exec_path(
    struct trap_frame* frame, uintptr_t path_address,
    uint64_t path_length, uintptr_t user_argument
) {
    task* current = current_user_task_for_syscall(frame);
    if (current == nullptr ||
        g_task_table.has_other_live_task(*current)) {
        return -1;
    }
    return tinyos::user_task::exec_path(
        *current,
        *frame, g_kernel_root,
        path_address, path_length, user_argument);
}

int sched_exec_path_args(
    struct trap_frame *frame,
    uintptr_t path_address,uint64_t path_length,
    uintptr_t argv_address, uint64_t argc
) {
    task* current = current_user_task_for_syscall(frame);
    if (current == nullptr ||
        g_task_table.has_other_live_task(*current)) {
        return -1;
    }
    return tinyos::user_task::exec_path_args(
        *current, *frame, g_kernel_root,
        path_address, path_length, argv_address, argc);
}

int sched_configure_user_reaper(int reaper_pid) {

    if (g_user_reaper_id != tinyos::kNoParentId ||
        !is_boot_task_context()) {
        return -1;
    }

    for (int i = 0; i < g_task_table.high_water(); ++i) {
        const struct task& target = *g_task_table.at(i);
        if (target.state == TASK_UNUSED ||
            target.kind != TASK_KIND_USER) {
            continue;
        }

        if (target.proc == nullptr ||
            target.proc->parent_id() != tinyos::kNoParentId) {
            return -1;
        }
    }

    const int slot_index = g_task_table.find_slot_by_pid(reaper_pid);
    if (slot_index < 0) {
        return -1;
    }

    struct task* reaper = g_task_table.at(slot_index);

    if (reaper->kind != TASK_KIND_USER ||
        reaper->proc == nullptr ||
        reaper->proc->root() == nullptr) {
        return -1;
    }

    for (int i = 0; i < tinyos::TaskTable::kCapacity; ++i) {
        if (g_task_table.at(i)->state != TASK_UNUSED &&
            g_task_table.at(i)->state != TASK_READY) {
            return -1;
        }
    }
    for (int i = 0; i < g_task_table.high_water(); ++i) {
        struct task& target = *g_task_table.at(i);

        if (target.state == TASK_UNUSED ||
            target.kind != TASK_KIND_USER) {
                continue;
        }

        target.proc->set_parent_id(
            target.proc->pid() == reaper_pid
            ? tinyos::kNoParentId
            : reaper_pid);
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
    struct task* current = current_user_task_for_syscall(frame);
    if (current == nullptr) {
        return -1;
    }

    return tinyos::user_task::create_thread(
        g_task_table, *current->proc, entry, stack_top, argument);
}

long sched_waittid(trap_frame* frame, long tid, uintptr_t result_address) {
    task* current = current_user_task_for_syscall(frame);
    if (current == nullptr || tid < 0 || tid > __INT_MAX__ ||
        tid == current->task_id) {
        return -1;
    }

    auto* record = current->proc->thread_exit_record(static_cast<int>(tid));
    if (record == nullptr) {
        return -1;
    }

    TaskExitResult result{};
    switch (record->info.reason) {
    case TASK_EXIT_NONE:
        return SYSCALL_ERR_WOULD_BLOCK;
    case TASK_EXIT_REQUESTED:
        result.reason = TASK_RESULT_REQUESTED;
        result.status = record->info.status;
        break;
    case TASK_EXIT_FAULT:
        result.reason = TASK_RESULT_FAULT;
        result.fault_scause = record->info.fault_scause;
        break;
    default:
        return -1;
    }

    if (user_copy_to(current->proc->root(), result_address,
                     &result, sizeof(result)) != SV39_OK) {
        return -1;
    }

    *record = {};
    return tid;
}

trap_frame* sched_waittid_blocking(
    trap_frame* frame, long tid, uintptr_t result_address
) {
    if (frame == nullptr) {
        return nullptr;
    }

    const long result = sched_waittid(frame, tid, result_address);
    if (result != SYSCALL_ERR_WOULD_BLOCK) {
        frame->a0 = static_cast<unsigned long>(result);
        return frame;
    }

    // 返回 -2 表示调用者已校验，且目标仍活着。
    task* current = current_user_task_for_syscall(frame);
    current->waiting_tid = static_cast<int>(tid);
    current->state = TASK_BLOCKED;

    frame->sepc -= 4;
    return sched_reschedule(frame);
}

static void wake_mutex_waiters(const tinyos::Process& process) {
    for (int i = 0; i < g_task_table.high_water(); ++i) {
        task* waiter = g_task_table.at(i);
        if (waiter->state == TASK_BLOCKED && waiter->proc == &process &&
            waiter->waiting_for_mutex) {
            waiter->waiting_for_mutex = false;
            waiter->state = TASK_READY;
        }
    }
}

static struct trap_frame* finish_user_task(
    struct trap_frame* frame,
    TaskExitReason reason,
    long status
) {
    task* exiting = current_user_task_for_syscall(frame);
    if (exiting == nullptr) {
        return frame;
    }
    const int exited_slot = current_task;
    tinyos::user_task::finish(
        g_task_table, *exiting, *frame, g_kernel_root,
        g_user_reaper_id, reason, status);

    if (exiting->proc->abandon_mutex(exiting->task_id)) {
       wake_mutex_waiters(*exiting->proc);
    }

    for (int i = 0; i < g_task_table.high_water(); ++i) {
        task* waiter = g_task_table.at(i);
        if (waiter->state == TASK_BLOCKED &&
            waiter->proc == exiting->proc &&
            waiter->waiting_tid == exiting->task_id) {
            waiter->waiting_tid = -1;
            waiter->state = TASK_READY;
        }
    }
    struct trap_frame* next_frame = sched_reschedule(frame);
    g_pending_recycle_slot = exited_slot;
    return next_frame;
}

trap_frame* sched_mutex(trap_frame* frame, ThreadState state) {
    if (frame == nullptr) {
        return nullptr;
    }

    task* current = current_user_task_for_syscall(frame);
    if (current == nullptr) {
        frame->a0 = static_cast<unsigned long>(-1);
        return frame;
    }

    const int result = current->proc->mutex(current->task_id, state);
    if (state == MUTEX_LOCK && result == SYSCALL_ERR_WOULD_BLOCK) {
        current->waiting_for_mutex = true;
        current->state = TASK_BLOCKED;
        frame->sepc -= 4;
        return sched_reschedule(frame);
    }

    if (state == MUTEX_UNLOCK && result == 0) {
        wake_mutex_waiters(*current->proc);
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
    const struct task* current = current_user_task_metadata();
    return current == nullptr ? nullptr : current->proc->root();
}

long sched_file_syscall(struct trap_frame* frame) {
    task* current = current_user_task_for_syscall(frame);
    if (current == nullptr) {
        return -1;
    }

    return tinyos::fs::dispatch_file_syscall(*current->proc, *frame);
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

    current_task = first;
    g_task_table.at(first)->state = TASK_RUNNING;

    change_page(g_task_table.at(current_task));
    task_enter(g_task_table.at(first)->context.frame);

    /*
    *task_enter最后返回执行sret
    *正常情况下永远不会返回
    */
    __builtin_unreachable();
}
