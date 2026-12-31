#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#if defined(_WIN32) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0602
#endif
#define MA_API static __attribute__((unused))
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#if defined(__APPLE__)
#define MA_ENABLE_COREAUDIO
#define MA_NO_RUNTIME_LINKING
#elif defined(__ANDROID__)
#define MA_ENABLE_AAUDIO
#elif defined(__linux__)
#define MA_ENABLE_PULSEAUDIO
#define MA_ENABLE_ALSA
#elif defined(_WIN32)
#define MA_ENABLE_WASAPI
#elif defined(__EMSCRIPTEN__)
#define MA_ENABLE_WEBAUDIO
#endif
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_ENCODING
#define MA_NO_MP3
#define MA_NO_FLAC
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include <stdatomic.h>
#include <stdbool.h>
#if defined(__APPLE__)
#include <errno.h>
#include <os/os_sync_wait_on_address.h>
#elif defined(__linux__)
#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

#if defined(__ANDROID__)
#include <jni.h>
#include <pthread.h>
#endif

enum { CHANNELS = 2, SAMPLE_RATE = 48000 };

typedef struct {
  void *pointer;
  int32_t status;
} AudioResult;

// One sequence per device clock. A waiter always rechecks its own ring.
typedef struct {
  _Atomic uint32_t progress;
  _Atomic uint32_t waiters;
} AudioSignal;

typedef struct {
  ma_engine engine;
  ma_device device;
  bool has_device;
#if defined(__ANDROID__)
  pid_t activity_thread;
  pthread_t worker;
  pthread_mutex_t lock;
  pthread_cond_t changed;
  _Atomic bool active;
  bool switching;
  bool closing;
#endif
  _Atomic int status;
  AudioSignal signal;
} Output;

typedef struct {
  float *samples;
  ma_uint64 frames;
  size_t references;
} Clip;

typedef struct {
  ma_audio_buffer_ref source;
  ma_sound sound;
  Clip *clip;
} Playback;

const char *scoop_audio_error(int32_t status) {
  return ma_result_description(status);
}

AudioResult scoop_audio_create(void) {
  Output *out = calloc(1, sizeof(*out));
  if (!out)
    return (AudioResult){NULL, MA_OUT_OF_MEMORY};
#if defined(__ANDROID__)
  atomic_init(&out->active, false);
#endif
  atomic_init(&out->status, MA_SUCCESS);
  atomic_init(&out->signal.progress, 0);
  atomic_init(&out->signal.waiters, 0);
  ma_engine_config config = ma_engine_config_init();
  config.noDevice = MA_TRUE;
  config.channels = CHANNELS;
  config.sampleRate = SAMPLE_RATE;
  ma_result result = ma_engine_init(&config, &out->engine);
  if (result != MA_SUCCESS) {
    free(out);
    return (AudioResult){NULL, result};
  }
  return (AudioResult){out, MA_SUCCESS};
}

static void signal_progress(AudioSignal *signal) {
  if (atomic_load(&signal->waiters) != 0) {
    atomic_fetch_add(&signal->progress, 1);
#if defined(__APPLE__)
    os_sync_wake_by_address_all(&signal->progress, sizeof(signal->progress),
                                OS_SYNC_WAKE_BY_ADDRESS_NONE);
#elif defined(__linux__)
    syscall(SYS_futex, &signal->progress, FUTEX_WAKE_PRIVATE, INT_MAX, NULL,
            NULL, 0);
#elif defined(_WIN32)
    WakeByAddressAll(&signal->progress);
#endif
  }
}

// A timeout lets a waiter notice a stopped device even without a callback.
static ma_result wait_for_progress(AudioSignal *signal, uint32_t observed) {
#if defined(__EMSCRIPTEN__)
  // Web Audio runs on the same event thread. The caller must yield.
  (void)signal;
  (void)observed;
  return MA_BUSY;
#elif defined(__APPLE__)
  int result = os_sync_wait_on_address_with_timeout(
      &signal->progress, observed, sizeof(signal->progress),
      OS_SYNC_WAIT_ON_ADDRESS_NONE, OS_CLOCK_MACH_ABSOLUTE_TIME, 250000000);
  if (result < 0 && errno != EINTR && errno != ETIMEDOUT)
    return ma_result_from_errno(errno);
#elif defined(__linux__)
  const struct timespec timeout = {.tv_nsec = 250000000};
  long result = syscall(SYS_futex, &signal->progress, FUTEX_WAIT_PRIVATE,
                        observed, &timeout, NULL, 0);
  if (result < 0 && errno != EAGAIN && errno != EINTR && errno != ETIMEDOUT)
    return ma_result_from_errno(errno);
#elif defined(_WIN32)
  if (!WaitOnAddress(&signal->progress, &observed, sizeof(observed), 250)) {
    DWORD error = GetLastError();
    if (error != ERROR_TIMEOUT)
      return ma_result_from_GetLastError(error);
  }
#endif
  return MA_SUCCESS;
}

