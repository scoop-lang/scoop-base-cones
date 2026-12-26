#include <emscripten.h>
#include <stdint.h>

// Web Crypto accepts at most 65536 bytes per invocation. Use a fresh view of
// linear memory and never substitute a deterministic generator on failure.
EM_JS(int, platform_random_fill, (uint8_t *data, int size), {
    if (!globalThis.crypto?.getRandomValues) return -1;
    try {
        globalThis.crypto.getRandomValues(HEAPU8.subarray(data >>> 0, (data >>> 0) + size));
        return size;
    } catch (_) {
        return -2;
    }
});

int scoop_platform_web_entropy(uint8_t *data, int size) {
    return platform_random_fill(data, size);
}
