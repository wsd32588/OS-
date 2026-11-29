#include "lib/string.h"

void* memcpy(void* destination, const void* source, size_t length) {
    unsigned char* output = destination;
    const unsigned char* input = source;

    for (size_t i = 0; i < length; ++i) {
        output[i] = input[i];
    }
    return destination;
}

void* memset(void* destination, int value, size_t length) {
    unsigned char* output = destination;
    for (size_t i = 0; i < length; ++i) {
        output[i] = (unsigned char)value;
    }
    return destination;
}

size_t strlen(const char* ch_) {
    size_t result = 0;

    while (*ch_ != '\0') {
        ++result;
        ch_++;
    }
    return result;
}

int string_equal(const char* left, const char* right) {
    while (*left != '\0' && *left == *right) {
        ++left;
        ++right;
    }
    return *left == '\0' && *right == '\0';
}