int32_t scoop_audio_mix(Output *out, float *samples, uint32_t frames) {
  // An idle graph or a final partial buffer is valid. The graph silences the
  // remaining frames, including the first device buffers before play().
  ma_result result =
      ma_engine_read_pcm_frames(&out->engine, samples, frames, NULL);
  if (result != MA_SUCCESS)
    atomic_store(&out->status, result);
  signal_progress(&out->signal);
  return result;
}

static void render(ma_device *device, void *buffer, const void *input,
                   ma_uint32 frames) {
  (void)input;
  Output *out = device->pUserData;
#if defined(__ANDROID__)
  // Focus loss silences callbacks immediately, even during an AAudio restart.
  if (out->activity_thread && !atomic_load(&out->active)) {
    memset(buffer, 0, (size_t)frames * CHANNELS * sizeof(float));
    return;
  }
#endif
  ma_result result = scoop_audio_mix(out, buffer, frames);
  if (result != MA_SUCCESS)
    memset(buffer, 0, (size_t)frames * CHANNELS * sizeof(float));
}

static void notify(const ma_device_notification *event) {
  Output *out = event->pDevice->pUserData;
#if defined(__ANDROID__)
  // The lifecycle worker owns intentional stops. Check actual route failures
  // in scoop_audio_status, including failures with no stop notification.
  if (out->activity_thread) {
    signal_progress(&out->signal);
    return;
  }
#endif
  if (event->type == ma_device_notification_type_stopped)
    atomic_store(&out->status, MA_DEVICE_NOT_STARTED);
  else if (event->type == ma_device_notification_type_started)
    atomic_store(&out->status, MA_SUCCESS);
  signal_progress(&out->signal);
}

static ma_context_config audio_context_config(void) {
  ma_context_config context = ma_context_config_init();
#if defined(MA_APPLE_MOBILE)
  // The host owns the process-wide AVAudioSession, including its lifetime.
  context.coreaudio.sessionCategory = ma_ios_session_category_none;
  context.coreaudio.noAudioSessionActivate = MA_TRUE;
  context.coreaudio.noAudioSessionDeactivate = MA_TRUE;
#endif
  return context;
}

int32_t scoop_audio_start(Output *out) {
  ma_device_config config = ma_device_config_init(ma_device_type_playback);
  config.playback.format = ma_format_f32;
  config.playback.channels = CHANNELS;
  config.sampleRate = SAMPLE_RATE;
  config.performanceProfile = ma_performance_profile_low_latency;
  config.dataCallback = render;
  config.notificationCallback = notify;
  config.pUserData = out;
  ma_context_config context = audio_context_config();
  ma_result result =
      ma_device_init_ex(NULL, 0, &context, &config, &out->device);
  if (result != MA_SUCCESS)
    return result;
  out->has_device = true;
  return ma_device_start(&out->device);
}

static int32_t device_status(Output *out) {
  // A failed device switch can also leave the backend stopped.
  if (out->has_device &&
      ma_device_get_state(&out->device) == ma_device_state_stopped)
    return MA_DEVICE_NOT_STARTED;
  return atomic_load(&out->status);
}

int32_t scoop_audio_status(Output *out) {
#if defined(__ANDROID__)
  if (out->activity_thread) {
    pthread_mutex_lock(&out->lock);
    int32_t result = (out->switching || out->closing)
                         ? atomic_load(&out->status)
                         : device_status(out);
    pthread_mutex_unlock(&out->lock);
    return result;
  }
#endif
  return device_status(out);
}

static void disconnect_device(Output *out) {
  if (out->has_device) {
    ma_device_uninit(&out->device);
    out->has_device = false;
  }
}

