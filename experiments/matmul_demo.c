#include <stdint.h>
#include <stdio.h>

#define MAT_N 4

/*
 * 行优先存储：C[i][j] 位于 data[i * MAT_N + j]。
 *
 * 这里用 i-k-j 循环顺序，而不是最直观的 i-j-k：
 *   - B 的第 k 行和 C 的第 i 行都是连续访问；
 *   - 内层 j 循环很容易被编译器向量化；
 *   - 对行优先矩阵更 cache 友好。
 */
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

static void mat_print(const char* name, const int32_t* data, size_t n) {
    printf("%s =\n", name);
    for (size_t i = 0; i < n; ++i) {
        for (size_t j = 0; j < n; ++j) {
            printf("%6d", (int)data[i * n + j]);
        }
        putchar('\n');
    }
    putchar('\n');
}

int main(void) {
    static const int32_t a[MAT_N * MAT_N] = {
        1,  2,  3,  4,
        5,  6,  7,  8,
        9, 10, 11, 12,
        13, 14, 15, 16,
    };
    static const int32_t b[MAT_N * MAT_N] = {
        1,  0,  2,  1,
        0,  1,  1,  0,
        2,  0,  1,  1,
        1,  1,  0,  2,
    };
    static int32_t c[MAT_N * MAT_N] = {0};

    mat_print("A", a, MAT_N);
    mat_print("B", b, MAT_N);
    matmul_i32(a, b, c, MAT_N);
    mat_print("A * B", c, MAT_N);

    return 0;
}
