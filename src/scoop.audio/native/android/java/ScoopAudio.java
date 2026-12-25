package org.scooplang.audio;

import android.app.Activity;
import android.app.Application;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;

/**
 * One foreground playback session. All calls are serialized on the main
 * looper.
 */
public final class ScoopAudio
    implements Application.ActivityLifecycleCallbacks {
  // Mirrors AndroidAudioState in android/session.scoop.
  private static final int BACKGROUND = 0;
  private static final int WAITING = 1;
  private static final int FOCUSED = 2;
  private static final int INACTIVE = 3;
  private static final int DESTROYED = 4;

  private static native boolean setOutput(long output, boolean active,
                                          boolean destroyed);

  private Activity activity;
  private AudioManager manager;
  private long output;
  private boolean resumed;
  private int state = BACKGROUND;
  private Request current;

  private ScoopAudio(Object host) {
    if (Looper.myLooper() != Looper.getMainLooper())
      throw new IllegalStateException("Open Android audio on the main thread");
    Object context = host instanceof View ? ((View)host).getContext() : host;
    if (!(context instanceof Activity))
      throw new IllegalArgumentException("Expected an Activity or its View");
    activity = (Activity)context;
    if (activity.isDestroyed() || activity.isFinishing())
      throw new IllegalStateException("Activity has ended");
    manager = activity.getSystemService(AudioManager.class);
  }

  // Called only after the Scoop output owns the reference used to detach us.
  private void bind(long handle, boolean foreground) {
    output = handle;
    activity.registerActivityLifecycleCallbacks(this);
    resumed = foreground;
    requestFocus();
  }

  private int state() { return state; }

  // Each acquisition gets a distinct listener. A late gain from a previous
  // foreground interval must not reactivate this or a subsequent request.
  private final class Request
      implements AudioManager.OnAudioFocusChangeListener {
    final AudioFocusRequest focus =
        new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
            .setAudioAttributes(
                new AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                    .build())
            .setAcceptsDelayedFocusGain(true)
            .setWillPauseWhenDucked(true)
            .setOnAudioFocusChangeListener(this,
                                           new Handler(Looper.getMainLooper()))
            .build();

    @Override
    public void onAudioFocusChange(int change) {
      if (current != this)
        return;
      switch (change) {
      case AudioManager.AUDIOFOCUS_GAIN:
        if (setOutput(output, true, false))
          state = FOCUSED;
        else
          abandonFocus();
        break;
      case AudioManager.AUDIOFOCUS_LOSS_TRANSIENT:
      case AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK:
        state = WAITING;
        setOutput(output, false, false);
        break;
      case AudioManager.AUDIOFOCUS_LOSS:
        abandonFocus();
        break;
      }
    }
  }

  private boolean requestFocus() {
    if (state == DESTROYED)
      return false;
    if (!resumed) {
      state = BACKGROUND;
      return false;
    }
    if (current != null)
      return state == FOCUSED;
    current = new Request();
    state = WAITING;
    int result;
    try {
      result = manager.requestAudioFocus(current.focus);
    } catch (RuntimeException unavailable) {
      result = AudioManager.AUDIOFOCUS_REQUEST_FAILED;
    }
    if (result == AudioManager.AUDIOFOCUS_REQUEST_GRANTED)
      current.onAudioFocusChange(AudioManager.AUDIOFOCUS_GAIN);
    else if (result != AudioManager.AUDIOFOCUS_REQUEST_DELAYED)
      release(INACTIVE);
    return state == FOCUSED;
  }

  private void release(int next) {
    Request previous = current;
    current = null;
    state = next;
    long handle = output;
    if (next == DESTROYED)
      output = 0;
    if (handle != 0)
      setOutput(handle, false, next == DESTROYED);
    if (previous != null) {
      try {
        manager.abandonAudioFocusRequest(previous.focus);
      } catch (RuntimeException unavailable) {
        // The service can disappear during teardown. The listener is retired.
      }
    }
  }

  private void abandonFocus() {
    if (state != DESTROYED)
      release(INACTIVE);
  }

  private void close() {
    if (state == DESTROYED)
      return;
    release(DESTROYED);
    activity.unregisterActivityLifecycleCallbacks(this);
    activity = null;
    manager = null;
  }

  @Override
  public void onActivityResumed(Activity owner) {
    resumed = true;
    if (state == BACKGROUND)
      requestFocus();
  }

  @Override
  public void onActivityPaused(Activity owner) {
    resumed = false;
    if (state == FOCUSED || state == WAITING)
      release(BACKGROUND);
  }

  @Override
  public void onActivityDestroyed(Activity owner) {
    close();
  }

  @Override
  public void onActivityCreated(Activity owner, Bundle saved) {}
  @Override
  public void onActivityStarted(Activity owner) {}
  @Override
  public void onActivityStopped(Activity owner) {
    onActivityPaused(owner);
  }
  @Override
  public void onActivitySaveInstanceState(Activity owner, Bundle saved) {}
}
