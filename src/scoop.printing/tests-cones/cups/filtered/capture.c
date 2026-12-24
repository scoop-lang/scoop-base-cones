// Docker-only exercise of the production transport, including the job identity and final state.
#include "backend.c"
#include <assert.h>
#include <unistd.h>

#define CHECK(op) do { \
    int code = (op); \
    if (code) { \
        fprintf(stderr, "%s: IPP %d (%s)\n", #op, code, cupsLastErrorString()); \
        return 1; \
    } \
} while (0)

int main(void) {
    if (strcmp(cupsServer(), "/run/cups/scoop.sock") || access("/.dockerenv", F_OK)) return 1;
    FILE *file = fopen("/probe/pages.pdf", "rb");
    assert(file);
    char data[16384];
    size_t length = fread(data, 1, sizeof data, file);
    assert(length && length < sizeof data && feof(file) && !ferror(file));
    fclose(file);

    Context *ctx = scoop_print_cups_open();
    assert(ctx);
    CHECK(scoop_print_cups_error(ctx));
    if (ctx->count != 1) return 1;
    Queue queue = scoop_print_cups_queue(ctx, 0);
    if (strcmp(queue.queue, "ScoopFixture") || !queue.is_default) return 1;
    CHECK(scoop_print_cups_select(ctx, 0));
    if (strcmp(ctx->resource, "/printers/ScoopFixture")) return 1;
    CHECK(scoop_print_cups_inspect(ctx));
    Capabilities caps = scoop_print_cups_capabilities(ctx);
    assert(caps.pdf && caps.ranges && caps.copies >= 2 && caps.collate);

    const int32_t ranges[] = {2, 4, 2, 5};
    CHECK(scoop_print_cups_ticket(ctx, (Options){.copies = 2, .collate = 2}, ""));
    CHECK(scoop_print_cups_ranges(ctx, ranges, 4));
    CHECK(scoop_print_cups_check(ctx, "Fixture", 0));
    CHECK(scoop_print_cups_check(ctx, "Fixture", 1));
    int id = scoop_print_cups_job_id(ctx);
    CHECK(scoop_print_cups_query(ctx, id));
    char identity[sizeof ctx->identity];
    strcpy(identity, scoop_print_cups_identity(ctx));
    CHECK(scoop_print_cups_start(ctx));
    CHECK(scoop_print_cups_write(ctx, data, length, 0, length));
    CHECK(scoop_print_cups_finish(ctx));

    for (int i = 0; i < 15; ++i) {
        sleep(1);
        CHECK(scoop_print_cups_query(ctx, id));
        assert(!strcmp(identity, scoop_print_cups_identity(ctx)));
        if (scoop_print_cups_state(ctx) >= IPP_JSTATE_CANCELED) break;
    }
    assert(scoop_print_cups_state(ctx) == IPP_JSTATE_COMPLETED);
    scoop_print_cups_close(ctx);
    return 0;
}
