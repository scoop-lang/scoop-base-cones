#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void *scoop_platform_memory_resize(void *pointer, int64_t capacity) {
    if (capacity <= 0 || (uint64_t)capacity > SIZE_MAX || (uint64_t)capacity > PTRDIFF_MAX) {
        errno = ENOMEM;
        return NULL;
    }
    return realloc(pointer, (size_t)capacity);
}

/* Return errno with the result. Wasm has no captureErrno calling convention. */
typedef struct {
    void *pointer;
    int32_t error;
} buffer_result;

buffer_result scoop_platform_buffer_resize(void *pointer, int64_t capacity) {
    void *next = scoop_platform_memory_resize(pointer, capacity);
    return (buffer_result){next, next ? 0 : errno};
}

void scoop_platform_memory_free(void *pointer) { free(pointer); }

void scoop_platform_memory_move(void *destination, const void *source, int64_t count) {
    memmove(destination, source, (size_t)count);
}
