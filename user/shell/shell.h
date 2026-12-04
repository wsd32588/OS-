#ifndef TINYOS_SHELL_H
#define TINYOS_SHELL_H

#include <stdbool.h>
#include <stddef.h>

// 枚举，为当前各项内容数量做上限
enum {
    SHELL_LINE_CAPACITY = 128,
    SHELL_ARG_LIMIT = 4,
    SHELL_TOKEN_CAPACITY = 2 * SHELL_ARG_LIMIT + 1,
};

// shell 读取的返回结果
typedef enum {
    SHELL_READ_ERROR,
    SHELL_READ_INVALID,
    SHELL_READ_OK,
} ShellReadResult;

// shell 词法分析的返回结果
typedef enum {
    SHELL_PARSE_INVALID,
    SHELL_PARSE_EMPTY,
    SHELL_PARSE_COMMAND,
    SHELL_PARSE_PIPELINE,
} ShellParseResult;


// shell 运行中的返回结果
typedef enum {
    SHELL_CONTINUE,
    SHELL_EXIT,
    SHELL_IO_ERROR,
} ShellBuiltinResult;

typedef struct ShellBuiltin ShellBuiltin;

// argv and input_path borrow the buffer passed to shell_parse_line.
typedef struct {
    const char* argv[SHELL_TOKEN_CAPACITY];
    size_t argc;
    size_t pipe_pos;
    const char* input_path;
    const ShellBuiltin* builtin;
} ShellCommand;

struct ShellBuiltin {
    const char* name;
    ShellBuiltinResult (*run)(const ShellCommand* command);
};

const ShellBuiltin* shell_find_builtin(const char* name);
int shell_write_line(int fd, const char* message);
ShellReadResult shell_read_line(char line[static SHELL_LINE_CAPACITY], bool* skip_lf);
ShellParseResult shell_parse_line(char* line, ShellCommand* command);
void shell_run_external(const ShellCommand* command);
void shell_run_pipeline(const ShellCommand* command);

#endif
