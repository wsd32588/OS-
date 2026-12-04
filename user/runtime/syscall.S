#include "task/syscall.h"
.section .text, "ax", @progbits
.option norelax

.global user_write
user_write:
    li a7, SYSCALL_WRITE
    ecall
    ret

# TODO: user_putchar, user_yield, user_sleep follow the same ABI.
.global user_putchar
user_putchar:
    li a7, SYSCALL_PUTCHAR
    ecall
    ret

.global user_yield
user_yield:
    li a7, SYSCALL_YIELD
    ecall
    ret

.global user_sleep
user_sleep:
    li a7, SYSCALL_SLEEP
    ecall
    ret

.global user_exit
user_exit:
    li a7, SYSCALL_EXIT
    ecall
1:
    j 1b

.global user_get_time
user_get_time:
    li a7, SYSCALL_GET_TIME
    ecall
    ret

.global user_reap
user_reap:
    li a7, SYSCALL_REAP
    ecall
    ret

.global user_spawn
user_spawn:
    li a7, SYSCALL_SPAWN
    ecall
    ret

.global user_fork
user_fork:
    li a7, SYSCALL_FORK
    ecall
    ret

.global user_exec
user_exec:
    li a7, SYSCALL_EXEC
    ecall
    ret

.global user_waitpid
user_waitpid:
    li a7, SYSCALL_WAITPID
    ecall
    ret

.global user_spawn_program
user_spawn_program:
    li a7, SYSCALL_SPAWN_PROGRAM
    ecall
    ret

.global user_exec_program
user_exec_program:
    li a7, SYSCALL_EXEC_PROGRAM
    ecall
    ret

.global user_read_file
user_read_file:
    li a7, SYSCALL_READ_FILE
    ecall
    ret

.global user_open
user_open:
    li a7, SYSCALL_OPEN
    ecall
    ret

.global user_read
user_read:
    li a7, SYSCALL_READ
    ecall
    ret

.global user_close
user_close:
    li a7, SYSCALL_CLOSE
    ecall
    ret

.global user_write_fd
user_write_fd:
    li a7, SYSCALL_WRITE_FD
    ecall
    ret

.global user_exec_path
user_exec_path:
    li a7, SYSCALL_EXEC_PATH
    ecall
    ret

.global user_exec_path_args
user_exec_path_args:
    li a7, SYSCALL_EXEC_PATH_ARGS
    ecall
    ret

.global user_dup2
user_dup2:
    li a7, SYSCALL_DUP2
    ecall
    ret

.global user_open_flags
user_open_flags:
    li a7, SYSCALL_OPEN_FLAGS
    ecall
    ret

.global user_read_disk_dir
user_read_disk_dir:
    li a7, SYSCALL_READ_DISK_DIR
    ecall
    ret

.global user_pipe
user_pipe:
    li a7, SYSCALL_PIPE
    ecall
    ret

.global user_create_thread
user_create_thread:
    li a7, SYSCALL_CREATE_THREAD
    ecall
    ret

.global user_waittid
user_waittid:
    li a7, SYSCALL_WAITTID
    ecall
    ret

.global user_waittid_blocking
user_waittid_blocking:
    li a7, SYSCALL_WAITTID_BLOCKING
    ecall
    ret

.global user_mutex_lock
user_mutex_lock:
    li a7, SYSCALL_MUTEX_LOCK
    ecall
    ret

.global user_mutex_unlock
user_mutex_unlock:
    li a7, SYSCALL_MUTEX_UNLOCK
    ecall
    ret
.section .note.GNU-stack, "", @progbits
