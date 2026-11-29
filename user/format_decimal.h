#ifndef TINYOS_USER_FORMAT_DECIMAL_H
#define TINYOS_USER_FORMAT_DECIMAL_H

#include <stddef.h>
#include <stdint.h>

// Allow 20 bytes from pos for any signed 64-bit value. No NUL is appended.
static inline size_t user_append_decimal(char* buffer, size_t pos, int64_t value) {
    uint64_t magnitude = (uint64_t)value;
    if (value < 0) {
        buffer[pos++] = '-';
        magnitude = UINT64_C(0) - magnitude;
    }

    char digits[20];
    size_t count = 0;
    do {
        digits[count++] = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude != 0);

    while (count != 0) {
        buffer[pos++] = digits[--count];
    }
    return pos;
}

#endif
