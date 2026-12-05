#include "glib/io.h"

#include "lib/string.h"
#include "runtime/user_api.h"

int user_write_all(long fd, const void* source, size_t length) {
    if (source == NULL && length != 0) {
        return -1;
    }

    const unsigned char* bytes = source;
    while (length != 0) {
        const size_t chunk = length < SYSCALL_WRITE_MAX ? length : SYSCALL_WRITE_MAX;
        const long count = user_write_fd(fd, bytes, chunk);
        if (count == SYSCALL_ERR_WOULD_BLOCK) {
            if (user_yield() != 0) {
                return -1;
            }
            continue;
        }
        if (count <= 0 || (size_t)count > chunk) {
            return -1;
        }
        bytes += count;
        length -= (size_t)count;
    }
    return 0;
}

int user_write_text(long fd, const char* text) {
    return text == NULL ? -1 : user_write_all(fd, text, strlen(text));
}

long user_read_retry(long fd, void* destination, size_t length) {
    for (;;) {
        const long count = user_read(fd, destination, length);
        if (count != SYSCALL_ERR_WOULD_BLOCK) {
            return count;
        }
        if (user_yield() != 0) {
            return -1;
        }
    }
}