#if defined(__ANDROID__)
// Never hold the lock during a potentially slow AAudio transition. The
// looper updates only the latest intent; the realtime callback never locks.
static void *device_worker(void *context) {
  Output *out = context;
  pthread_mutex_lock(&out->lock);
  while (!out->closing) {
    bool active = atomic_load(&out->active);
    if (active == out->has_device) {
      pthread_cond_wait(&out->changed, &out->lock);
      continue;
    }
    out->switching = true;
    pthread_mutex_unlock(&out->lock);
    int32_t result = active ? scoop_audio_start(out) : MA_SUCCESS;
    if (!active || result != MA_SUCCESS)
      disconnect_device(out);
    pthread_mutex_lock(&out->lock);
    if (result != MA_SUCCESS) {
      atomic_store(&out->active, false);
      atomic_store(&out->status, result);
    }
    out->switching = false;
    signal_progress(&out->signal);
  }
  pthread_mutex_unlock(&out->lock);
  disconnect_device(out);
  return NULL;
}

// Activity and focus callbacks are serialized on the Android main looper.
static jboolean set_output(JNIEnv *env, jclass type, jlong handle,
                           jboolean active, jboolean destroyed) {
  (void)env;
  (void)type;
  Output *out = (Output *)(uintptr_t)handle;
  pthread_mutex_lock(&out->lock);
  if (destroyed) {
    out->closing = true;
    atomic_store(&out->status, MA_DEVICE_NOT_STARTED);
  }
  bool ready = atomic_load(&out->status) == MA_SUCCESS;
  atomic_store(&out->active, active && ready);
  pthread_cond_signal(&out->changed);
  pthread_mutex_unlock(&out->lock);
  signal_progress(&out->signal);
  return ready;
}

int64_t scoop_audio_android_bind(Output *out, JNIEnv *env, jclass type) {
  const JNINativeMethod method = {"setOutput", "(JZZ)Z", (void *)set_output};
  if ((*env)->RegisterNatives(env, type, &method, 1) != JNI_OK)
    return 0;
  if (pthread_mutex_init(&out->lock, NULL) != 0)
    return 0;
  if (pthread_cond_init(&out->changed, NULL) != 0) {
    pthread_mutex_destroy(&out->lock);
    return 0;
  }
  out->activity_thread = gettid();
  if (pthread_create(&out->worker, NULL, device_worker, out) != 0) {
    out->activity_thread = 0;
    pthread_cond_destroy(&out->changed);
    pthread_mutex_destroy(&out->lock);
    return 0;
  }
  return (int64_t)(uintptr_t)out;
}
#endif

void scoop_audio_disconnect(Output *out) {
#if defined(__ANDROID__)
  if (out->activity_thread) {
    pthread_mutex_lock(&out->lock);
    out->closing = true;
    atomic_store(&out->active, false);
    pthread_cond_signal(&out->changed);
    pthread_mutex_unlock(&out->lock);
    pthread_join(out->worker, NULL);
    pthread_cond_destroy(&out->changed);
    pthread_mutex_destroy(&out->lock);
    return;
  }
#endif
  disconnect_device(out);
}

void scoop_audio_destroy(Output *out) {
  ma_engine_uninit(&out->engine);
  free(out);
}

// The WAV decoder accepts short reads at EOF. Check the RIFF bounds before
// letting it decode, so a truncated asset cannot become a shorter clip.
static bool complete_wave(const uint8_t *bytes, size_t size) {
  if (size < 12 || memcmp(bytes, "RIFF", 4) || memcmp(bytes + 8, "WAVE", 4))
    return false;
  uint32_t payload = ma_dr_wav_bytes_to_u32(bytes + 4);
  if (payload < 4 || payload > size - 8)
    return false;
  size_t end = 8 + (size_t)payload;
  uint16_t alignment = 0;
  for (size_t at = 12; end - at >= 8;) {
    const uint8_t *chunk = bytes + at;
    size_t length = ma_dr_wav_bytes_to_u32(chunk + 4);
    at += 8;
    if (length > end - at)
      return false;
    if (!memcmp(chunk, "fmt ", 4) && length >= 16 &&
        ma_dr_wav_bytes_to_u16(bytes + at) == 1)
      alignment = ma_dr_wav_bytes_to_u16(bytes + at + 12);
    if (!memcmp(chunk, "data", 4))
      return length > 0 && (!alignment || length % alignment == 0);
    if (length == end - at)
      break;
    at += length + (length & 1);
  }
  return false;
}

