#include "shell.h"

#include "lib/string.h"

ShellParseResult shell_parse_line(char* line, ShellCommand* command) {
    size_t argc = 0;
    size_t pipe_pos = SHELL_TOKEN_CAPACITY;
    size_t redirect_pos = SHELL_TOKEN_CAPACITY;

    while (*line != '\0') {
        if (*line == ' ') {
            ++line;
            continue;
        }
        if (argc == SHELL_TOKEN_CAPACITY) {
            return SHELL_PARSE_INVALID;
        }

        char* token = line;
        while (*line != ' ' && *line != '\0') {
            ++line;
        }
        if (line - token > 63) {
            return SHELL_PARSE_INVALID;
        }
        if (*line == ' ') {
            *line++ = '\0';
        }

        if (string_equal(token, "|")) {
            if (pipe_pos != SHELL_TOKEN_CAPACITY) {
                return SHELL_PARSE_INVALID;
            }
            pipe_pos = argc;
        } else if (string_equal(token, "<")) {
            if (redirect_pos != SHELL_TOKEN_CAPACITY) {
                return SHELL_PARSE_INVALID;
            }
            redirect_pos = argc;
        }
        command->argv[argc++] = token;
    }

    if (argc == 0) {
        return SHELL_PARSE_EMPTY;
    }

    command->builtin = shell_find_builtin(command->argv[0]);
    if (pipe_pos != SHELL_TOKEN_CAPACITY) {
        const size_t right_argc = argc - pipe_pos - 1;
        if (pipe_pos == 0 || right_argc == 0 ||
            pipe_pos > SHELL_ARG_LIMIT || right_argc > SHELL_ARG_LIMIT ||
            redirect_pos != SHELL_TOKEN_CAPACITY ||
            command->builtin != NULL ||
            shell_find_builtin(command->argv[pipe_pos + 1]) != NULL) {
            return SHELL_PARSE_INVALID;
        }
        command->argc = argc;
        command->pipe_pos = pipe_pos;
        return SHELL_PARSE_PIPELINE;
    }

    command->input_path = NULL;
    if (redirect_pos != SHELL_TOKEN_CAPACITY) {
        if (redirect_pos == 0 || redirect_pos + 2 != argc) {
            return SHELL_PARSE_INVALID;
        }
        command->input_path = command->argv[redirect_pos + 1];
        argc = redirect_pos;
    }
    if (argc > SHELL_ARG_LIMIT) {
        return SHELL_PARSE_INVALID;
    }
    command->argc = argc;
    return SHELL_PARSE_COMMAND;
}
