#include "glib/format_decimal.h"
#include "glib/io.h"
#include "matvec.h"
#include "user_api.h"

int main(void) {
    static const int16_t matrix[] = {1, 2, 3, 4, 5, 6};
    static const int16_t vector[] = {2, -1, 3};
    static int64_t result[2];

    if (!matvec_mul_i16((MatvecMatrix){2, 3, matrix}, vector, 3, result, 2)) {
        return 1;
    }

    for (size_t i = 0; i < sizeof(result) / sizeof(result[0]); ++i) {
        char line[21];
        size_t length = user_append_decimal(line, 0, result[i]);
        line[length++] = '\n';
        if (user_write_all(TINYOS_STDOUT_FILENO, line, length) != 0) {
            return 1;
        }
    }
    return 0;
}
