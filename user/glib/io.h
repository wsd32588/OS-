#ifndef TINYOS_GLIB_IO_H
#define TINYOS_GLIB_IO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Return 0 after writing all bytes, or -1 on error. A prefix may already be written.
int user_write_all(long fd, const void* source, size_t length);
int user_write_text(long fd, const char* text);

// Retry an empty pipe or console after yielding. Preserve EOF and read errors.
long user_read_retry(long fd, void* destination, size_t length);

#ifdef __cplusplus
}
#endif

#endif
