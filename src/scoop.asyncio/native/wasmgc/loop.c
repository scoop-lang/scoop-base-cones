#include <emscripten.h>
#include <stdint.h>

typedef int (*Callback)(void *);

// The generated app loader retains its Wasm instances while a root is mounted.
// A window already owns this slot in a UI application.
EM_JS(int, mount_root, (Callback retire, void *data), {
    const host = Module["scoopWindow"];
    if (host.retire) return 0;
    host.retire = () => wasmTable.get(retire)(data);
    if (!host.detach) host.detach = () => {};
    return 1;
});

EM_JS(void, finish_root, (), {
    const host = Module["scoopWindow"];
    // Leave the current Wasm activation before allowing the loader to free it.
    queueMicrotask(() => host.deliver(() => 0));
});

EM_JS(void, start_timer, (Callback entry, void *data, int64_t seconds, int nanos), {
    const host = Module["scoopWindow"];
    if (!host.timers) {
        host.timers = new Map();
        const detach = host.detach;
        host.detach = () => {
            for (const timer of host.timers.values()) clearTimeout(timer);
            host.timers.clear();
            detach?.call(host);
        };
    }
    const end = performance.now() + Number(seconds) * 1000 + nanos / 1e6;
    const arm = remaining => host.timers.set(data,
        setTimeout(tick, Math.min(2147483647, Math.ceil(remaining))));
    function tick() {
        const remaining = end - performance.now();
        if (remaining > 0) return arm(remaining);
        host.timers.delete(data);
        host.deliver(() => wasmTable.get(entry)(data));
    }
    arm(end - performance.now());
});

EM_JS(void, stop_timer, (void *data), {
    const timers = Module["scoopWindow"].timers;
    clearTimeout(timers.get(data));
    timers.delete(data);
});

int scoop_web_loop_mount(Callback retire, void *data) { return mount_root(retire, data); }
void scoop_web_loop_finish(void) { finish_root(); }
void scoop_web_loop_timer(Callback entry, void *data, int64_t seconds, int nanos) {
    start_timer(entry, data, seconds, nanos);
}
void scoop_web_loop_cancel_timer(void *data) { stop_timer(data); }