AudioResult scoop_audio_load(const uint8_t *bytes, int64_t size) {
  if (size < 0 || (uint64_t)size > SIZE_MAX ||
      !complete_wave(bytes, (size_t)size))
    return (AudioResult){NULL, MA_INVALID_FILE};
  Clip *clip = calloc(1, sizeof(*clip));
  if (!clip)
    return (AudioResult){NULL, MA_OUT_OF_MEMORY};
  ma_decoder_config config =
      ma_decoder_config_init(ma_format_f32, CHANNELS, SAMPLE_RATE);
  config.encodingFormat = ma_encoding_format_wav;
  void *pcm = NULL;
  ma_result result =
      ma_decode_memory(bytes, (size_t)size, &config, &clip->frames, &pcm);
  if (result != MA_SUCCESS || clip->frames == 0) {
    ma_free(pcm, NULL);
    free(clip);
    return (AudioResult){NULL, result == MA_SUCCESS ? MA_INVALID_FILE : result};
  }
  clip->samples = pcm;
  clip->references = 1;
  return (AudioResult){clip, MA_SUCCESS};
}

void scoop_audio_release_clip(Clip *clip) {
  if (--clip->references == 0) {
    ma_free(clip->samples, NULL);
    free(clip);
  }
}

AudioResult scoop_audio_play(Output *out, Clip *clip, double volume) {
  Playback *play = calloc(1, sizeof(*play));
  if (!play)
    return (AudioResult){NULL, MA_OUT_OF_MEMORY};
  ma_result result = ma_audio_buffer_ref_init(
      ma_format_f32, CHANNELS, clip->samples, clip->frames, &play->source);
  if (result != MA_SUCCESS)
    goto fail;
  play->source.sampleRate = SAMPLE_RATE;
  result = ma_sound_init_from_data_source(&out->engine, &play->source,
                                          MA_SOUND_FLAG_NO_SPATIALIZATION |
                                              MA_SOUND_FLAG_NO_PITCH,
                                          NULL, &play->sound);
  if (result == MA_SUCCESS) {
    ma_sound_set_volume(&play->sound, (float)volume);
    result = ma_sound_start(&play->sound);
    if (result == MA_SUCCESS) {
      play->clip = clip;
      ++clip->references;
      return (AudioResult){play, MA_SUCCESS};
    }
    ma_sound_uninit(&play->sound);
  }
  ma_audio_buffer_ref_uninit(&play->source);
fail:
  free(play);
  return (AudioResult){NULL, result};
}

bool scoop_audio_ended(Playback *play) { return ma_sound_at_end(&play->sound); }

void scoop_audio_set_paused(Playback *play, bool paused) {
  // Change only node state. ma_sound_start also rewinds a sound that just
  // reached EOF on the device thread, which is not the semantics of resume.
  ma_node_set_state(&play->sound,
                    paused ? ma_node_state_stopped : ma_node_state_started);
}

void scoop_audio_release_playback(Playback *play) {
  ma_sound_uninit(&play->sound);
  ma_audio_buffer_ref_uninit(&play->source);
  scoop_audio_release_clip(play->clip);
  free(play);
}

typedef struct {
  Output *output;
  ma_pcm_rb ring;
  ma_data_source_node node;
  int64_t submitted; // Serialized with control-side progress queries.
  _Atomic bool closing;
} PcmStream;

