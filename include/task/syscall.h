#ifndef TINYOS_SYSCALL_H
#define TINYOS_SYSCALL_H

#define SYSCALL_ERR_WOULD_BLOCK         (-2)
#define SYSCALL_PUTCHAR                 1
#define SYSCALL_YIELD                   2
#define SYSCALL_EXIT                    3
#define SYSCALL_SLEEP                   4
#define SYSCALL_WRITE                   5
#define SYSCALL_GET_TIME                6
#define SYSCALL_REAP                    7
#define SYSCALL_SPAWN                   8
#define SYSCALL_FORK                    9
#define SYSCALL_EXEC                    10
#define SYSCALL_WAITPID                 11
#define SYSCALL_SPAWN_PROGRAM           12
#define SYSCALL_EXEC_PROGRAM            13
#define SYSCALL_READ_FILE               14
#define SYSCALL_OPEN                    15
#define SYSCALL_READ                    16
#define SYSCALL_CLOSE                   17
#define SYSCALL_WRITE_FD                18
#define SYSCALL_EXEC_PATH               19
#define SYSCALL_EXEC_PATH_ARGS          20
#define SYSCALL_DUP2                    21
#define SYSCALL_OPEN_FLAGS              22
#define SYSCALL_READ_DISK_DIR           23
#define SYSCALL_PIPE                    24
#define SYSCALL_CREATE_THREAD           25
#define SYSCALL_WAITTID                 26
#define SYSCALL_WAITTID_BLOCKING        27
#define SYSCALL_DISK_DIR_NAME_BYTES     28
#define SYSCALL_MUTEX_LOCK              29
#define SYSCALL_MUTEX_UNLOCK            30
#define SYSCALL_WRITE_MAX               256
#define SYSCALL_READ_MAX                256
#define SYSCALL_READ_FILE_MAX           SYSCALL_READ_MAX

#ifndef __ASSEMBLER__
struct trap_frame;

#ifdef __cplusplus
extern "C" {
#endif

struct trap_frame* syscall_handle(
    struct trap_frame *frame
);

#ifdef __cplusplus
}
#endif

#endif /* __ASSEMBLER__ */

#endif /* TINYOS_SYSCALL_H */
