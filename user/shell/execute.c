#include "shell.h"

#include "glib/format_decimal.h"
#include "glib/io.h"
#include "lib/string.h"
#include "runtime/user_api.h"

typedef struct {
    long pid;
    const char* name;
    const char* stage;
} ForegroundChild;

static size_t append_text(char* line, size_t used, const char* text) {
    const size_t length = strlen(text);
    memcpy(line + used, text, length);
    return used + length;
}

static void report_child(
    const ForegroundChild* child, const char* message, const int64_t* detail
) {
    // At most one input token, plus the fixed labels and two signed 64-bit values.
    char line[SHELL_LINE_CAPACITY + 80];
    size_t used = append_text(line, 0, "[shell] ");
    used = append_text(line, used, child->stage);
    used = append_text(line, used, child->name);
    if (child->pid > 0) {
        used = append_text(line, used, " pid=");
        used = user_append_decimal(line, used, child->pid);
    }
    used = append_text(line, used, message);
    if (detail != NULL) {
        used = user_append_decimal(line, used, *detail);
    }
    line[used++] = '\n';
    (void)user_write_all(TINYOS_STDERR_FILENO, line, used);
}

static int wait_for_child(const ForegroundChild* child) {
    TaskExitResult result = {0};
    for (;;) {
        const long rc = user_waitpid(child->pid, &result);
        if (rc == child->pid) {
            if (result.reason == TASK_RESULT_FAULT) {
                const int64_t cause = (int64_t)result.fault_scause;
                report_child(child, ": user fault scause=", &cause);
            } else if (result.status != 0) {
                report_child(child, ": exit status ", &result.status);
            }
            return 0;
        }
        if (rc != SYSCALL_ERR_WOULD_BLOCK || user_yield() != 0) {
            report_child(child, ": wait failed", NULL);
            return -1;
        }
    }
}

static _Noreturn void child_fail(const ForegroundChild* child, const char* message, int status) {
    report_child(child, message, NULL);
    user_exit(status);
}

static _Noreturn void exec_command(
    const ForegroundChild* child, const char* const* argv, size_t argc
) {
    (void)user_exec_path_args(argv[0], strlen(argv[0]), argv, argc);
    child_fail(child, ": exec failed", 127);
}

static _Noreturn void exec_pipe_end(
    const ForegroundChild* child, const int ends[2], int source_fd, int target_fd,
    const char* const* argv, size_t argc
) {
    if (user_dup2(source_fd, target_fd) < 0) {
        child_fail(child, ": pipe dup2 failed", 126);
    }
    for (size_t i = 0; i < 2; ++i) {
        if (ends[i] != target_fd) {
            (void)user_close(ends[i]);
        }
    }
    exec_command(child, argv, argc);
}

void shell_run_pipeline(const ShellCommand* command) {
    const size_t left_argc = command->pipe_pos;
    const size_t right_argc = command->argc - left_argc - 1;
    const char* const* left_argv = command->argv;
    const char* const* right_argv = command->argv + left_argc + 1;

    int ends[2];
    if (user_pipe(ends) < 0) {
        (void)user_write_text(TINYOS_STDERR_FILENO, "[shell] pipe failed\n");
        return;
    }

    const ForegroundChild left = {user_fork(), left_argv[0], "left "};
    if (left.pid == 0) {
        exec_pipe_end(&left, ends, ends[1], TINYOS_STDOUT_FILENO, left_argv, left_argc);
    }
    if (left.pid < 0) {
        (void)user_close(ends[0]);
        (void)user_close(ends[1]);
        report_child(&left, ": fork failed", NULL);
        return;
    }

    const ForegroundChild right = {user_fork(), right_argv[0], "right "};
    if (right.pid == 0) {
        exec_pipe_end(&right, ends, ends[0], TINYOS_STDIN_FILENO, right_argv, right_argc);
    }

    // 父进程先释放两端；右孩子创建失败时，左孩子也能观察到读端关闭。
    (void)user_close(ends[0]);
    (void)user_close(ends[1]);
    if (right.pid < 0) {
        report_child(&right, ": fork failed", NULL);
    }
    (void)wait_for_child(&left);
    if (right.pid >= 0) {
        (void)wait_for_child(&right);
    }
}

void shell_run_external(const ShellCommand* command) {
    const ForegroundChild child = {user_fork(), command->argv[0], ""};
    if (child.pid < 0) {
        report_child(&child, ": fork failed", NULL);
        return;
    }

    if (child.pid == 0) {
        if (command->input_path != NULL) {
            const long fd = user_open(command->input_path, strlen(command->input_path));
            if (fd < 0) {
                child_fail(&child, ": stdin open failed", 126);
            }
            if (user_dup2(fd, TINYOS_STDIN_FILENO) < 0) {
                child_fail(&child, ": stdin dup2 failed", 126);
            }
            if (fd != TINYOS_STDIN_FILENO && user_close(fd) != 0) {
                child_fail(&child, ": stdin close failed", 126);
            }
        }
        exec_command(&child, command->argv, command->argc);
    }

    if (wait_for_child(&child) < 0) {
        // The shell is the reaper and cannot exit while a child may still exist.
        for (;;) {
            (void)user_yield();
        }
    }
}
