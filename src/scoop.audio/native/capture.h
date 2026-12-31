// Included by audio.c so capture and playback share a single miniaudio build.
// No device thread enters the Scoop runtime or retains a managed array.
typedef struct {
  ma_pcm_rb ring;
  AudioSignal signal;
  int channels;
  _Atomic int status;
  _Atomic bool closing;
  _Atomic bool paused;
  _Atomic int64_t dropped;
  bool connected;
#if defined(__EMSCRIPTEN__)
  float block[1024 * CHANNELS];
  char *device_id;
#else
  ma_device device;
#endif
} AudioInput;

static void capture_error(AudioInput *in, int status) {
  atomic_store(&in->status, status);
  signal_progress(&in->signal);
}

// A single writer owns the write position. Never advance the read cursor
// from a callback: when full, account for the missing suffix instead.
void scoop_audio_capture(AudioInput *in, const float *data, uint32_t count) {
  if (atomic_load(&in->closing) || atomic_load(&in->paused))
    return;
  if (!data && count) {
    capture_error(in, MA_INVALID_DATA);
    return;
  }
  uint32_t room = ma_pcm_rb_available_write(&in->ring);
  uint32_t limit = count < room ? count : room;
  uint32_t written = 0;
  while (written < limit) {
    uint32_t frames = limit - written;
    void *dst;
    ma_result result = ma_pcm_rb_acquire_write(&in->ring, &frames, &dst);
    if (result != MA_SUCCESS || frames == 0) {
      capture_error(in, result == MA_SUCCESS ? MA_ERROR : result);
      return;
    }
    memcpy(dst, data + (size_t)written * in->channels,
           (size_t)frames * in->channels * sizeof(float));
    result = ma_pcm_rb_commit_write(&in->ring, frames);
    if (result != MA_SUCCESS) {
      capture_error(in, result);
      return;
    }
    written += frames;
  }
  if (written < count) {
    int64_t lost = count - written;
    int64_t previous = atomic_load(&in->dropped);
    atomic_store(&in->dropped,
                 previous > INT64_MAX - lost ? INT64_MAX : previous + lost);
  }
  signal_progress(&in->signal);
}

AudioResult scoop_audio_input_create(int32_t capacity, int32_t channels) {
  if (channels < 1 || channels > CHANNELS || capacity <= 0 ||
      (uint64_t)capacity * channels * sizeof(float) > INT32_MAX)
    return (AudioResult){NULL, MA_OUT_OF_RANGE};
  AudioInput *in = calloc(1, sizeof(*in));
  if (!in)
    return (AudioResult){NULL, MA_OUT_OF_MEMORY};
  in->channels = channels;
  atomic_init(&in->status, MA_SUCCESS);
  atomic_init(&in->closing, false);
  atomic_init(&in->paused, false);
  atomic_init(&in->dropped, 0);
  atomic_init(&in->signal.progress, 0);
  atomic_init(&in->signal.waiters, 0);
  ma_result result = ma_pcm_rb_init(ma_format_f32, (ma_uint32)channels,
                                    (ma_uint32)capacity, NULL, NULL, &in->ring);
  if (result != MA_SUCCESS) {
    free(in);
    return (AudioResult){NULL, result};
  }
  ma_pcm_rb_set_sample_rate(&in->ring, SAMPLE_RATE);
  return (AudioResult){in, MA_SUCCESS};
}

#if defined(__EMSCRIPTEN__)
#include "capture_web.h"
#else
// Device IDs belong to the enumerating context. Copy their significant bytes
// into an opaque key, then match against a fresh snapshot before opening.
typedef struct {
  ma_context context;
  ma_device_info *devices;
  ma_uint32 count;
  char key[2 * sizeof(ma_device_id) + 4];
} InputDevices;

