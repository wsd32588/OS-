#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "glib/format_decimal.h"
#include "matvec/matvec.h"

static void require(bool success, const char* message) {
    if (!success) {
        fprintf(stderr, "FAIL: %s\n", message);
        exit(EXIT_FAILURE);
    }
}

static void test_matvec_sample(void) {
    const int16_t matrix[] = {1, 2, 3, 4, 5, 6};
    const int16_t vector[] = {2, -1, 3};
    const MatvecMatrix view = {2, 3, matrix};
    int64_t result[] = {0, 0, -17};

    require(matvec_mul_i16(view, vector, 3, result, 3), "valid MathLab sample");
    require(result[0] == 9 && result[1] == 21 && result[2] == -17, "result and untouched tail");
    require(!matvec_mul_i16(view, vector, 2, result, 3), "reject mismatched vector length");
    require(!matvec_mul_i16(view, vector, 3, result, 1), "reject short output");
    require(!matvec_mul_i16((MatvecMatrix){SIZE_MAX, 3, matrix}, vector, 3, result, SIZE_MAX),
            "reject overflowing dimensions before accessing buffers");
    require(result[0] == 9 && result[1] == 21 && result[2] == -17, "failures preserve output");
}

static void test_matvec_against_scalar(void) {
    const size_t widths[] = {1, 2, 3, 4, 5, 7, 8, 9, 31, 32, 33};
    int16_t matrix[3 * 33];
    int16_t vector[33];
    int64_t result[3];

    for (size_t shape = 0; shape < sizeof(widths) / sizeof(widths[0]); ++shape) {
        const size_t cols = widths[shape];
        for (size_t i = 0; i < 3 * cols; ++i) {
            matrix[i] = (int16_t)((int)(i % 11) - 5);
        }
        for (size_t j = 0; j < cols; ++j) {
            vector[j] = (int16_t)((int)(j % 7) - 3);
        }
        require(matvec_mul_i16((MatvecMatrix){3, cols, matrix}, vector, cols, result, 3),
                "multiply a rectangular matrix");
        for (size_t i = 0; i < 3; ++i) {
            int64_t expected = 0;
            for (size_t j = 0; j < cols; ++j) {
                expected += (int64_t)matrix[i * cols + j] * vector[j];
            }
            require(result[i] == expected, "match scalar reference, including the remainder");
        }
    }

    const int16_t minimum[] = {INT16_MIN, INT16_MIN, INT16_MIN, INT16_MIN, INT16_MIN};
    require(matvec_mul_i16((MatvecMatrix){1, 5, minimum}, minimum, 5, result, 3),
            "accumulate the largest products");
    require(result[0] == (INT64_C(5) << 30), "64-bit accumulation");
}

static void test_decimal_minimum(void) {
    char output[21] = {0};
    const char expected[] = "-9223372036854775808";
    size_t length = user_append_decimal(output, 0, INT64_MIN);
    require(length == sizeof(expected) - 1 && memcmp(output, expected, sizeof(expected)) == 0,
            "format the minimum signed value without overflow");
}

int main(void) {
    test_matvec_sample();
    test_matvec_against_scalar();
    test_decimal_minimum();
    return EXIT_SUCCESS;
}
