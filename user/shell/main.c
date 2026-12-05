#include "shell.h"

#include "glib/io.h"
#include "runtime/user_api.h"

int main(unsigned long argument) {
    (void)argument;

    static char line[SHELL_LINE_CAPACITY];
    bool skip_lf = false;

    for (;;) {
        if (user_write_text(TINYOS_STDOUT_FILENO, "tinyos> ") != 0) {
            break;
        }
        const ShellReadResult read = shell_read_line(line, &skip_lf);
        if (read == SHELL_READ_ERROR) {
            break;
        }

        ShellCommand command;
        const ShellParseResult parsed = read == SHELL_READ_OK
            ? shell_parse_line(line, &command)
            : SHELL_PARSE_INVALID;
        if (parsed == SHELL_PARSE_INVALID) {
            (void)user_write_text(TINYOS_STDERR_FILENO, "[shell] invalid line\n");
            continue;
        }
        if (parsed == SHELL_PARSE_EMPTY) {
            continue;
        }
        if (parsed == SHELL_PARSE_PIPELINE) {
            shell_run_pipeline(&command);
            continue;
        }

        if (command.builtin == NULL) {
            shell_run_external(&command);
            continue;
        }

        const ShellBuiltinResult result = command.builtin->run(&command);
        if (result == SHELL_EXIT) {
            return 0;
        }
        if (result == SHELL_IO_ERROR) {
            break;
        }
    }

    (void)user_write_text(TINYOS_STDERR_FILENO, "[console] I/O failed\n");
    return 1;
}
