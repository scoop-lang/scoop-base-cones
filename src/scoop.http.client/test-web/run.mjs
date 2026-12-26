import assert from "node:assert/strict";
import { once } from "node:events";
import { createServer } from "node:http";
import { gzipSync } from "node:zlib";
import run from "./target/wasm32-unknown-wasmgc/release/scoop.tests/fetch/fetch.web/app.mjs";

// No external network or mocked Fetch. The unfinished routes require a real
// abort, and all open connections are forcibly closed at the end of the test.
const mounted = Promise.withResolvers();
const aborted = Promise.withResolvers();
const server = createServer(async (request, response) => {
    switch (request.url) {
        case "/echo?q=1": {
            assert.equal(request.method, "POST");
            assert.equal(request.headers["x-check"], "123");
            const chunks = [];
            for await (const chunk of request) chunks.push(chunk);
            const bytes = Buffer.concat(chunks);
            response.statusCode = 201;
            if (request.headers["content-type"])
                response.setHeader("Content-Type", request.headers["content-type"]);
            response.setHeader("Content-Length", bytes.length);
            response.end(bytes);
            break;
        }
        case "/empty":
            assert.equal(request.method, "HEAD");
            response.writeHead(200, {"Content-Length": "99"}).end();
            break;
        case "/gzip":
            response.setHeader("Content-Encoding", "gzip");
            response.end(gzipSync("decoded"));
            break;
        case "/redirect":
            response.writeHead(302, {Location: "/missing"}).end();
            break;
        case "/missing":
            response.writeHead(404).end("gone");
            break;
        case "/events":
            response.setHeader("Content-Type", "text/event-stream");
            response.write("id:12\ndata:雪\n\n");
            break;
        case "/records":
            response.end("1\r\n2");
            break;
        case "/open":
            response.write("more");
            break;
        case "/mounted":
            response.once("close", aborted.resolve);
            mounted.resolve();
            break;
        case "/stall":
            break;
        case "/truncated":
            response.writeHead(200, {"Content-Length": "30"});
            response.write("short", () => response.socket?.end());
            break;
        default:
            assert.fail(request.url);
    }
});
server.listen(0, "127.0.0.1");
await once(server, "listening");
const base = "http://127.0.0.1:" + server.address().port + "/";
const timeout = setTimeout(() => { throw new Error("Fetch consumer hung"); }, 15000);
try {
    let output = "";
    const handle = await run({
        argv: ["fetch", base],
        write(fd, bytes) {
            if (fd === 1) output += Buffer.from(bytes).toString();
            else process.stderr.write(Buffer.from(bytes));
        },
    });
    assert.equal(await handle.done, 0);
    assert.equal(output.trim(), "fetch passed");
    let diagnostics = "";
    const failed = await run({
        argv: ["fetch", base, "fail"],
        write(fd, bytes) {
            if (fd === 2) diagnostics += Buffer.from(bytes).toString();
        },
    });
    await assert.rejects(failed.done);
    assert.match(diagnostics, /HttpStatusException/);
    assert.match(diagnostics, /404/);
    const waiting = await run({argv: ["fetch", base, "wait"]});
    await mounted.promise;
    waiting.close();
    assert.equal(await waiting.done, 0);
    await aborted.promise;
    console.log(output.trim());
} finally {
    clearTimeout(timeout);
    server.close();
    server.closeAllConnections();
}
