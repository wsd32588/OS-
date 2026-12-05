#include "shell.h"

#include "glib/io.h"
#include "lib/string.h"
#include "runtime/user_api.h"

static ShellBuiltinResult report_error(const char* message) {
    return user_write_text(TINYOS_STDERR_FILENO, message) == 0 ? SHELL_CONTINUE : SHELL_IO_ERROR;
}

static ShellBuiltinResult exit_shell(const ShellCommand* command) {
    if (command->argc != 1 || command->input_path != NULL) {
        return report_error("[shell] invalid line\n");
    }
    return user_write_text(TINYOS_STDOUT_FILENO, "[shell] bye\n") == 0
        ? SHELL_EXIT : SHELL_IO_ERROR;
}

static ShellBuiltinResult list_disk(const ShellCommand* command) {
    if (command->argc != 2 || command->input_path != NULL ||
        !string_equal(command->argv[1], "/disk")) {
        return report_error("[shell] usage: ls /disk\n");
    }

    char name[SYSCALL_DISK_DIR_NAME_BYTES];
    for (uint64_t index = 0; ; ++index) {
        const long result = user_read_disk_dir(index, name);
        if (result == 0) {
            return SHELL_CONTINUE;
        }
        if (result != 1) {
            return report_error("[shell] readdir failed\n");
        }
        if (user_write_text(TINYOS_STDOUT_FILENO, name) != 0 ||
            user_write_all(TINYOS_STDOUT_FILENO, "\n", 1) != 0) {
            return SHELL_IO_ERROR;
        }
    }
}

static const ShellBuiltin builtins[] = {
    {"exit", exit_shell},
    {"ls", list_disk},
};

const ShellBuiltin* shell_find_builtin(const char* name) {
    for (size_t i = 0; i < sizeof(builtins) / sizeof(builtins[0]); ++i) {
        if (string_equal(name, builtins[i].name)) {
            return &builtins[i];
        }
    }
    return NULL;
}
