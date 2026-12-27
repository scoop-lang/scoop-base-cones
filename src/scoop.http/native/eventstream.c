#include <stddef.h>
#include <stdint.h>
#if __has_include(<zlib-ng.h>)
#include <zlib-ng.h>
#else
/* In a source workspace scoop.compression supplies libz-ng but keeps its headers private. */
extern uint32_t zng_crc32_z(uint32_t crc, const uint8_t *buf, size_t len);
#endif

uint32_t scoop_http_eventstream_crc32(uint32_t crc, const uint8_t *data,
                                    int64_t size) {
  return zng_crc32_z(crc, data, (size_t)size);
}
