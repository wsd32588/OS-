#ifndef TINYOS_SCHED_H
#define TINYOS_SCHED_H

#include <stdint.h>

#include "task/task_exit_info.h"


typedef struct Sv39PageTable Sv39PageTable;
typedef struct UserAddressSpace UserAddressSpace;
typedef struct TaskExitResult TaskExitResult;

struct trap_frame;

#ifdef __cplusplus
extern "C" {
#endif
int sched_init(const Sv39PageTable* kernel_root);
int task_create(void (*entry)(void));

int scheduler_start(void);
TaskPeekResult task_peek_exit(
    int requested_id,
    TaskExitInfo* result_out,
    int* matched_id_out
);
int task_reap(int pid);

void task_exit(void);

struct trap_frame* sched_on_timer(struct trap_frame* frame);

struct trap_frame* sched_on_yield(struct trap_frame* frame);

struct trap_frame* sched_on_exit(struct trap_frame* frame, long status);

struct trap_frame* sched_on_user_fault(struct trap_frame* frame);

struct trap_frame* sched_on_sleep(struct trap_frame* frame, unsigned long ticks);

int sched_fork_current(struct trap_frame* frame);

int sched_exec_current(struct trap_frame* frame, uint64_t program_id, uintptr_t user_argument);

int sched_exec_path(
    struct trap_frame* frame, uintptr_t path_address,
    uint64_t path_length, uintptr_t user_argument);

int sched_exec_path_args(
    struct trap_frame *frame,
    uintptr_t path_address,uint64_t path_length,
    uintptr_t argv_address, uint64_t argc
);

void sched_recycle_pending_task(void);

int sched_configure_user_reaper(int reaper_pid);

/* Returns the new process PID on success. */
int task_create_user(
    uintptr_t entry,
    uintptr_t user_stack_top,
    UserAddressSpace* space,
    uintptr_t user_argument
);

long sched_open_fd(
    struct trap_frame* frame, uintptr_t path_address, uint64_t path_length, uint64_t flags);
long sched_read_fd(
    struct trap_frame* frame, long fd, uintptr_t destination, uint64_t length);
long sched_file_syscall(struct trap_frame* frame);
long sched_create_thread(
    struct trap_frame* frame, uintptr_t entry, uintptr_t stack_top, uintptr_t argument
);
long sched_waittid(
    struct trap_frame* frame, long tid, uintptr_t result_address);

struct trap_frame* sched_waittid_blocking(
    struct trap_frame* frame, long tid, uintptr_t result_address);
const Sv39PageTable* sched_current_user_root(void);

#ifdef __cplusplus
}

enum ThreadState : int;
struct trap_frame* sched_mutex(struct trap_frame* frame, ThreadState state);
#endif

#endif
