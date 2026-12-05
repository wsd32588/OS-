#include "loader/user_image.hpp"

#include "lib/kmemory.hpp"

int user_image_load_segment(
    void *destination,
    size_t destination_capacity,
    const void *image,
    size_t image_size,
    size_t file_offset,
    size_t file_size,
    size_t memory_size
) {
    if (
        (memory_size != 0 && destination == NULL) ||
        (image_size != 0 && image == NULL) ||
        file_size > memory_size ||
        memory_size > destination_capacity ||
        file_offset > image_size ||
        file_size > image_size - file_offset
    ) {
        return USER_IMAGE_INVALID_ARGUMENT;
    }

    auto* output = static_cast<unsigned char*>(destination);
    if (file_size != 0) {
        const auto* input = static_cast<const unsigned char*>(image);
        tinyos::kmemmove(output, input + file_offset, file_size);
    }

    if (file_size < memory_size) {
        tinyos::kmemset(output + file_size, 0, memory_size - file_size);
    }

    return USER_IMAGE_OK;
}
