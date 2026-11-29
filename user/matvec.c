#include "matvec.h"

bool matvec_mul_i16(MatvecMatrix matrix, const int16_t* vector, size_t vector_count,
                    int64_t* output, size_t output_capacity) {
    if (matrix.data == NULL || vector == NULL || output == NULL ||
        matrix.rows == 0 || matrix.cols == 0 || vector_count != matrix.cols ||
        output_capacity < matrix.rows) {
        return false;
    }

    // Bound the matrix indexing and the largest possible sum before writing output.
    const uint64_t max_product = UINT64_C(1) << 30; // INT16_MIN * INT16_MIN
    if (matrix.rows > (SIZE_MAX / sizeof(*matrix.data)) / matrix.cols ||
        matrix.cols > (uint64_t)INT64_MAX / max_product) {
        return false;
    }

    // Adapted from MathLab's row-major mat_vec_mul, including its four accumulators.
    const size_t block_end = matrix.cols - matrix.cols % 4;
    for (size_t i = 0; i < matrix.rows; ++i) {
        const int16_t* row = matrix.data + i * matrix.cols;
        int64_t sum0 = 0;
        int64_t sum1 = 0;
        int64_t sum2 = 0;
        int64_t sum3 = 0;
        size_t j = 0;
        for (; j < block_end; j += 4) {
            sum0 += (int64_t)row[j] * vector[j];
            sum1 += (int64_t)row[j + 1] * vector[j + 1];
            sum2 += (int64_t)row[j + 2] * vector[j + 2];
            sum3 += (int64_t)row[j + 3] * vector[j + 3];
        }
        int64_t sum = (sum0 + sum1) + (sum2 + sum3);
        for (; j < matrix.cols; ++j) {
            sum += (int64_t)row[j] * vector[j];
        }
        output[i] = sum;
    }
    return true;
}
