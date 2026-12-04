#ifndef TINYOS_USER_MATVEC_H
#define TINYOS_USER_MATVEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    size_t rows;
    size_t cols;
    const int16_t* data;
} MatvecMatrix;

/* The caller supplies rows * cols row-major elements and a separate output buffer.
 * On success, only the first rows output elements are written. */
bool matvec_mul_i16(MatvecMatrix matrix, const int16_t* vector, size_t vector_count,
                    int64_t* output, size_t output_capacity);

#endif
