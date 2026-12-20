#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <time.h>

int64_t scoop_platform_epoch_milliseconds(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) != 0) return -1;
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

int64_t scoop_platform_monotonic_nanos(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return -1;
    return (int64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

void scoop_host_write(int32_t stream, const uint8_t *bytes, uint32_t count) {
    fwrite(bytes, 1, count, stream == 1 ? stdout : stderr);
}

void scoop_host_flush(int32_t stream) {
    fflush(stream == 1 ? stdout : stderr);
}
