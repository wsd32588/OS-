#include "user_api.h"
#include "glib/io.h"
#include "matmul_demo.h"
#include "lib/string.h"

static char message[] = "Hello from TinyOS worker.\n";
static char msg[] = "[worker] arg: ";

int main(unsigned long argument, size_t argc, const char* const* argv) {
    (void)argument;

    if (argc == 2 && string_equal(argv[1], "--matmul")) {
        return matmul_demo_run() == 0 ? 0 : 1;
    }

    if (argc == 2 && string_equal(argv[1], "--stdin")) {
        unsigned char buffer[16];

        for (;;) {
            const long count = user_read_retry(TINYOS_STDIN_FILENO, buffer, sizeof(buffer));
            if (count == 0) {
                return 0;
            }
            if (count < 0) {
                return 1;
            }
            if (user_write_all(TINYOS_STDOUT_FILENO, buffer, (size_t)count) != 0) {
                return 1;
            }
        }
    }

    if (user_write_all(TINYOS_STDOUT_FILENO, message, sizeof(message) - 1) != 0) {
        return 1;
    }

    for (size_t i = 1; i < argc; ++i) {
        if (user_write_all(TINYOS_STDOUT_FILENO, msg, sizeof(msg) - 1) != 0 ||
            user_write_text(TINYOS_STDOUT_FILENO, argv[i]) != 0 ||
            user_write_all(TINYOS_STDOUT_FILENO, "\n", 1) != 0) {
            return 1;
        }
    }

    return 0;
}
