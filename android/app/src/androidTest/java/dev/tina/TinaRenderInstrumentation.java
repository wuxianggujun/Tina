package dev.tina;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.res.Configuration;
import android.os.Bundle;
import android.os.SystemClock;

/** Opt-in device test for the non-black telemetry scene. Run each policy in a new process. */
public final class TinaRenderInstrumentation extends Instrumentation {
    private Bundle options;
    private volatile TinaActivity resumed;
    private volatile int resumes;

    @Override public void onCreate(Bundle args) {
        options = args == null ? new Bundle() : args;
        start();
    }

    @Override public void callActivityOnResume(Activity activity) {
        super.callActivityOnResume(activity);
        if (activity instanceof TinaActivity) {
            resumed = (TinaActivity) activity;
            ++resumes;
        }
    }

    private void awaitSamples(int minResume, int orientation, boolean pixels) {
        final long end = SystemClock.elapsedRealtime() + 25000;
        while (SystemClock.elapsedRealtime() < end) {
            final TinaActivity current = resumed;
            if (resumes >= minResume && current != null && !current.isDestroyed()
                    && (orientation == 0 || current.getResources().getConfiguration().orientation == orientation)) {
                final TinaFrameProbe probe = current.frameProbe();
                if (probe != null && probe.completedWindows() >= (pixels ? 1 : 4)
                        && (!pixels || probe.positiveSamples() >= 2)) return;
            }
            SystemClock.sleep(50);
        }
        throw new AssertionError("Missing frames or non-black samples, resumes=" + resumes);
    }

    @Override public void onStart() {
        Bundle result = new Bundle();
        int code = Activity.RESULT_CANCELED;
        try {
            int frames = Integer.parseInt(options.getString("frames", "1"));
            if (frames != 1 && frames != 2) throw new IllegalArgumentException("Expected one or two frames");
            boolean pixels = Boolean.parseBoolean(options.getString("pixels", "false"));
            Intent launch = new Intent(getTargetContext(), TinaActivity.class)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                    .putExtra("tina.vulkan", true).putExtra("tina.vulkanFrames", frames)
                    .putExtra("tina.probeHz", Integer.parseInt(options.getString("hz", "120")))
                    .putExtra("tina.probePixels", pixels);
            startActivitySync(launch);
            awaitSamples(1, 0, pixels);
            if (pixels) {
                // Exercise an actual surface loss and return without changing device settings.
                int before = resumes;
                runOnMainSync(() -> resumed.moveTaskToBack(true));
                SystemClock.sleep(1000);
                getTargetContext().startActivity(launch);
                awaitSamples(before + 1, 0, true);
                result.putString("resume", "sampled");
                int initial = resumed.getResources().getConfiguration().orientation;
                boolean portrait = initial == Configuration.ORIENTATION_PORTRAIT;
                runOnMainSync(() -> {
                    resumed.frameProbe().reset();
                    resumed.setRequestedOrientation(portrait ? ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
                                                            : ActivityInfo.SCREEN_ORIENTATION_PORTRAIT);
                });
                awaitSamples(1, portrait ? Configuration.ORIENTATION_LANDSCAPE : Configuration.ORIENTATION_PORTRAIT, true);
                result.putString("rotation", "sampled");
            }
            result.putString("probe", pixels ? "non-black surface samples" : "four frame windows");
            code = Activity.RESULT_OK;
        } catch (RuntimeException | AssertionError failure) {
            result.putString("error", failure.toString());
        } finally {
            if (resumed != null) runOnMainSync(() -> resumed.finishAndRemoveTask());
            finish(code, result);
        }
    }
}
