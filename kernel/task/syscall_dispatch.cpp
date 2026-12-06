#include "task/syscall.h"

#include <array>
#include <cstddef>

#include "arch/riscv/trap.h"
#include "drivers/uart.h"
#include "fs/file_syscall.h"
#include "fs/file_syscall.hpp"
#include "mm/user_address_space/user_access.h"
#include "process/process.hpp" // ThreadState enumerators for the mutex handlers.
#include "process/spawn.h"

#include "task/builtin_program.h"
#include "task/private/syscall_context.hpp"
#include "task/private/user_task_wait.hpp"
#include "task/sched.h"
#include "task/task_exit_result.h"
#include "task/timer.h"

namespace {
long syscall_write(uintptr_t source_address, uint64_t length) {
    if (length == 0) {
        return 0;
    }
    if (length > SYSCALL_WRITE_MAX) {
        return -1;
    }

    const Sv39PageTable* root = sched_current_user_root();
    if (root == nullptr) {
        return -1;
    }

    unsigned char buffer[SYSCALL_WRITE_MAX];
    if (user_copy_from(root, buffer, source_address, length) != SV39_OK) {
        return -1;
    }

    for (std::size_t i = 0; i < length; ++i) {
        uart_putchar(buffer[i]);
    }

    return static_cast<long>(length);
}

long syscall_get_time(uintptr_t destination_address) {
    const Sv39PageTable* root = sched_current_user_root();
    if (root == nullptr) {
        return -1;
    }

    const uint64_t ticks = timer_read_time();
    if (user_copy_to(root, destination_address, &ticks, sizeof(ticks)) != SV39_OK) {
        return -1;
    }

    return 0;
}

long syscall_waitpid(long requested_id, uintptr_t result_address) {
    if (requested_id < -1 || requested_id > __INT_MAX__) {
        return -1;
    }

    TaskExitInfo info{};
    int match_id = -1;
    const TaskPeekResult peek = task_peek_exit(static_cast<int>(requested_id), &info, &match_id);
    if (peek == TASK_PEEK_RUNNING) {
        return SYSCALL_ERR_WOULD_BLOCK;
    }
    if (peek != TASK_PEEK_FOUND) {
        return -1;
    }

    TaskExitResult result{};
    if (!tinyos::user_task::encode_exit_result(info, result)) {
        return -1;
    }

    const Sv39PageTable* root = sched_current_user_root();
    if (root == nullptr || user_copy_to(root, result_address, &result, sizeof(result)) != SV39_OK) {
        return -1;
    }

    if (task_reap(match_id) != 0) {
        uart_puts("[reap] commit failed\n");
        for (;;) {
            asm volatile("wfi");
        }
    }

    return match_id;
}

long syscall_reap(long requested_id, uintptr_t result_address) {
    if (requested_id < 0) {
        return -1;
    }

    const long result = syscall_waitpid(requested_id, result_address);
    if (result >= 0) {
        return 1;
    }
    if (result == SYSCALL_ERR_WOULD_BLOCK) {
        return 0;
    }
    return -1;
}

trap_frame* return_result(trap_frame* frame, long result) {
    frame->a0 = static_cast<uint64_t>(result);
    return frame;
}

trap_frame* handle_putchar(trap_frame* frame) {
    uart_putchar(static_cast<char>(frame->a0 & 0xffUL));
    return return_result(frame, 0);
}

trap_frame* handle_yield(trap_frame* frame) {
    frame->a0 = 0;
#if TINYOS_KERNEL_TRACE
    uart_puts("[syscall] yield\n");
#endif
    return sched_on_yield(frame);
}

trap_frame* handle_exit(trap_frame* frame) {
#if TINYOS_KERNEL_TRACE
    uart_puts("[syscall] exit\n");
#endif
    return sched_on_exit(frame, static_cast<long>(frame->a0));
}

trap_frame* handle_sleep(trap_frame* frame) {
    const auto ticks = frame->a0;
    frame->a0 = 0;
#if TINYOS_KERNEL_TRACE
    uart_puts("[syscall] sleep\n");
#endif
    return sched_on_sleep(frame, ticks);
}

trap_frame* handle_write(trap_frame* frame) {
    return return_result(frame, syscall_write(frame->a0, frame->a1));
}

trap_frame* handle_get_time(trap_frame* frame) {
    return return_result(frame, syscall_get_time(frame->a0));
}

trap_frame* handle_reap(trap_frame* frame) {
    return return_result(frame, syscall_reap(static_cast<long>(frame->a0), frame->a1));
}

template <bool ExplicitProgram>
trap_frame* handle_spawn(trap_frame* frame) {
    const uint64_t program_id = ExplicitProgram ? frame->a0 : USER_PROGRAM_DEMO;
    const uintptr_t argument = ExplicitProgram ? frame->a1 : frame->a0;
    return return_result(frame, process_spawn_builtin(program_id, argument));
}

trap_frame* handle_fork(trap_frame* frame) {
    return return_result(frame, sched_fork_current(frame));
}

// Successful exec already installed the new PC and arguments in the frame.
trap_frame* finish_exec(trap_frame* frame, int result) {
    if (result != 0) {
        return return_result(frame, -1);
    }
    return frame;
}

template <auto Operation, typename... Args>
trap_frame* handle_file(trap_frame* frame, Args... args) {
    const auto [files, root] = tinyos::current_file_syscall_resources(frame);
    long result = -1;
    if (root != nullptr) {
        if constexpr (requires { Operation(root, args...); }) {
            result = Operation(root, args...);
        } else if (files != nullptr) {
            if constexpr (requires { Operation(*files, root, args...); }) {
                result = Operation(*files, root, args...);
            } else {
                result = Operation(*files, args...);
            }
        }
    }
    return return_result(frame, result);
}

trap_frame* handle_read_fd(trap_frame* frame) {
    return handle_file<tinyos::fs::syscall_read>(
        frame, static_cast<long>(frame->a0), frame->a1, frame->a2);
}

template <bool ExplicitFlags>
trap_frame* handle_open_fd(trap_frame* frame) {
    const uint64_t flags = ExplicitFlags ? frame->a2 : 0;
    return handle_file<tinyos::fs::syscall_open_file>(frame, frame->a0, frame->a1, flags);
}

trap_frame* handle_close_fd(trap_frame* frame) {
    return handle_file<tinyos::fs::syscall_close>(frame, static_cast<long>(frame->a0));
}

trap_frame* handle_dup2(trap_frame* frame) {
    return handle_file<tinyos::fs::syscall_dup2>(
        frame, static_cast<long>(frame->a0), static_cast<long>(frame->a1));
}

trap_frame* handle_write_fd(trap_frame* frame) {
    return handle_file<tinyos::fs::syscall_write_fd>(
        frame, static_cast<long>(frame->a0), frame->a1, frame->a2);
}

trap_frame* handle_pipe(trap_frame* frame) {
    return handle_file<tinyos::fs::syscall_pipe>(frame, frame->a0);
}

trap_frame* handle_read_disk_dir(trap_frame* frame) {
    return handle_file<tinyos::fs::syscall_read_disk_dir>(frame, frame->a0, frame->a1);
}

template <bool ExplicitProgram>
trap_frame* handle_exec(trap_frame* frame) {
    const uint64_t program_id = ExplicitProgram ? frame->a0 : USER_PROGRAM_DEMO;
    const uintptr_t argument = ExplicitProgram ? frame->a1 : frame->a0;
    return finish_exec(frame, sched_exec_current(frame, program_id, argument));
}

trap_frame* handle_waitpid(trap_frame* frame) {
    return return_result(frame, syscall_waitpid(static_cast<long>(frame->a0), frame->a1));
}

trap_frame* handle_waittid(trap_frame* frame) {
    return return_result(
        frame, sched_waittid(frame, static_cast<long>(frame->a0), frame->a1));
}

trap_frame* handle_waittid_blocking(trap_frame* frame) {
    return sched_waittid_blocking(frame, static_cast<long>(frame->a0), frame->a1);
}

template <ThreadState Operation>
trap_frame* handle_mutex(trap_frame* frame) {
    return sched_mutex(frame, Operation);
}

trap_frame* handle_read_file(trap_frame* frame) {
    return return_result(frame, fs_syscall_read_file(
        sched_current_user_root(), frame->a0, frame->a1, frame->a2, frame->a3, frame->a4));
}

trap_frame* handle_exec_path(trap_frame* frame) {
    return finish_exec(frame, sched_exec_path(frame, frame->a0, frame->a1, frame->a2));
}

trap_frame* handle_exec_path_args(trap_frame* frame) {
    return finish_exec(frame, sched_exec_path_args(frame, frame->a0, frame->a1, frame->a2, frame->a3));
}

trap_frame* handle_create_thread(trap_frame* frame) {
    return return_result(frame, sched_create_thread(
        frame, frame->a0, frame->a1, frame->a2));
}

using SyscallHandler = trap_frame* (*)(trap_frame*);
constexpr auto kHandlers = [] {
    std::array<SyscallHandler, SYSCALL_MUTEX_UNLOCK + 1> handlers{};
    handlers[SYSCALL_PUTCHAR] = handle_putchar;
    handlers[SYSCALL_YIELD] = handle_yield;
    handlers[SYSCALL_EXIT] = handle_exit;
    handlers[SYSCALL_SLEEP] = handle_sleep;
    handlers[SYSCALL_WRITE] = handle_write;
    handlers[SYSCALL_GET_TIME] = handle_get_time;
    handlers[SYSCALL_REAP] = handle_reap;
    handlers[SYSCALL_SPAWN] = handle_spawn<false>;
    handlers[SYSCALL_FORK] = handle_fork;
    handlers[SYSCALL_EXEC] = handle_exec<false>;
    handlers[SYSCALL_WAITPID] = handle_waitpid;
    handlers[SYSCALL_SPAWN_PROGRAM] = handle_spawn<true>;
    handlers[SYSCALL_EXEC_PROGRAM] = handle_exec<true>;
    handlers[SYSCALL_READ_FILE] = handle_read_file;
    handlers[SYSCALL_OPEN] = handle_open_fd<false>;
    handlers[SYSCALL_READ] = handle_read_fd;
    handlers[SYSCALL_CLOSE] = handle_close_fd;
    handlers[SYSCALL_WRITE_FD] = handle_write_fd;
    handlers[SYSCALL_EXEC_PATH] = handle_exec_path;
    handlers[SYSCALL_EXEC_PATH_ARGS] = handle_exec_path_args;
    handlers[SYSCALL_DUP2] = handle_dup2;
    handlers[SYSCALL_OPEN_FLAGS] = handle_open_fd<true>;
    handlers[SYSCALL_READ_DISK_DIR] = handle_read_disk_dir;
    handlers[SYSCALL_PIPE] = handle_pipe;
    handlers[SYSCALL_CREATE_THREAD] = handle_create_thread;
    handlers[SYSCALL_WAITTID] = handle_waittid;
    handlers[SYSCALL_WAITTID_BLOCKING] = handle_waittid_blocking;
    handlers[SYSCALL_MUTEX_LOCK] = handle_mutex<MUTEX_LOCK>;
    handlers[SYSCALL_MUTEX_UNLOCK] = handle_mutex<MUTEX_UNLOCK>;
    return handlers;
}();
} // namespace

extern "C" trap_frame* syscall_handle(trap_frame* frame) {
    if (frame == nullptr) {
        return nullptr;
    }

    // ecall always occupies four bytes, including on cores with the C extension.
    frame->sepc += 4;
    const auto number = frame->a7;
    if (number < kHandlers.size()) {
        if (const SyscallHandler handler = kHandlers[number]; handler != nullptr) {
            return handler(frame);
        }
    }

    return return_result(frame, -1);
}
