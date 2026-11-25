#include "matmul_demo.h"
#include "user_api.h"

#include <stdint.h>

#define MAT_N 4

/*
 * 用户态整数矩阵 demo：
 *   - 行优先连续数组；
 *   - i-k-j 循环；
 *   - 不依赖 printf / malloc / 浮点；
 *   - 通过 user_write_fd 输出。
 */
static const int32_t mat_a[MAT_N * MAT_N] = {
    1,  2,  3,  4,
    5,  6,  7,  8,
    9, 10, 11, 12,
    13, 14, 15, 16,
};

static const int32_t mat_b[MAT_N * MAT_N] = {
    1,  0,  2,  1,
    0,  1,  1,  0,
    2,  0,  1,  1,
    1,  1,  0,  2,
};

static int32_t mat_c[MAT_N * MAT_N];

static void matmul_i32(
    const int32_t* a,
    const int32_t* b,
    int32_t* c,
    size_t n
) {
    for (size_t i = 0; i < n; ++i) {
        for (size_t j = 0; j < n; ++j) {
            c[i * n + j] = 0;
        }

        for (size_t k = 0; k < n; ++k) {
            const int32_t aik = a[i * n + k];
            for (size_t j = 0; j < n; ++j) {
                c[i * n + j] += aik * b[k * n + j];
            }
        }
    }
}

static size_t append_i32(char* buffer, size_t pos, int32_t value) {
    if (value < 0) {
        buffer[pos++] = '-';
    }

    uint32_t magnitude = value < 0
        ? (uint32_t)(-(int64_t)value)
        : (uint32_t)value;

    char digits[10];
    size_t count = 0;
    do {
        digits[count++] = (char)('0' + magnitude % 10U);
        magnitude /= 10U;
    } while (magnitude != 0U);

    while (count != 0U) {
        buffer[pos++] = digits[--count];
    }

    return pos;
}

static int write_text(const char* text) {
    size_t length = 0;
    while (text[length] != '\0') {
        ++length;
    }

    return user_write_fd(TINYOS_STDOUT_FILENO, text, length) == (long)length
        ? 0
        : -1;
}

static int write_matrix(const int32_t* matrix, size_t n) {
    char line[128];

    for (size_t i = 0; i < n; ++i) {
        size_t pos = 0;
        for (size_t j = 0; j < n; ++j) {
            pos = append_i32(line, pos, matrix[i * n + j]);
            line[pos++] = ' ';
        }
        line[pos++] = '\n';

        if (user_write_fd(TINYOS_STDOUT_FILENO, line, pos) != (long)pos) {
            return -1;
        }
    }

    return 0;
}

int matmul_demo_run(void) {
    matmul_i32(mat_a, mat_b, mat_c, MAT_N);

    if (write_text("A * B =\n") != 0) {
        return -1;
    }

    return write_matrix(mat_c, MAT_N);
}
