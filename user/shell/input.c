#include "shell.h"

#include "glib/io.h"
#include "runtime/user_api.h"

ShellReadResult shell_read_line(char line[static SHELL_LINE_CAPACITY], bool* skip_lf) {
    size_t length = 0;
    bool discard_line = false;

    for (;;) {
        char byte;
        const long count = user_read_retry(TINYOS_STDIN_FILENO, &byte, 1);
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
            if (user_write_all(TINYOS_STDOUT_FILENO, "\n", 1) != 0) {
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
        if (user_write_all(TINYOS_STDOUT_FILENO, &byte, 1) != 0) {
            return SHELL_READ_ERROR;
        }
    }
}