static const char *input_key(InputDevices *list, ma_uint32 index) {
  const ma_device_id *id = &list->devices[index].id;
  size_t size = 0;
  switch (list->context.backend) {
  case ma_backend_wasapi:
    while (size < sizeof(id->wasapi) && id->wasapi[size / sizeof(*id->wasapi)])
      size += sizeof(*id->wasapi);
    break;
  case ma_backend_aaudio:
    size = sizeof(id->aaudio);
    break;
  default: // Core Audio, PulseAudio and ALSA all use a char[256].
    while (size < sizeof(id->coreaudio) && ((const unsigned char *)id)[size])
      ++size;
    break;
  }
  static const char hex[] = "0123456789abcdef";
  list->key[0] = hex[(list->context.backend >> 4) & 15];
  list->key[1] = hex[list->context.backend & 15];
  list->key[2] = '-';
  for (size_t i = 0; i < size; ++i) {
    unsigned char byte = ((const unsigned char *)id)[i];
    list->key[3 + i * 2] = hex[byte >> 4];
    list->key[4 + i * 2] = hex[byte & 15];
  }
  list->key[3 + 2 * size] = 0;
  return list->key;
}

void scoop_audio_inputs_close(InputDevices *list) {
  ma_context_uninit(&list->context);
  free(list);
}

AudioResult scoop_audio_inputs_open(void) {
  InputDevices *list = calloc(1, sizeof(*list));
  if (!list)
    return (AudioResult){NULL, MA_OUT_OF_MEMORY};
  ma_context_config config = audio_context_config();
  ma_result result = ma_context_init(NULL, 0, &config, &list->context);
  if (result != MA_SUCCESS) {
    free(list);
    return (AudioResult){NULL, result};
  }
  result = ma_context_get_devices(&list->context, NULL, NULL, &list->devices,
                                  &list->count);
  if (result != MA_SUCCESS) {
    scoop_audio_inputs_close(list);
    return (AudioResult){NULL, result};
  }
  return (AudioResult){list, MA_SUCCESS};
}

uint32_t scoop_audio_inputs_count(InputDevices *list) { return list->count; }

const char *scoop_audio_inputs_id(InputDevices *list, uint32_t index) {
  return input_key(list, index);
}

const char *scoop_audio_inputs_name(InputDevices *list, uint32_t index) {
  return list->devices[index].name;
}

bool scoop_audio_inputs_default(InputDevices *list, uint32_t index) {
#if defined(__ANDROID__) || defined(MA_APPLE_MOBILE)
  // AAudio reports its unspecified input. Remote I/O reports the active route.
  return list->count == 1 || list->devices[index].isDefault;
#else
  return list->devices[index].isDefault;
#endif
}

static void capture_callback(ma_device *device, void *output, const void *input,
                             ma_uint32 frames) {
  (void)output;
  scoop_audio_capture(device->pUserData, input, frames);
}

static void capture_notify(const ma_device_notification *event) {
  AudioInput *in = event->pDevice->pUserData;
  if (event->type == ma_device_notification_type_stopped &&
      !atomic_load(&in->paused) && !atomic_load(&in->closing))
    capture_error(in, MA_DEVICE_NOT_STARTED);
}

int32_t scoop_audio_input_start(AudioInput *in, const char *id) {
  ma_device_config cfg = ma_device_config_init(ma_device_type_capture);
  cfg.capture.format = ma_format_f32;
  cfg.capture.channels = (ma_uint32)in->channels;
  cfg.sampleRate = SAMPLE_RATE;
  cfg.performanceProfile = ma_performance_profile_low_latency;
  cfg.dataCallback = capture_callback;
  cfg.notificationCallback = capture_notify;
  cfg.pUserData = in;
  ma_context_config context = audio_context_config();
  ma_result result;
  if (!id) {
    result = ma_device_init_ex(NULL, 0, &context, &cfg, &in->device);
  } else {
    AudioResult snapshot = scoop_audio_inputs_open();
    if (snapshot.status != MA_SUCCESS)
      return snapshot.status;
    InputDevices *list = snapshot.pointer;
    result = MA_NO_DEVICE;
    for (ma_uint32 i = 0; i < list->count; ++i) {
      if (strcmp(input_key(list, i), id) == 0) {
        cfg.capture.pDeviceID = &list->devices[i].id;
        result = ma_device_init_ex(&list->context.backend, 1, &context, &cfg,
                                   &in->device);
        break;
      }
    }
    scoop_audio_inputs_close(list);
  }
  if (result != MA_SUCCESS)
    return result;
  in->connected = true;
  return ma_device_start(&in->device);
}