AudioResult scoop_audio_stream_open(Output *out, int32_t capacity) {
  // miniaudio computes the byte size in a uint32_t and uses one bit for wrap.
  if (capacity <= 0 ||
      (uint64_t)capacity * CHANNELS * sizeof(float) > INT32_MAX)
    return (AudioResult){NULL, MA_OUT_OF_RANGE};
  PcmStream *stream = calloc(1, sizeof(*stream));
  if (!stream)
    return (AudioResult){NULL, MA_OUT_OF_MEMORY};
  atomic_init(&stream->closing, false);
  stream->output = out;
  ma_result result = ma_pcm_rb_init(
      ma_format_f32, CHANNELS, (ma_uint32)capacity, NULL, NULL, &stream->ring);
  if (result == MA_SUCCESS) {
    // The ring's built-in data source pads underruns without declaring EOF.
    ma_pcm_rb_set_sample_rate(&stream->ring, SAMPLE_RATE);
    // A direct graph node reads exactly the frames requested by this mix.
    ma_data_source_node_config config =
        ma_data_source_node_config_init(&stream->ring);
    result = ma_data_source_node_init(ma_engine_get_node_graph(&out->engine),
                                      &config, NULL, &stream->node);
    if (result == MA_SUCCESS) {
      result = ma_node_attach_output_bus(
          &stream->node, 0, ma_engine_get_endpoint(&out->engine), 0);
      if (result == MA_SUCCESS)
        return (AudioResult){stream, MA_SUCCESS};
      ma_data_source_node_uninit(&stream->node, NULL);
    }
    ma_pcm_rb_uninit(&stream->ring);
  }
  free(stream);
  return (AudioResult){NULL, result};
}

int32_t scoop_audio_stream_write(PcmStream *stream, const float *samples,
                                 int64_t offset, uint32_t count) {
  int32_t status = scoop_audio_status(stream->output);
  if (status != MA_SUCCESS)
    return status;
  uint32_t room = ma_pcm_rb_available_write(&stream->ring);
  uint32_t limit = count < room ? count : room;
  if (INT64_MAX - stream->submitted < limit)
    return MA_OUT_OF_RANGE;
  uint32_t written = 0;
  while (written < limit) {
    uint32_t frames = limit - written;
    void *dst;
    ma_result result = ma_pcm_rb_acquire_write(&stream->ring, &frames, &dst);
    if (result != MA_SUCCESS)
      return result;
    memcpy(dst, samples + (offset + written) * CHANNELS,
           frames * CHANNELS * sizeof(float));
    result = ma_pcm_rb_commit_write(&stream->ring, frames);
    if (result != MA_SUCCESS)
      return result;
    stream->submitted += frames;
    written += frames;
  }
  return (int32_t)written;
}

int32_t scoop_audio_stream_writable(PcmStream *stream) {
  int32_t status = scoop_audio_status(stream->output);
  if (status != MA_SUCCESS)
    return status;
  return (int32_t)ma_pcm_rb_available_write(&stream->ring);
}

int64_t scoop_audio_stream_consumed(PcmStream *stream) {
  int32_t status = scoop_audio_status(stream->output);
  if (status != MA_SUCCESS)
    return status;
  return stream->submitted - ma_pcm_rb_available_read(&stream->ring);
}

int32_t scoop_audio_stream_set_paused(PcmStream *stream, bool paused) {
  int32_t status = scoop_audio_status(stream->output);
  if (status != MA_SUCCESS)
    return status;
  return ma_node_set_state(&stream->node, paused ? ma_node_state_stopped
                                                 : ma_node_state_started);
}

int32_t scoop_audio_stream_wait(PcmStream *stream, bool drain) {
  Output *out = stream->output;
  int32_t status = MA_SUCCESS;
  atomic_fetch_add(&out->signal.waiters, 1);
  for (;;) {
    // Snapshot before checking the predicate, so progress before parking is
    // visible.
    uint32_t observed = atomic_load(&out->signal.progress);
    if (atomic_load(&stream->closing))
      break;
    status = scoop_audio_status(out);
    if (status != MA_SUCCESS ||
        (drain ? ma_pcm_rb_available_read(&stream->ring) == 0
               : ma_pcm_rb_available_write(&stream->ring) != 0))
      break;
#if defined(__ANDROID__)
    // A blocking write/drain here could prevent the focus callback itself.
    if (out->activity_thread && gettid() == out->activity_thread) {
      status = MA_BUSY;
      break;
    }
#endif
    status = wait_for_progress(&out->signal, observed);
    if (status != MA_SUCCESS)
      break;
  }
  atomic_fetch_sub(&out->signal.waiters, 1);
  return status;
}

void scoop_audio_stream_cancel(PcmStream *stream) {
  atomic_store(&stream->closing, true);
  signal_progress(&stream->output->signal);
}

void scoop_audio_stream_destroy(PcmStream *stream) {
  ma_data_source_node_uninit(&stream->node, NULL);
  ma_pcm_rb_uninit(&stream->ring);
  free(stream);
}

#include "capture.h"
