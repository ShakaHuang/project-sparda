package com.shakahuang.dmc5recomp;

import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.os.BatteryManager;
import android.os.SystemClock;
import android.util.TypedValue;
import android.view.View;

import java.io.File;
import java.io.FileInputStream;
import java.util.Locale;

/** Performance strip at the top centre, drawn by Android at panel resolution, so the render
 *  resolution never scales it. Samples twice a second on the UI thread; the game's render
 *  and present threads are not involved. Never takes touches. */
final class HudStrip extends View implements SharedPreferences.OnSharedPreferenceChangeListener {
    private static final int PERIOD_MS = 500;
    private final SharedPreferences prefs;
    private final Paint panel = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path shape = new Path();
    private final RectF rect = new RectF();
    private final String[] cols = new String[4];
    private int count, wanted;
    private final float pad, gap, radius;
    private final int height;
    private final int cores = Math.max(1, Runtime.getRuntime().availableProcessors());
    private final File gpuClock = findGpuClock();
    private final byte[] buf = new byte[32];
    private long lastWall, lastCpu;
    private float tempC = Float.NaN;
    private int ticks;
    private boolean enabled, ticking;

    HudStrip(Context c, SharedPreferences prefs, boolean enabled) {
        super(c);
        this.prefs = prefs;
        this.enabled = enabled;
        pad = dp(7);
        gap = dp(6);
        radius = dp(7);
        height = Math.round(dp(17));
        panel.setColor(0x99000000);
        text.setColor(0xFFFFFFFF);
        text.setTextSize(dp(10));              // dp, not sp: a fixed size on screen
        text.setFontFeatureSettings("tnum");   // equal-width digits: the strip does not jitter
        setFocusable(false);
        setClickable(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        setVisibility(enabled ? VISIBLE : GONE);
    }

    private float dp(float v) {
        return TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            sample();
            postDelayed(this, PERIOD_MS);
        }
    };

    private void sample() {
        int n = 0;
        long wall = SystemClock.elapsedRealtime(), cpu = android.os.Process.getElapsedCpuTime();
        if (lastWall != 0 && wall > lastWall) {
            /* this app's CPU time as a share of all cores (/proc/stat is closed to apps) */
            long pct = Math.round(100.0 * (cpu - lastCpu) / ((wall - lastWall) * cores));
            cols[n++] = "CPU: " + Math.max(0, Math.min(100, pct)) + "%";
        }
        lastWall = wall;
        lastCpu = cpu;
        int mhz = readMhz(gpuClock);
        if (mhz > 0) cols[n++] = "GPU: " + mhz + "MHz";
        int fps10 = 0;
        try { fps10 = Dmc5Activity.nativeGetFpsTenths(); } catch (Throwable ignored) { }
        cols[n++] = String.format(Locale.US, "FPS: %.1f", fps10 / 10.0f);
        if (ticks++ % 4 == 0) tempC = batteryTemp();
        if (!Float.isNaN(tempC)) cols[n++] = String.format(Locale.US, "%.1f\u00B0C", tempC);
        count = n;
        float w = 2 * pad + gap * (n - 1);
        for (int i = 0; i < n; i++) w += text.measureText(cols[i]);
        int width = (int) Math.ceil(w);
        if (width != wanted) { wanted = width; requestLayout(); }
        invalidate();
    }

    /** Battery sensor: the only temperature in degrees a normal app can read through a public API. */
    private float batteryTemp() {
        Intent i = getContext().registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        int t = i == null ? Integer.MIN_VALUE : i.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Integer.MIN_VALUE);
        return t == Integer.MIN_VALUE || t <= 0 ? Float.NaN : t / 10f;
    }

    /** Looked up once. Null (column hidden) when the vendor keeps the GPU clock closed to apps. */
    private File findGpuClock() {
        String[] known = {
            "/sys/class/kgsl/kgsl-3d0/gpuclk",
            "/sys/class/kgsl/kgsl-3d0/devfreq/cur_freq",
            "/sys/class/misc/mali0/device/devfreq/13000000.mali/cur_freq",
            "/sys/class/devfreq/13000000.mali/cur_freq",
        };
        byte[] tmp = new byte[32];
        for (String s : known) if (readMhz(new File(s), tmp) > 0) return new File(s);
        File[] all = new File("/sys/class/devfreq").listFiles();
        if (all != null) for (File d : all) {
            String name = d.getName().toLowerCase(Locale.US);
            if (!name.contains("mali") && !name.contains("gpu")) continue;
            File f = new File(d, "cur_freq");
            if (readMhz(f, tmp) > 0) return f;
        }
        return null;
    }

    private int readMhz(File f) { return f == null ? 0 : readMhz(f, buf); }

    private static int readMhz(File f, byte[] into) {
        try (FileInputStream in = new FileInputStream(f)) {
            int n = in.read(into);
            long hz = 0;
            for (int i = 0; i < n && into[i] >= '0' && into[i] <= '9'; i++) hz = hz * 10 + into[i] - '0';
            long mhz = hz / 1_000_000L;
            return mhz >= 50 && mhz <= 4000 ? (int) mhz : 0;
        } catch (Exception e) {
            return 0;
        }
    }

    @Override protected void onMeasure(int w, int h) {
        setMeasuredDimension(wanted, height);
    }

    @Override protected void onDraw(Canvas cv) {
        if (count == 0) return;
        rect.set(0, 0, getWidth(), getHeight());
        shape.rewind();
        shape.addRoundRect(rect, new float[]{0, 0, 0, 0, radius, radius, radius, radius}, Path.Direction.CW);
        cv.drawPath(shape, panel);
        Paint.FontMetrics fm = text.getFontMetrics();
        float y = (getHeight() - fm.ascent - fm.descent) / 2f, x = pad;
        for (int i = 0; i < count; i++) {
            cv.drawText(cols[i], x, y, text);
            x += text.measureText(cols[i]) + gap;
        }
    }

    private void update() {
        boolean run = enabled && isAttachedToWindow() && getWindowVisibility() == VISIBLE;
        if (run == ticking) return;
        ticking = run;
        removeCallbacks(tick);
        if (run) { lastWall = 0; ticks = 0; post(tick); }
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        prefs.registerOnSharedPreferenceChangeListener(this);
        update();
    }

    @Override protected void onDetachedFromWindow() {
        prefs.unregisterOnSharedPreferenceChangeListener(this);
        removeCallbacks(tick);
        ticking = false;
        super.onDetachedFromWindow();
    }

    @Override protected void onWindowVisibilityChanged(int visibility) {
        super.onWindowVisibilityChanged(visibility);
        update();
    }

    /** The pause panel, the touch drawer and the launcher all write the same hud setting. */
    @Override public void onSharedPreferenceChanged(SharedPreferences p, String key) {
        if (!Launcher.PREF_FPS_HUD.equals(key)) return;
        enabled = p.getBoolean(key, false);
        setVisibility(enabled ? VISIBLE : GONE);
        update();
    }
}
