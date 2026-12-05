#ifndef TINYOS_TASK_PRIVATE_SYSCALL_CONTEXT_HPP
#define TINYOS_TASK_PRIVATE_SYSCALL_CONTEXT_HPP

struct trap_frame;

namespace tinyos {
class Process;

// Borrow the process for a synchronous user syscall. Returns nullptr for an
// invalid caller. The borrow ends before rescheduling or returning from the trap.
Process* current_user_process_for_syscall(trap_frame* frame) noexcept;
}

#endif
