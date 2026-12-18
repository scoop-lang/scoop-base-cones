#include <emscripten.h>
#include <stdint.h>

// Copy into the current heap view, which may have changed since the size call.
EM_JS(int64_t, read_web_resource,
      (const uint8_t *name, int64_t length, uint8_t *out), {
    const key = new TextDecoder("utf-8", {ignoreBOM:true}).decode(
        HEAPU8.subarray(name >>> 0, (name >>> 0) + Number(length)));
    const bytes = Module["scoopResources"].get(key);
    if (!bytes) return -1n;
    if (out) HEAPU8.set(bytes, out >>> 0);
    return BigInt(bytes.byteLength);
});

int64_t scoop_platform_web_resource(const uint8_t *name, int64_t length, uint8_t *out) {
    return read_web_resource(name, length, out);
}
