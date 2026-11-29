#ifndef _TINYOS_LIB_STRING_H
#define _TINYOS_LIB_STRING_H

#include <stddef.h>

void* memcpy(void* destination, const void* source, size_t length);
void* memset(void* destination, int value, size_t length);
size_t strlen(const char* ch_);
int string_equal(const char* left, const char* right);

#endif