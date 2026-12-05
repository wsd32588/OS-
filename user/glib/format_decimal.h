#ifndef TINYOS_GLIB_FORMAT_DECIMAL_H
#define TINYOS_GLIB_FORMAT_DECIMAL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Allow 20 bytes from pos for any signed 64-bit value. No NUL is appended.
size_t user_append_decimal(char* buffer, size_t pos, int64_t value);

#ifdef __cplusplus
}
#endif

#endif
