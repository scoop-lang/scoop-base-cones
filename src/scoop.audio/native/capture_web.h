// Browser capture owns its MediaStream explicitly. The permission prompt can
// outlive a pause, close, or a new allocation at the same linear-memory address.
#include <emscripten.h>

// enumerateDevices is asynchronous. Return a consistent snapshot for this
// synchronous call while preparing the list for the next one.
EM_JS(int, web_input_count, (), {
    const media = globalThis.navigator?.mediaDevices;
    if (!media?.getUserMedia) return 0;
    const host = Module["scoopWindow"] || Module;
    const defaults = [{id: "default", name: "Default microphone"}];
    if (!host.audioInputDevices) host.audioInputDevices = defaults;
    if (media.enumerateDevices && !host.refreshingAudioInputs) {
        host.refreshingAudioInputs = true;
        media.enumerateDevices().then(devices => {
            const next = defaults.slice();
            for (const item of devices) {
                const id = item.deviceId;
                if (item.kind === "audioinput" && id && id !== "default")
                    next.push({id, name: item.label || ("Microphone " + next.length)});
            }
            host.audioInputDevices = next;
        }, () => {host.audioInputDevices = defaults;}).finally(() => {
            host.refreshingAudioInputs = false;
        });
    }
    return host.audioInputDevices.length;
});

EM_JS(int, web_input_copy, (int index, int name, char *out), {
    const host = Module["scoopWindow"] || Module;
    const item = host.audioInputDevices[index];
    const bytes = new TextEncoder().encode(name ? item.name : item.id);
    if (out) {
        HEAPU8.set(bytes, out >>> 0);
        HEAPU8[(out >>> 0) + bytes.length] = 0;
    }
    return bytes.length;
});

typedef struct {
  uint32_t count;
  char scratch[];
} InputDevices;

AudioResult scoop_audio_inputs_open(void) {
  int count = web_input_count();
  size_t longest = 0;
  for (int i = 0; i < count; ++i)
    for (int j = 0; j < 2; ++j) {
      size_t length = (size_t)web_input_copy(i, j, NULL);
      if (length > longest)
        longest = length;
    }
  InputDevices *list = malloc(sizeof(*list) + longest + 1);
  if (!list)
    return (AudioResult){NULL, MA_OUT_OF_MEMORY};
  list->count = (uint32_t)count;
  return (AudioResult){list, MA_SUCCESS};
}

void scoop_audio_inputs_close(InputDevices *list) { free(list); }
uint32_t scoop_audio_inputs_count(InputDevices *list) { return list->count; }
const char *scoop_audio_inputs_id(InputDevices *list, uint32_t index) {
  web_input_copy((int)index, 0, list->scratch);
  return list->scratch;
}
const char *scoop_audio_inputs_name(InputDevices *list, uint32_t index) {
  web_input_copy((int)index, 1, list->scratch);
  return list->scratch;
}
bool scoop_audio_inputs_default(InputDevices *list, uint32_t index) {
  (void)list;
  return index == 0;
}

EMSCRIPTEN_KEEPALIVE
void scoop_audio_input_event(AudioInput *in, int frames) {
  if (frames < 0)
    capture_error(in, frames == -1 ? MA_ACCESS_DENIED
                                   : MA_FAILED_TO_START_BACKEND_DEVICE);
  else
    scoop_audio_capture(in, in->block, (uint32_t)frames);
}

EM_JS(int, web_input_start, (AudioInput *key, float *buffer,
                              int channels, const char *id, int length), {
    const media = globalThis.navigator?.mediaDevices;
    const Context = globalThis.AudioContext || globalThis.webkitAudioContext;
    if (!media?.getUserMedia || !Context) return 0;
    const host = Module["scoopWindow"] || Module;
    if (!host.audioInputs) {
        host.audioInputs = new Map();
        const detach = host.detach;
        host.detach = () => {
            for (const input of host.audioInputs.values()) input.stop();
            detach?.call(host);
        };
    }
    const inputs = host.audioInputs;
    const stopTracks = stream => stream.getTracks().forEach(track => track.stop());
    const input = {
        stop() {
            if (inputs.get(key) !== input) return;
            inputs.delete(key);
            if (input.stream) stopTracks(input.stream);
            if (input.processor) {
                input.processor.onaudioprocess = null;
                input.processor.disconnect();
            }
            input.source?.disconnect();
            input.ctx?.close().catch(() => {});
        },
        fail(error) {
            if (inputs.get(key) !== input) return;
            input.stop();
            _scoop_audio_input_event(key, error?.name === "NotAllowedError" ? -1 : -2);
        }
    };
    inputs.set(key, input);
    try {
        const ctx = input.ctx = new Context({sampleRate: 48000});
        if (ctx.sampleRate !== 48000) {
            input.stop();
            return 0;
        }
        ctx.resume().catch(input.fail);
        const audio = {channelCount: channels};
        if (length)
            audio.deviceId = {exact: new TextDecoder().decode(
                HEAPU8.subarray(id >>> 0, (id >>> 0) + length))};
        media.getUserMedia({audio, video: false}).then(stream => {
            if (inputs.get(key) !== input) {
                stopTracks(stream);
                return;
            }
            input.stream = stream;
            for (const track of stream.getAudioTracks())
                track.addEventListener("ended", input.fail, {once: true});
            const node = input.processor = ctx.createScriptProcessor(1024, channels, 1);
            node.onaudioprocess = e => {
                if (inputs.get(key) !== input) return;
                const block = e.inputBuffer;
                const n = block.length;
                if (n > 1024 || block.numberOfChannels !== channels) {
                    input.fail();
                    return;
                }
                for (let ch = 0; ch < channels; ++ch) {
                    const data = block.getChannelData(ch);
                    for (let i = 0; i < n; ++i)
                        HEAPF32[(buffer >>> 2) + i * channels + ch] = data[i];
                }
                _scoop_audio_input_event(key, n);
            };
            input.source = ctx.createMediaStreamSource(stream);
            input.source.connect(node);
            // ScriptProcessor needs a destination. Its output remains silent.
            node.connect(ctx.destination);
        }).catch(input.fail);
        return 1;
    } catch (error) {
        input.stop();
        return 0;
    }
});

EM_JS(void, web_input_stop, (AudioInput *key), {
    const host = Module["scoopWindow"] || Module;
    host.audioInputs?.get(key)?.stop();
});

static int32_t set_capture_active(AudioInput *in, bool active) {
  if (!active) {
    web_input_stop(in);
    return MA_SUCCESS;
  }
  int length = in->device_id ? (int)strlen(in->device_id) : 0;
  return web_input_start(in, in->block, in->channels,
                         in->device_id, length) ? MA_SUCCESS : MA_NO_DEVICE;
}

int32_t scoop_audio_input_start(AudioInput *in, const char *id) {
  if (id && *id && strcmp(id, "default") != 0) {
    in->device_id = strdup(id);
    if (!in->device_id)
      return MA_OUT_OF_MEMORY;
  }
  in->connected = true;
  return set_capture_active(in, true);
}

static void disconnect_input(AudioInput *in) {
  if (in->connected)
    web_input_stop(in);
  free(in->device_id);
}