static int32_t set_capture_active(AudioInput *in, bool active) {
  return active ? ma_device_start(&in->device) : ma_device_stop(&in->device);
}

static void disconnect_input(AudioInput *in) {
  if (in->connected)
    ma_device_uninit(&in->device);
}
#endif

static int32_t input_status(AudioInput *in) {
#if !defined(__EMSCRIPTEN__)
  if (in->connected && !atomic_load(&in->paused) &&
      ma_device_get_state(&in->device) == ma_device_state_stopped)
    return MA_DEVICE_NOT_STARTED;
#endif
  return atomic_load(&in->status);
}

int32_t scoop_audio_input_available(AudioInput *in) {
  int32_t result = input_status(in);
  return result == MA_SUCCESS ? (int32_t)ma_pcm_rb_available_read(&in->ring)
                              : result;
}

int64_t scoop_audio_input_dropped(AudioInput *in) {
  int32_t result = input_status(in);
  return result == MA_SUCCESS ? atomic_load(&in->dropped) : result;
}

int32_t scoop_audio_input_pause(AudioInput *in, bool pause) {
  int32_t result = input_status(in);
  if (result != MA_SUCCESS || atomic_load(&in->paused) == pause)
    return result;
  // Publish pause before stopping, and resume only after a successful restart.
  if (pause)
    atomic_store(&in->paused, true);
  if (in->connected)
    result = set_capture_active(in, !pause);
  if (result != MA_SUCCESS)
    capture_error(in, result);
  else
    atomic_store(&in->paused, pause);
  signal_progress(&in->signal);
  return result;
}

int32_t scoop_audio_input_wait(AudioInput *in) {
  int32_t status = MA_SUCCESS;
  atomic_fetch_add(&in->signal.waiters, 1);
  for (;;) {
    uint32_t observed = atomic_load(&in->signal.progress);
    if (atomic_load(&in->closing) || atomic_load(&in->paused))
      break;
    // Recheck device state under the caller's control lock after waking.
    if (input_status(in) != MA_SUCCESS ||
        ma_pcm_rb_available_read(&in->ring) != 0)
      break;
    status = wait_for_progress(&in->signal, observed);
    if (status != MA_SUCCESS)
      break;
  }
  atomic_fetch_sub(&in->signal.waiters, 1);
  return status;
}

int32_t scoop_audio_input_read(AudioInput *in, float *samples, int64_t offset,
                               uint32_t requested) {
  int32_t available = scoop_audio_input_available(in);
  if (available < 0)
    return available;
  uint32_t limit =
      requested < (uint32_t)available ? requested : (uint32_t)available;
  uint32_t read = 0;
  while (read < limit) {
    uint32_t frames = limit - read;
    void *src;
    ma_result result = ma_pcm_rb_acquire_read(&in->ring, &frames, &src);
    if (result != MA_SUCCESS || frames == 0)
      return result == MA_SUCCESS ? MA_ERROR : result;
    memcpy(samples + (offset + read) * in->channels, src,
           (size_t)frames * in->channels * sizeof(float));
    result = ma_pcm_rb_commit_read(&in->ring, frames);
    if (result != MA_SUCCESS)
      return result;
    read += frames;
  }
  return (int32_t)read;
}

void scoop_audio_input_cancel(AudioInput *in) {
  atomic_store(&in->closing, true);
  signal_progress(&in->signal);
}

void scoop_audio_input_destroy(AudioInput *in) {
  disconnect_input(in);
  ma_pcm_rb_uninit(&in->ring);
  free(in);
}
