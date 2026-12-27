package dev.tina;

import android.graphics.Bitmap;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.PixelCopy;
import android.view.SurfaceView;

import java.util.Arrays;
import java.util.Locale;

/** Opt-in presentation diagnostics. Normal launches do no readbacks or timing work. */
final class TinaFrameProbe {
    private static final int WINDOW = 120;
    private final long[] intervals = new long[WINDOW];
    private final long[] ticks = new long[WINDOW];
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Bitmap sample;
    private boolean pending;
    private int epoch;
    private int width, height, frames, count;
    private long previousNanos;
    private volatile int completedWindows;
    private volatile int positiveSamples;

    int completedWindows() { return completedWindows; }
    int positiveSamples() { return positiveSamples; }

    TinaFrameProbe(boolean pixels) {
        sample = pixels ? Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888) : null;
    }

    void reset() {
        ++epoch;
        frames = count = 0;
        completedWindows = positiveSamples = 0;
        previousNanos = 0;
    }

    void sample(SurfaceView view, long frameNanos, long tickNanos) {
        if (view.getWidth() != width || view.getHeight() != height) {
            reset();
            width = view.getWidth();
            height = view.getHeight();
        }
        ++frames;
        if (previousNanos != 0 && frameNanos > previousNanos) {
            intervals[count] = frameNanos - previousNanos;
            ticks[count++] = tickNanos;
            if (count == WINDOW) {
                Arrays.sort(intervals);
                Arrays.sort(ticks);
                final float hz = view.getDisplay() == null ? 0 : view.getDisplay().getRefreshRate();
                Log.i("Tina", String.format(Locale.ROOT,
                        "frameProbe epoch=%d frame=%d hz=%.1f intervalP50Ms=%.3f intervalP95Ms=%.3f tickP50Ms=%.3f tickP95Ms=%.3f pixels=%b",
                        epoch, frames, hz, intervals[59] / 1e6, intervals[113] / 1e6,
                        ticks[59] / 1e6, ticks[113] / 1e6, sample != null));
                count = 0;
                ++completedWindows;
            }
        }
        previousNanos = frameNanos;
        if (sample == null || pending || (frames != 1 && frames != 6 && frames != 30 && frames % WINDOW != 0)) return;
        final int sampledFrame = frames;
        final int sampledEpoch = epoch;
        pending = true;
        try {
            PixelCopy.request(view, sample, result -> {
                pending = false;
                if (sampledEpoch != epoch) return;
                if (result != PixelCopy.SUCCESS) {
                    Log.w("Tina", "surfaceProbe frame=" + sampledFrame + " pixelCopyError=" + result);
                    return;
                }
                int lit = 0;
                for (int y = 0; y < sample.getHeight(); ++y) {
                    for (int x = 0; x < sample.getWidth(); ++x) {
                        if ((sample.getPixel(x, y) & 0x00f8f8f8) != 0) ++lit;
                    }
                }
                Log.i("Tina", "surfaceProbe epoch=" + epoch + " frame=" + sampledFrame + " litPixels=" + lit + "/4096");
                if (lit > 0) ++positiveSamples;
            }, handler);
        } catch (IllegalArgumentException unavailable) {
            pending = false;
            Log.w("Tina", "surfaceProbe frame=" + sampledFrame + " surface unavailable");
        }
    }
}
