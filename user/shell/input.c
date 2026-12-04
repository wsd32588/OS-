#include "shell.h"

#include "runtime/user_api.h"

/* 把以 NUL 结尾的固定消息写到 fd。
 * 长度受 SYSCALL_WRITE_MAX 限制；返回 0 表示整段写成功，-1 表示长度非法或短写。 */
int shell_write_line(int fd, const char* message) {
    if (message == NULL) {
        return -1;
    }

    size_t length = 0;
    while (message[length] != '\0') {
        if (length == SYSCALL_WRITE_MAX) {
            return -1;
        }
        ++length;
    }

    const long written = user_write_fd(fd, message, length);
    return written == (long)length ? 0 : -1;
}

ShellReadResult shell_read_line(char line[static SHELL_LINE_CAPACITY], bool* skip_lf) {
    size_t length = 0;
    bool discard_line = false;

    for (;;) {
        char byte;
        const long count = user_read(TINYOS_STDIN_FILENO, &byte, 1);
        if (count == SYSCALL_ERR_WOULD_BLOCK) {
            if (user_yield() != 0) {
                return SHELL_READ_ERROR;
            }
            continue;
        }
        if (count != 1) {
            return SHELL_READ_ERROR;
        }

        // A CR finishes the current line. Consume an optional LF on the next read.
        if (*skip_lf) {
            *skip_lf = false;
            if (byte == '\n') {
                continue;
            }
        }
        if (byte == '\r' || byte == '\n') {
            *skip_lf = byte == '\r';
            if (user_write_fd(TINYOS_STDOUT_FILENO, "\n", 1) != 1) {
                return SHELL_READ_ERROR;
            }
            line[length] = '\0';
            return discard_line ? SHELL_READ_INVALID : SHELL_READ_OK;
        }

        // Finish consuming rejected lines before allowing a new command.
        if (discard_line) {
            continue;
        }
        if (byte < 0x20 || byte > 0x7e || length >= SHELL_LINE_CAPACITY - 1) {
            discard_line = true;
            continue;
        }

        line[length++] = byte;
        if (user_write_fd(TINYOS_STDOUT_FILENO, &byte, 1) != 1) {
            return SHELL_READ_ERROR;
        }
    }
}
