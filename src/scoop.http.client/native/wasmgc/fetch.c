#include <emscripten.h>
#include <stdint.h>

typedef int (*Notify)(void *, int);

// Each live registration owns one entry in this application instance. Never
// retain a borrowed input pointer, a view on linear memory, or a Wasm stack.
EM_JS(void, create_call, (Notify entry, void *key, const uint8_t *url, int size,
                          int follow, int cookies), {
    const host = Module["scoopWindow"];
    if (!host.fetchCalls) {
        host.fetchCalls = new Map();
        const detach = host.detach;
        host.detach = () => {
            for (const call of host.fetchCalls.values()) call.stop();
            host.fetchCalls.clear();
            detach?.call(host);
        };
    }
    const calls = host.fetchCalls;
    const controller = new AbortController();
    const call = {
        url: new TextDecoder().decode(HEAPU8.subarray(url >>> 0, (url >>> 0) + size)),
        options: {signal: controller.signal, headers: [], cache: "no-store",
                  credentials: cookies ? "same-origin" : "omit",
                  redirect: follow ? "follow" : "error"},
        meta: [], chunk: null, offset: 0,
        stop() {
            controller.abort();
            call.reader?.cancel().catch(() => {});
        },
        notify(ok) {
            // A cancelled registration's address may already have been reused.
            if (calls.get(key) !== call) return;
            if (!host.deliver) {
                setTimeout(() => call.notify(ok), 0);
                return;
            }
            host.deliver(() => wasmTable.get(entry)(key, ok));
        },
        fail(error) {
            if (calls.get(key) !== call) return;
            call.meta = [new TextEncoder().encode(error?.message || "Fetch failed")];
            call.notify(0);
        }
    };
    calls.set(key, call);
});

// Fetch uses ByteString for fields. Preserve each octet, including obs-text.
EM_JS(void, add_field, (void *key, const uint8_t *name, int n, const uint8_t *value, int m), {
    const call = Module["scoopWindow"].fetchCalls.get(key);
    const string = (p, length) => {
        let result = "";
        for (let i = 0; i < length; i++) result += String.fromCharCode(HEAPU8[(p >>> 0) + i]);
        return result;
    };
    call.options.headers.push([string(name, n), string(value, m)]);
});

EM_JS(void, start_fetch, (void *key, const uint8_t *method, int n, const uint8_t *body, int size), {
    const calls = Module["scoopWindow"].fetchCalls;
    const call = calls.get(key);
    const run = async () => {
        const options = call.options;
        options.method = new TextDecoder().decode(HEAPU8.subarray(method >>> 0, (method >>> 0) + n));
        if (size) options.body = HEAPU8.slice(body >>> 0, (body >>> 0) + size);
        const promise = fetch(call.url, options);
        call.options = null;
        const response = await promise;
        if (calls.get(key) !== call) return;
        const bytes = text => Uint8Array.from(text, c => c.charCodeAt(0));
        call.status = response.status;
        call.redirected = response.redirected;
        call.cors = response.type === "cors";
        call.meta.push(new TextEncoder().encode(response.url || call.url), bytes(response.statusText));
        for (const [name, value] of response.headers) call.meta.push(bytes(name), bytes(value));
        call.reader = response.body?.getReader();
    };
    run().then(() => call.notify(1), error => call.fail(error));
});

EM_JS(int, fetch_status, (void *key), {
    return Module["scoopWindow"].fetchCalls.get(key).status;
});

EM_JS(int, fetch_redirected, (void *key), {
    return Module["scoopWindow"].fetchCalls.get(key).redirected ? 1 : 0;
});

EM_JS(int, fetch_cors, (void *key), {
    return Module["scoopWindow"].fetchCalls.get(key).cors ? 1 : 0;
});

EM_JS(int, fetch_meta, (void *key, int index, uint8_t *out), {
    const bytes = Module["scoopWindow"].fetchCalls.get(key).meta[index];
    if (!bytes) return -1;
    if (out) HEAPU8.set(bytes, out >>> 0);
    return bytes.length;
});

// A single reader.read() is outstanding at most. Retain only the current
// chunk, so a small Scoop read never buffers the whole response.
EM_JS(void, fetch_pull, (void *key), {
    const calls = Module["scoopWindow"].fetchCalls;
    const call = calls.get(key);
    const pull = async () => {
        while (calls.get(key) === call) {
            const result = await call.reader.read();
            if (result.done) {
                call.reader.releaseLock();
                call.reader = null;
                return;
            }
            if (result.value.length) {
                call.chunk = result.value;
                call.offset = 0;
                return;
            }
        }
    };
    pull().then(() => call.notify(1), error => call.fail(error));
});

// -1 asks the caller to suspend for a chunk. Zero is EOF.
EM_JS(int, fetch_copy, (void *key, uint8_t *out, int capacity), {
    const call = Module["scoopWindow"].fetchCalls.get(key);
    if (!call.chunk) return call.reader ? -1 : 0;
    const n = Math.min(capacity, call.chunk.length - call.offset);
    HEAPU8.set(call.chunk.subarray(call.offset, call.offset + n), out >>> 0);
    call.offset += n;
    if (call.offset === call.chunk.length) call.chunk = null;
    return n;
});

EM_JS(void, drop_call, (void *key, int abort), {
    const calls = Module["scoopWindow"].fetchCalls;
    const call = calls.get(key);
    calls.delete(key);
    if (abort) call?.stop();
});

void scoop_fetch_create(Notify entry, void *key, const uint8_t *url, int n, int follow, int cookies) {
    create_call(entry, key, url, n, follow, cookies);
}
void scoop_fetch_field(void *key, const uint8_t *name, int n, const uint8_t *value, int m) {
    add_field(key, name, n, value, m);
}
void scoop_fetch_start(void *key, const uint8_t *method, int n, const uint8_t *body, int size) {
    start_fetch(key, method, n, body, size);
}
int scoop_fetch_status(void *key) { return fetch_status(key); }
int scoop_fetch_redirected(void *key) { return fetch_redirected(key); }
int scoop_fetch_cors(void *key) { return fetch_cors(key); }
int scoop_fetch_meta(void *key, int index, uint8_t *out) { return fetch_meta(key, index, out); }
void scoop_fetch_pull(void *key) { fetch_pull(key); }
int scoop_fetch_copy(void *key, uint8_t *out, int capacity) { return fetch_copy(key, out, capacity); }
void scoop_fetch_drop(void *key, int abort) { drop_call(key, abort); }
