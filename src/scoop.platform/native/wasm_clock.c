#include <emscripten/emscripten.h>
#include <stdint.h>

int64_t scoop_platform_monotonic_nanos(void) {
    return (int64_t)(emscripten_get_now() * 1000000.0);
}
