#ifndef _TINYOS_LIB_STRING_H
#define _TINYOS_LIB_STRING_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#define TINYOS_LIB_STRING_NOEXCEPT noexcept
#else
#define TINYOS_LIB_STRING_NOEXCEPT
#endif

void* memcpy(void* destination, const void* source, size_t length) TINYOS_LIB_STRING_NOEXCEPT;
void* memset(void* destination, int value, size_t length) TINYOS_LIB_STRING_NOEXCEPT;
size_t strlen(const char* ch_) TINYOS_LIB_STRING_NOEXCEPT;
int string_equal(const char* left, const char* right);

#undef TINYOS_LIB_STRING_NOEXCEPT

#ifdef __cplusplus
}
#endif

#endif
