package org.scooplang.audioprobe;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Intent;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Log;
import android.widget.TextView;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;

/** Run with am instrument. The main thread owns every call into the Scoop session. */
public final class AudioProbe extends Instrumentation {
    private static native String invoke(Activity host, String operation);

    public static final class Host extends Activity {
        String initial;

        @Override
        protected void onCreate(Bundle saved) {
            super.onCreate(saved);
            System.loadLibrary("audio_bridge");
            initial = invoke(this, "create");
            TextView label = new TextView(this);
            label.setText("Scoop Audio • Silent PCM");
            setContentView(label);
        }
    }

    // A second, opaque Activity drives real pause/stop and resume callbacks.
    public static final class Cover extends Activity {}

    private Host host;
    private final StringBuilder report = new StringBuilder();

    private String call(String operation) {
        // Detect a write or drain accidentally blocking the Activity's main thread.
        FutureTask<String> task = new FutureTask<>(() -> invoke(host, operation));
        host.runOnUiThread(task);
        try {
            String value = task.get(5, TimeUnit.SECONDS);
            if (value == null) throw new AssertionError("Scoop failed: " + operation);
            return value;
        } catch (Exception error) {
            throw new AssertionError("Main-thread call failed: " + operation, error);
        }
    }

    private static void expect(String wanted, String actual) {
        if (!wanted.equals(actual)) throw new AssertionError("Expected " + wanted + ", got " + actual);
    }

    private void await(String state) {
        long deadline = SystemClock.uptimeMillis() + 5000;
        while (SystemClock.uptimeMillis() < deadline) {
            if (state.equals(call("state"))) return;
            SystemClock.sleep(20);
        }
        expect(state, call("state"));
    }

    private void playing() {
        await("Focused");
        long before = Long.parseLong(call("frames"));
        call("fill");
        long deadline = SystemClock.uptimeMillis() + 5000;
        while (SystemClock.uptimeMillis() < deadline) {
            if (Long.parseLong(call("frames")) > before) return;
            SystemClock.sleep(20);
        }
        throw new AssertionError("AAudio did not consume queued frames");
    }

    private void quiet(String state) {
        await(state);
        call("fill");
        String before = call("frames");
        expect("ok", call("backpressure"));
        SystemClock.sleep(200);
        expect(state, call("state"));
        expect(before, call("frames"));
    }

    private Activity launch(Class<? extends Activity> type) {
        return startActivitySync(new Intent(getTargetContext(), type)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
    }

    private void background(String state) {
        Activity cover = launch(Cover.class);
        quiet(state);
        runOnMainSync(cover::finish);
    }

    private void interrupt(int gain, String state) {
        AudioManager manager = host.getSystemService(AudioManager.class);
        AudioFocusRequest other = new AudioFocusRequest.Builder(gain)
                .setOnAudioFocusChangeListener(change -> {}).build();
        if (manager.requestAudioFocus(other) != AudioManager.AUDIOFOCUS_REQUEST_GRANTED) {
            throw new AssertionError("Competing audio focus request denied");
        }
        try {
            quiet(state);
        } finally {
            manager.abandonAudioFocusRequest(other);
        }
    }

    private void exercise() {
        host = (Host) launch(Host.class);
        expect("Background", host.initial);
        playing();
        background("Background");
        playing();
        report.append("Foreground playback, background suspension and main-thread write/drain checks passed\n");

        call("pause");
        background("Background");
        quiet("Focused");
        call("resume");
        playing();
        report.append("Manual pause survived a foreground transition\n");

        interrupt(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT, "Waiting");
        playing();
        interrupt(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK, "Waiting");
        playing();
        interrupt(AudioManager.AUDIOFOCUS_GAIN, "Inactive");
        quiet("Inactive");
        expect("granted", call("request"));
        playing();
        report.append("Transient, duck and permanent audio focus losses passed\n");

        call("abandon");
        background("Inactive");
        quiet("Inactive");
        expect("granted", call("request"));
        playing();
        report.append("Explicit abandon and reacquisition passed\n");

        runOnMainSync(host::finish);
        await("Destroyed");
        expect("denied", call("request"));
        expect("ok", call("close"));
        expect("Destroyed", call("state"));
        report.append("Activity destruction and stream cleanup passed\n");

        host = (Host) launch(Host.class);
        expect("Background", host.initial);
        playing();
        for (int i = 0; i < 5; ++i) {
            call("abandon");
            expect("granted", call("request"));
        }
        playing();
        expect("ok", call("closeOutput"));
        expect("Destroyed", call("state"));
        expect("denied", call("request"));
        runOnMainSync(host::finish);
        expect("ok", call("close"));
        report.append("New Activity, rapid reacquisition and output close passed\n");
    }

    @Override
    public void onCreate(Bundle arguments) {
        super.onCreate(arguments);
        start();
    }

    @Override
    public void onStart() {
        Bundle results = new Bundle();
        int code = Activity.RESULT_OK;
        try {
            exercise();
        } catch (Throwable failure) {
            code = Activity.RESULT_CANCELED;
            report.append(Log.getStackTraceString(failure));
        }
        results.putString("stream", "\n" + report);
        finish(code, results);
    }
}
