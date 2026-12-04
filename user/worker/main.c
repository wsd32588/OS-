#include "user_api.h"
#include "matmul_demo.h"
#include "lib/string.h"

static char message[] = "Hello from TinyOS worker.\n";
static char msg[] = "[worker] arg: ";

static int write_all(const void* source, size_t length) {
    const unsigned char* bytes = source;
    size_t sent = 0;
    while (sent < length) {
        const long written = user_write_fd(TINYOS_STDOUT_FILENO, bytes + sent, length - sent);
        if (written == SYSCALL_ERR_WOULD_BLOCK) {
            if (user_yield() != 0) {
                return -1;
            }
            continue;
        }
        if (written <= 0 || (size_t)written > length - sent) {
            return -1;
        }
        sent += (size_t)written;
    }
    return 0;
}

int main(unsigned long argument, size_t argc, const char* const* argv) {
    (void)argument;

    if (argc == 2 && string_equal(argv[1], "--matmul")) {
        return matmul_demo_run() == 0 ? 0 : 1;
    }

    if (argc == 2 && string_equal(argv[1], "--stdin")) {
        unsigned char buffer[16];

        for (;;) {
            const long count = user_read(TINYOS_STDIN_FILENO, buffer, sizeof(buffer));
            if (count == SYSCALL_ERR_WOULD_BLOCK) {
                if (user_yield() != 0) {
                    return 1;
                }
                continue;
            }
            if (count == 0) {
                return 0;
            }
            if (count < 0) {
                return 1;
            }
            if (write_all(buffer, (size_t)count) != 0) {
                return 1;
            }
        }
    }

    if (write_all(message, sizeof(message) - 1) != 0) {
        return 1;
    }

    for (size_t i = 1; i < argc; ++i) {
        if (write_all(msg, sizeof(msg) - 1) != 0 ||
            write_all(argv[i], strlen(argv[i])) != 0 ||
            write_all("\n", 1) != 0) {
            return 1;
        }
    }

    return 0;
}
