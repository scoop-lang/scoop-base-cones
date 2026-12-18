#ifndef SCOOP_REGEX_H
#define SCOOP_REGEX_H

#define PCRE2_CODE_UNIT_WIDTH 8
#define PCRE2_STATIC
#include <pcre2.h>
#include <stdbool.h>
#include <stdint.h>

/* The all-ones PCRE2_SIZE is a sentinel, never an explicit length. */
#if SIZE_MAX < INT64_MAX
#define SCOOP_REGEX_MAX_SIZE (SIZE_MAX - 1)
#else
#define SCOOP_REGEX_MAX_SIZE INT64_MAX
#endif

static inline bool scoop_regex_size(int64_t value) {
    return (uint64_t)value <= SCOOP_REGEX_MAX_SIZE;
}

static inline bool scoop_regex_growth(PCRE2_SIZE current, PCRE2_SIZE required) {
    return required > current && required <= SCOOP_REGEX_MAX_SIZE;
}

typedef struct {
    uint64_t handle;
    int32_t code;
    int64_t offset;
} ScoopRegexCompile;

typedef struct {
    const uint8_t *text;
    int64_t length;
    int64_t group;
} ScoopRegexName;

typedef struct {
    int64_t start;
    int64_t end;
} ScoopRegexRange;

typedef struct {
    uint64_t data;
    int32_t code;
    int64_t next_start;
    uint32_t next_options;
    bool has_next;
} ScoopRegexMatch;

typedef struct {
    uint8_t *data;
    int64_t length;
    int32_t code;
    int64_t offset;
    bool replacement_error;
} ScoopRegexText;

static inline pcre2_code *scoop_regex_code(uint64_t handle) {
    return (pcre2_code *)(uintptr_t)handle;
}

static inline pcre2_match_data *scoop_regex_data(uint64_t handle) {
    return (pcre2_match_data *)(uintptr_t)handle;
}

#endif
