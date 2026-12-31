// Run after the wasm32-unknown-wasmgc suite. Exercise the linked browser
// adapter with controlled permission, device-change and track events.
import assert from "node:assert/strict";
import createNative from "../../../target/wasm32-unknown-wasmgc/release/scoop/scoop.audio/tests/scoop.audio.web/native.mjs";

const tick = () => new Promise(resolve => setImmediate(resolve));
const requests = [];
Object.defineProperty(navigator, "mediaDevices", {
    value: {
        enumerateDevices: async () => [
            {kind: "audiooutput", deviceId: "speaker"},
            {kind: "audioinput", deviceId: "mic-1", label: "外接麦克风"},
        ],
        getUserMedia(options) {
            const request = Promise.withResolvers();
            requests.push({...request, options});
            return request.promise;
        },
    },
});
let processor;
globalThis.AudioContext = class {
    sampleRate = 48000;
    async resume() {}
    async close() {}
    createMediaStreamSource() {return {connect() {}, disconnect() {}};}
    createScriptProcessor() {
        processor = {connect() {}, disconnect() {}};
        return processor;
    }
};
function microphone() {
    const track = new EventTarget();
    track.stopped = false;
    track.stop = () => {track.stopped = true;};
    return {track, getTracks: () => [track], getAudioTracks: () => [track]};
}

const host = {};
const api = await createNative({scoopWindow: host});
const buffer = api._memalign(8, 32);
function result(fn, ...args) {
    fn(buffer, ...args);
    const [pointer, status] = new Int32Array(api.wasmMemory.buffer, buffer, 2);
    assert.equal(status, 0);
    return pointer;
}
function close(input) {
    api._scoop_audio_input_cancel(input);
    api._scoop_audio_input_destroy(input);
}
const initial = result(api._scoop_audio_inputs_open);
assert.equal(api._scoop_audio_inputs_count(initial), 1);
assert.equal(api._scoop_audio_inputs_default(initial, 0), 1);
api._scoop_audio_inputs_close(initial);
await tick();
const list = result(api._scoop_audio_inputs_open);
assert.equal(api._scoop_audio_inputs_count(list), 2);
assert.equal(requests.length, 0);

const input = result(api._scoop_audio_input_create, 4, 2);
assert.equal(api._scoop_audio_input_start(input, api._scoop_audio_inputs_id(list, 1)), 0);
api._scoop_audio_inputs_close(list);
assert.equal(requests[0].options.audio.deviceId.exact, "mic-1");
assert.equal(api._scoop_audio_input_available(input), 0);
const mic = microphone();
requests[0].resolve(mic);
await tick();
processor.onaudioprocess({
    inputBuffer: {length: 2, numberOfChannels: 2, getChannelData: ch => ch ? [-1, -0.25] : [1, 0.5]},
});
assert.equal(api._scoop_audio_input_available(input), 2);
assert.equal(api._scoop_audio_input_read(input, buffer, 0n, 2), 2);
assert.deepEqual(Array.from(new Float32Array(api.wasmMemory.buffer, buffer, 4)), [1, -1, 0.5, -0.25]);
assert.equal(api._scoop_audio_input_pause(input, 1), 0);
assert.equal(mic.track.stopped, true);
assert.equal(api._scoop_audio_input_pause(input, 0), 0);
assert.equal(requests[1].options.audio.deviceId.exact, "mic-1");
close(input);

// A late grant must not reactivate a closed stream or a reused address.
const denied = result(api._scoop_audio_input_create, 4, 1);
assert.equal(api._scoop_audio_input_start(denied, 0), 0);
const late = microphone();
requests[1].resolve(late);
requests[2].reject(new DOMException("denied", "NotAllowedError"));
await tick();
assert.equal(late.track.stopped, true);
assert.equal(api._scoop_audio_input_available(denied), -6);
close(denied);

const unplugged = result(api._scoop_audio_input_create, 4, 1);
assert.equal(api._scoop_audio_input_start(unplugged, 0), 0);
const ended = microphone();
requests[3].resolve(ended);
await tick();
ended.track.dispatchEvent(new Event("ended"));
assert.ok(api._scoop_audio_input_available(unplugged) < 0);
assert.equal(ended.track.stopped, true);
close(unplugged);
assert.equal(host.audioInputs.size, 0);
api._free(buffer);
console.log("Web Audio input lifecycle passed");
