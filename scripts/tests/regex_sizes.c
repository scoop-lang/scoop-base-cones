/* Run on each C target with the same PCRE2 headers as scoop.regex. */
#include "../../src/scoop.regex/native/regex.h"
#include <assert.h>

int main(void) {
    assert(!scoop_regex_size(-1));
    assert(scoop_regex_size(0));
    assert(scoop_regex_size(SCOOP_REGEX_MAX_SIZE));
#if SIZE_MAX < INT64_MAX
    assert(!scoop_regex_size((int64_t)SIZE_MAX));
    assert(!scoop_regex_size((int64_t)SIZE_MAX + 1));
#endif
    assert(scoop_regex_growth(0, 1));
    assert(scoop_regex_growth(SCOOP_REGEX_MAX_SIZE - 1, SCOOP_REGEX_MAX_SIZE));
    assert(!scoop_regex_growth(63, 63));
    assert(!scoop_regex_growth(63, 62));
    assert(!scoop_regex_growth(63, PCRE2_UNSET));
    return 0;
}
