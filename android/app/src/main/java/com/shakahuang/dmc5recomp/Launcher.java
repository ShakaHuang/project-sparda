package com.shakahuang.dmc5recomp;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Start screen for Project Sparda (RE Engine 2019): locates or imports PC game data
 * (including removable SD cards via getExternalFilesDirs), manages Vulkan drivers
 * (Auto / Bundled Turnip / System / Custom .zip/.so), saves, presets, and launches the game.
 */
public class Launcher extends Activity {
    private static final int PICK_FOLDER = 1, PICK_PACK = 2, PICK_DRIVER = 3, EXPORT_LOG = 4, PICK_LSFG = 5;
    static final String PREFS = "dmc5recomp";
    static final String PREF_GAME_DIR = "game_dir_path";
    static final String PREF_RES = "res_mode";     // 540 | 720 | 900 | 1080 | native
    static final String PREF_PRESET = "gfx_preset"; // low | balanced | high
    static final String PREF_FPS = "fps_cap";      // 30 | 48 | 60
    static final String PREF_TOUCH = "touch_mode"; // auto | on | off
    static final String PREF_FPS_HUD = "fps_hud";
    static final String PREF_ADRENO_TURBO = "adreno_turbo";
    static final String PREF_PERF_LOG = "perf_log";
    static final String PREF_CPU_CORES = "cpu_cores";         // auto | 6 | 4 | 8
    static final String PREF_SHADER_THREADS = "shader_threads"; // 2 | 4
    static final String PREF_ASPECT = "aspect_mode";          // full | 16_9 | 16_10 | 4_3
    static final String PREF_INTERLACED = "interlaced_mode";  // auto | on | off
    static final String PREF_GPU_PROF = "gpu_prof";
    static final String PREF_FRAME_QUEUE = "frame_queue";     // 1 | 2 | 3
    static final String PREF_TBDR_SAFE = "tbdr_safe";         // true | false
    static final String PREF_DXVK_VER = "dxvk_ver";           // 1.9.2 | 2.6.9
    static final String PREF_DXVK_ASYNC = "dxvk_async";       // gpl_async | async | off
    static final String PREF_VRAM_MB = "vram_mb";             // auto | 2048 | 3072 | 4096 | 6144
    static final String PREF_RUMBLE = "rumble_mode";          // 3=both | 1=gamepad | 2=phone | 0=off
    static final String PREF_MOUSE_SENS = "mouse_sens";       // float 0.5..2.0
    static final String PREF_TOUCH_OPACITY = "touch_opacity"; // float 0.3..1.0
    static final String PREF_TOUCH_SCALE = "touch_scale";     // float 0.8..1.3
    static final String PREF_LSFG_ON = "lsfg_on"; static final String PREF_LSFG_GEN = "lsfg_gen"; static final String PREF_LSFG_MODEL = "lsfg_model"; static final String PREF_LSFG_MULT = "lsfg_mult"; static final String PREF_LSFG_FLOW = "lsfg_flow";
    static java.io.File lsfgDll(android.content.Context c) { return new java.io.File(new java.io.File(c.getFilesDir(), "lsfg"), "Lossless.dll"); }

    private TextView status, helpView;
    private ProgressBar bar;
    private Button play, importBtn, packBtn, cancelBtn, permBtn, chooseBtn;
    private android.widget.ImageView bgView;
    private LinearLayout[] pages;
    private TextView crumb, heading, blurb;
    private LinearLayout info;

    private static final String[] PAGE_TITLES = {"Data game", "Grafis", "Driver", "Frame generation", "Sistem", "Log"};
    private static final String[] PAGE_BLURBS = {
            "Use your own copy of the game. Pick its folder, then press Play.",
            "Resolution, frame rate and graphics options.",
            "Vulkan driver and DXVK. Run the GPU test after changing them.",
            "Lossless.dll and frame generation options.",
            "Overlay, processor and logging options.",
            "Copy or export the log after a session."};

    private static void detach(View v) {
        if (v.getParent() instanceof ViewGroup) ((ViewGroup) v.getParent()).removeView(v);
    }

    private TextView text(float sp, boolean bold, float spacing, int color) {
        TextView t = new TextView(this);
        Dmc5Ui.type(t, sp, bold, spacing);
        t.setTextColor(getColor(color));
        return t;
    }

    private View hairline() {
        View v = new View(this);
        v.setBackgroundColor(getColor(R.color.dmc_line));
        return v;
    }

    private interface Back { boolean go(); }
    private Back backToHome;

    @Override public void onBackPressed() {
        if (backToHome == null || !backToHome.go()) super.onBackPressed();
    }

    /** Main-menu entry: dim caps; the focused one gets an accent bar and a slanted crimson band. */
    private Button menuItem(CharSequence name, View.OnClickListener l, Button b) {
        b.setText(name);
        b.setAllCaps(false);
        b.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD));
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 19);
        b.setLetterSpacing(0.08f);
        b.setLineSpacing(0f, 0.95f);
        b.setGravity(android.view.Gravity.CENTER_VERTICAL | android.view.Gravity.START);
        b.setStateListAnimator(null);
        android.graphics.drawable.StateListDrawable bg = new android.graphics.drawable.StateListDrawable();
        bg.addState(new int[]{android.R.attr.state_pressed}, band());
        bg.addState(new int[]{android.R.attr.state_focused}, band());
        bg.addState(new int[]{android.R.attr.state_selected}, band());
        b.setBackground(bg);
        b.setTextColor(new android.content.res.ColorStateList(
                new int[][]{{android.R.attr.state_pressed}, {android.R.attr.state_focused}, {android.R.attr.state_selected}, {}},
                new int[]{0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFB9B2AE}));
        b.setOnClickListener(v -> { Dmc5Ui.select(v); l.onClick(v); });
        b.setOnFocusChangeListener((v, f) -> { if (f) Dmc5Ui.select(v); });
        b.setMinHeight(0);
        b.setMinimumHeight(0);
        b.setPadding(dp(18), 0, 0, 0);
        b.setIncludeFontPadding(false);
        b.setLayoutParams(new LinearLayout.LayoutParams(dp(340), dp(33)));
        return b;
    }

    private android.graphics.drawable.Drawable band() {
        return new android.graphics.drawable.Drawable() {
            private final android.graphics.Paint p = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
            private final android.graphics.Path path = new android.graphics.Path();
            @Override public void draw(android.graphics.Canvas c) {
                android.graphics.Rect r = getBounds();
                p.setShader(new android.graphics.LinearGradient(r.left, 0, r.right, 0,
                        0xD08A0303, 0x108A0303, android.graphics.Shader.TileMode.CLAMP));
                path.reset();
                path.moveTo(r.left, r.top);
                path.lineTo(r.right, r.top);
                path.lineTo(r.right - r.height() * 0.6f, r.bottom);
                path.lineTo(r.left, r.bottom);
                path.close();
                c.drawPath(path, p);
                p.setShader(null);
                p.setColor(0xFFE0263A);
                c.drawRect(r.left, r.top, r.left + dp(4), r.bottom, p);
            }
            @Override public void setAlpha(int a) { p.setAlpha(a); }
            @Override public void setColorFilter(android.graphics.ColorFilter f) { p.setColorFilter(f); }
            @Override public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
        };
    }

    /** Telegram plane (power = false) or power symbol, drawn on a 24x24 grid. */
    private View icon(final boolean power, View.OnClickListener l) {
        View v = new View(this) {
            private final android.graphics.Paint p = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
            @Override protected void onDraw(android.graphics.Canvas c) {
                float s = dp(22) / 24f;
                c.translate((getWidth() - 24 * s) / 2, (getHeight() - 24 * s) / 2);
                c.scale(s, s);
                p.setColor(getColor(R.color.dmc_bone));
                if (power) {
                    p.setStyle(android.graphics.Paint.Style.STROKE);
                    p.setStrokeWidth(2.4f);
                    p.setStrokeCap(android.graphics.Paint.Cap.ROUND);
                    c.drawArc(3, 4, 21, 22, -55, 290, false, p);
                    c.drawLine(12, 2, 12, 11, p);
                } else {
                    float[] pts = {2, 11, 22, 3, 18, 21, 12, 16.5f, 9, 20, 9, 14.5f, 18, 7, 7, 13.5f};
                    android.graphics.Path path = new android.graphics.Path();
                    path.moveTo(pts[0], pts[1]);
                    for (int i = 2; i < pts.length; i += 2) path.lineTo(pts[i], pts[i + 1]);
                    path.close();
                    c.drawPath(path, p);
                }
            }
        };
        v.setBackground(Dmc5Ui.control(this));
        v.setClickable(true);
        v.setFocusable(true);
        v.setContentDescription(power ? "Keluar" : "Telegram t.me/shakahuangrecomp");
        v.setOnClickListener(l);
        return v;
    }

    /** "resolution · fps · DXVK · driver", read from the same preferences the buttons write. */
    private String summary() {
        SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
        int[] panel = panelSize(this);
        int[] s = RenderRes.renderSize(p.getString(PREF_RES, defaultRes()), p.getString(PREF_ASPECT, "16_9"), panel[0], panel[1]);
        return s[0] + " \u00d7 " + s[1] + "  \u00b7  " + p.getInt(PREF_FPS, defaultFps()) + " FPS  \u00b7  DXVK "
                + p.getString(PREF_DXVK_VER, "2.6.9") + "  \u00b7  "
                + p.getString(VulkanDriverManager.PREF_DRIVER_MODE, "system").toUpperCase(java.util.Locale.ROOT);
    }

    private CharSequence playLabel() {
        long last = getSharedPreferences(PREFS, MODE_PRIVATE).getLong("last_played", 0L);
        String sub = last == 0 ? "Belum pernah dimainkan" : "Terakhir main  \u00b7  "
                + android.text.format.DateUtils.getRelativeTimeSpanString(last, System.currentTimeMillis(), 60000L);
        android.text.SpannableString s = new android.text.SpannableString("MULAI\n" + sub);
        s.setSpan(new android.text.style.RelativeSizeSpan(1.35f), 0, 5, 0);
        s.setSpan(new android.text.style.RelativeSizeSpan(0.6f), 6, s.length(), 0);
        s.setSpan(new android.text.style.ForegroundColorSpan(0xFFD8D0CB), 6, s.length(), 0);
        return s;
    }

    private Runnable updateHome;

    private void assemble(String[] menuNames, LinearLayout playRow, View[] credits) {
        crumb = new TextView(this);       /* showPage() still writes these; they are not shown */
        blurb = new TextView(this);
        info = new LinearLayout(this);
        heading = text(28, true, 0.08f, R.color.dmc_bone);
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        detach(permBtn);
        detach(chooseBtn);
        pages[0].addView(permBtn, 0, new LinearLayout.LayoutParams(-1, dp(52)));
        pages[0].addView(chooseBtn, 1, new LinearLayout.LayoutParams(-1, dp(52)));
        detach(dxvkBtn);                  /* DXVK is the first entry of the graphics page */
        pages[1].addView(dxvkBtn, 0, new LinearLayout.LayoutParams(-1, dp(52)));
        detach(play);
        detach(cancelBtn);
        detach(playRow);
        for (LinearLayout page : pages) {
            detach(page);
            page.setBackground(null);
            page.setPadding(0, 0, 0, 0);
            stackRows(page);
            list.addView(page, new LinearLayout.LayoutParams(-1, -2));
        }
        final ScrollView sv = new ScrollView(this);
        sv.addView(list);
        final LinearLayout settings = new LinearLayout(this);
        settings.setOrientation(LinearLayout.VERTICAL);
        settings.addView(heading);
        settings.addView(Dmc5Ui.divider(this, getColor(R.color.dmc_crimson)), new LinearLayout.LayoutParams(dp(320), dp(12)));
        settings.addView(sv, new LinearLayout.LayoutParams(dp(480), 0, 1f));
        settings.setVisibility(View.GONE);

        /* home: logo top-left, menu under it */
        final LinearLayout home = new LinearLayout(this);
        home.setOrientation(LinearLayout.VERTICAL);
        android.widget.ImageView logo = new android.widget.ImageView(this);
        java.io.File own = new java.io.File(getSharedPreferences(PREFS, MODE_PRIVATE)
                .getString(PREF_GAME_DIR, "/storage/emulated/0/DMC5"), "logo.png");
        android.graphics.Bitmap mark = own.isFile() ? android.graphics.BitmapFactory.decodeFile(own.getPath()) : null;
        if (mark != null) logo.setImageBitmap(mark);
        else logo.setImageResource(R.drawable.dmc5_logo);
        logo.setScaleType(android.widget.ImageView.ScaleType.FIT_START);
        logo.setContentDescription("Devil May Cry 5");
        home.addView(logo, new LinearLayout.LayoutParams(dp(230), 0, 1f));
        detach(play);
        home.addView(menuItem(playLabel(), v -> {
            getSharedPreferences(PREFS, MODE_PRIVATE).edit().putLong("last_played", System.currentTimeMillis()).apply();
            startGame();
        }, play));
        play.setLayoutParams(new LinearLayout.LayoutParams(dp(340), dp(54)));

        /* top-right: author, Telegram, quit */
        View.OnClickListener telegram = v -> {
            try { startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("https://t.me/shakahuangrecomp"))); }
            catch (Exception ignored) { status.setText("t.me/shakahuangrecomp"); }
        };
        final LinearLayout corner = new LinearLayout(this);
        corner.setOrientation(LinearLayout.VERTICAL);
        corner.setGravity(android.view.Gravity.CENTER_HORIZONTAL);
        corner.setPadding(dp(8), dp(6), dp(8), dp(4));
        corner.setBackground(new Dmc5Ui.Cut(this, getColor(R.color.dmc_panel), getColor(R.color.dmc_line), 0, false));
        TextView by = text(11, true, 0.18f, R.color.dmc_ash);
        by.setText("By Shaka Huang");
        by.setOnClickListener(telegram);
        corner.addView(by);
        LinearLayout icons = new LinearLayout(this);
        icons.setGravity(android.view.Gravity.CENTER_VERTICAL);
        icons.addView(icon(false, telegram), new LinearLayout.LayoutParams(dp(48), dp(40)));
        icons.addView(hairline(), new LinearLayout.LayoutParams(dp(1), dp(24)));
        icons.addView(icon(true, v -> finish()), new LinearLayout.LayoutParams(dp(48), dp(40)));
        corner.addView(icons);

        /* bottom-right: ready state and the current settings */
        final LinearLayout ready = new LinearLayout(this);
        ready.setOrientation(LinearLayout.VERTICAL);
        ready.setGravity(android.view.Gravity.END);
        final TextView state = text(13, true, 0.12f, R.color.dmc_bone);
        state.setPadding(dp(16), dp(10), dp(16), dp(10));
        state.setBackground(new Dmc5Ui.Cut(this, getColor(R.color.dmc_panel), getColor(R.color.dmc_line), 0, false));
        final TextView line = text(12, true, 0.06f, R.color.dmc_bone);
        line.setPadding(0, dp(6), 0, 0);
        line.setShadowLayer(6f, 0f, 1f, getColor(R.color.dmc_ink));
        ready.addView(state);
        ready.addView(line);
        updateHome = () -> {
            state.setText(play.isEnabled() ? "\u2713  Siap dimainkan" : "Data game belum siap");
            line.setText(summary());
            play.setText(playLabel());
        };

        final Runnable goHome = () -> {
            settings.setVisibility(View.GONE);
            home.setVisibility(View.VISIBLE);
            corner.setVisibility(View.VISIBLE);
            ready.setVisibility(View.VISIBLE);
            updateHome.run();
            home.setAlpha(0f);
            home.animate().alpha(1f).setDuration(220).start();
        };
        for (int i = 0; i < menuBtns.length; i++) {
            final int idx = i;
            Button m = menuBtns[i];
            detach(m);
            home.addView(menuItem(menuNames[i].toUpperCase(java.util.Locale.ROOT), v -> {
                home.setVisibility(View.GONE);
                corner.setVisibility(View.GONE);
                ready.setVisibility(View.GONE);
                settings.setVisibility(View.VISIBLE);
                showPage(idx);
            }, m));
        }
        Dmc5Ui.select(play);
        Dmc5Ui.Row backRow = new Dmc5Ui.Row(this);
        backRow.setText("Kembali");
        backRow.setOnClickListener(v -> goHome.run());
        settings.addView(backRow, new LinearLayout.LayoutParams(dp(200), dp(44)));
        backToHome = () -> { if (settings.getVisibility() != View.VISIBLE) return false; goHome.run(); return true; };

        detach(status);
        status.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        status.setTextColor(getColor(R.color.dmc_bone));
        status.setMaxLines(2);
        status.setMovementMethod(new android.text.method.ScrollingMovementMethod());
        cancelBtn.setBackground(Dmc5Ui.control(this));
        cancelBtn.setTextColor(getColor(R.color.dmc_bone));
        detach(bar);
        LinearLayout shell = new LinearLayout(this);
        shell.setOrientation(LinearLayout.VERTICAL);
        shell.setPadding(dp(40), dp(12), dp(28), dp(8));
        android.widget.FrameLayout body = new android.widget.FrameLayout(this);
        body.addView(home, new android.widget.FrameLayout.LayoutParams(-2, -1));
        body.addView(settings, new android.widget.FrameLayout.LayoutParams(-1, -1));
        body.addView(corner, new android.widget.FrameLayout.LayoutParams(-2, -2, android.view.Gravity.TOP | android.view.Gravity.END));
        body.addView(ready, new android.widget.FrameLayout.LayoutParams(-2, -2, android.view.Gravity.BOTTOM | android.view.Gravity.END));
        shell.addView(body, new LinearLayout.LayoutParams(-1, 0, 1f));
        shell.addView(bar, new LinearLayout.LayoutParams(-1, dp(3)));
        LinearLayout.LayoutParams rule = new LinearLayout.LayoutParams(-1, dp(1));
        rule.setMargins(0, dp(6), 0, dp(4));
        shell.addView(hairline(), rule);
        LinearLayout footer = new LinearLayout(this);
        footer.setGravity(android.view.Gravity.CENTER_VERTICAL);
        footer.setMinimumHeight(dp(36));
        footer.addView(status, new LinearLayout.LayoutParams(0, -2, 1f));
        footer.addView(cancelBtn, new LinearLayout.LayoutParams(-2, dp(40)));
        TextView select = text(12, true, 0.14f, R.color.dmc_bone);
        select.setText("\u25c9  Pilih");
        select.setPadding(dp(16), 0, 0, 0);
        footer.addView(select);
        shell.addView(footer);

        android.widget.FrameLayout root = new android.widget.FrameLayout(this);
        bgView = new android.widget.ImageView(this);
        bgView.setImageResource(R.drawable.bg_play);
        bgView.setScaleType(android.widget.ImageView.ScaleType.CENTER_CROP);
        root.addView(bgView, new android.widget.FrameLayout.LayoutParams(-1, -1));
        View shade = new View(this);
        shade.setBackground(new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT,
                new int[]{0xE60A090B, 0x800A090B, 0x180A090B}));
        root.addView(shade, new android.widget.FrameLayout.LayoutParams(-1, -1));
        root.addView(shell, new android.widget.FrameLayout.LayoutParams(-1, -1));
        setContentView(root);
        updateHome.run();
    }

    /** Side-by-side button rows become one full-width list; the views and listeners stay. */
    private void stackRows(LinearLayout page) {
        for (int i = 0; i < page.getChildCount(); i++) {
            View child = page.getChildAt(i);
            if (!(child instanceof LinearLayout)) continue;
            LinearLayout row = (LinearLayout) child;
            if (row.getOrientation() != LinearLayout.HORIZONTAL) continue;
            row.setOrientation(LinearLayout.VERTICAL);
            row.setPadding(0, 0, 0, 0);
            for (int j = 0; j < row.getChildCount(); j++)
                row.getChildAt(j).setLayoutParams(new LinearLayout.LayoutParams(-1, dp(52)));
        }
    }

    private void showTitleScreen() {
        android.widget.FrameLayout content = findViewById(android.R.id.content);
        final LinearLayout cover = new LinearLayout(this);
        cover.setOrientation(LinearLayout.VERTICAL);
        cover.setGravity(android.view.Gravity.CENTER);
        cover.setClickable(true);
        cover.setFocusable(true);
        android.widget.FrameLayout frame = new android.widget.FrameLayout(this);
        android.widget.ImageView art = new android.widget.ImageView(this);
        art.setImageResource(R.drawable.bg_play);
        art.setScaleType(android.widget.ImageView.ScaleType.CENTER_CROP);
        frame.addView(art, new android.widget.FrameLayout.LayoutParams(-1, -1));
        cover.setBackgroundColor((getColor(R.color.dmc_ink) & 0x00FFFFFF) | 0x80000000);
        TextView name = text(48, true, 0.1f, R.color.dmc_bone);
        name.setText(R.string.app_name);
        name.setGravity(android.view.Gravity.CENTER);
        cover.addView(name);
        cover.addView(Dmc5Ui.divider(this, getColor(R.color.dmc_crimson)), new LinearLayout.LayoutParams(dp(320), dp(24)));
        TextView tap = text(15, true, 0.4f, R.color.dmc_bone);
        tap.setText("Tap to start");
        tap.setGravity(android.view.Gravity.CENTER);
        tap.setPadding(0, dp(56), 0, 0);
        cover.addView(tap);
        frame.addView(cover, new android.widget.FrameLayout.LayoutParams(-1, -1));
        cover.setOnClickListener(v -> content.removeView(frame));
        content.addView(frame, new android.widget.FrameLayout.LayoutParams(-1, -1));
        cover.requestFocus();
    }
    private Button[] menuBtns;
    private GfxMenu gfxMenu;
    private Button presetBtn, resBtn, fpsBtn, touchBtn, drvBtn, importDrvBtn, removeDrvBtn, clearJitBtn, copyLogBtn, exportLogBtn;
    private Button hudBtn, turboBtn, perfLogBtn, cpuBtn, shaderBtn, aspectBtn, interlacedBtn, gpuProfBtn, frameQueueBtn, tbdrSafeBtn;
    private Button dxvkBtn, asyncBtn, vramBtn, rumbleBtn; private Button fgBtn, fgGenBtn, fgModelBtn, fgMultBtn, fgFlowBtn, importLsfgBtn, removeLsfgBtn;
    private android.os.ParcelFileDescriptor packFd;
    private GameImporter importer;
    private final Handler ui = new Handler(Looper.getMainLooper());

    static File dmc5Dir() {
        return new File(Environment.getExternalStorageDirectory(), "DMC5");
    }
    static boolean hasAllFiles() {
        return Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager();
    }
    /** All mounted app-specific game directories (internal + removable SD cards). */
    static List<File> allImportDirs(Activity a) {
        List<File> out = new ArrayList<>();
        File[] ext = a.getExternalFilesDirs(null);
        if (ext != null) {
            for (File f : ext) {
                if (f != null && Environment.MEDIA_MOUNTED.equals(Environment.getExternalStorageState(f))) {
                    out.add(new File(f, "game"));
                }
            }
        }
        if (out.isEmpty()) {
            File def = a.getExternalFilesDir(null);
            if (def != null) out.add(new File(def, "game"));
        }
        return out;
    }

    /** All mounted OBB directories (internal + removable SD cards). */
    static List<File> allObbDirs(Activity a) {
        List<File> out = new ArrayList<>();
        File[] obbs = a.getObbDirs();
        if (obbs != null) {
            for (File f : obbs) {
                if (f != null && Environment.MEDIA_MOUNTED.equals(Environment.getExternalStorageState(f))) {
                    out.add(f);
                }
            }
        }
        return out;
    }

    /** Preferred import destination: mounted volume with the most free space (prefers SD card for 23.5 GB PAK). */
    static File bestImportDir(Activity a) {
        List<File> dirs = allImportDirs(a);
        File best = dirs.get(0);
        long bestFree = GameImporter.freeBytes(best);
        for (int i = 1; i < dirs.size(); i++) {
            File cand = dirs.get(i);
            long free = GameImporter.freeBytes(cand);
            if (free > bestFree) { best = cand; bestFree = free; }
        }
        return best;
    }

    static boolean isSdCard(Activity a, File dir) {
        File[] ext = a.getExternalFilesDirs(null);
        if (ext != null && ext.length > 1) {
            String p = dir.getAbsolutePath();
            for (int i = 1; i < ext.length; i++) {
                if (ext[i] != null && p.startsWith(ext[i].getAbsolutePath())) return true;
            }
        }
        return false;
    }

    /** Locates installed game data across internal storage, removable SD card, and OBB dirs. */
    static File gameDir(Activity a) {
        if (hasAllFiles()) {
            String saved = a.getSharedPreferences(PREFS, Activity.MODE_PRIVATE).getString(PREF_GAME_DIR, null);
            if (saved != null && GameImporter.installed(new File(saved))) return new File(saved);
        }
        if (hasAllFiles()) {
            for (String n : new String[]{"DMC5", "DevilMayCry5", "Devil May Cry 5"}) {
                File c = new File(Environment.getExternalStorageDirectory(), n);
                if (GameImporter.installed(c)) return c;
            }
        }
        for (File d : allImportDirs(a)) {
            if (GameImporter.installed(d)) return d;
        }
        for (File o : allObbDirs(a)) {
            if (GameImporter.installed(o)) return o;
        }
        File[] media = a.getExternalMediaDirs();
        if (media != null) {
            for (File m : media) {
                if (m != null) {
                    File mg = new File(m, "game");
                    if (GameImporter.installed(mg)) return mg;
                }
            }
        }
        return bestImportDir(a);
    }

    /** Accessible save directory in Android/media/<pkg>/saves with .nomedia (falls back to userDir/steam_saves). */
    @SuppressWarnings("deprecation")
    static File saveDir(Activity a) {
        File g = gameDir(a);
        if (hasAllFiles() && GameImporter.installed(g)) {
            File s = new File(g, "saves");
            s.mkdirs();
            return s;
        }
        File[] media = a.getExternalMediaDirs();
        if (media != null && media.length > 0 && media[0] != null
                && Environment.MEDIA_MOUNTED.equals(Environment.getExternalStorageState(media[0]))) {
            File s = new File(media[0], "saves");
            s.mkdirs();
            try { new File(media[0], ".nomedia").createNewFile(); } catch (Exception ignored) { }
            return s;
        }
        File fallback = new File(userDir(a), "steam_saves");
        fallback.mkdirs();
        return fallback;
    }

    static File userDir(Activity a) { return new File(a.getExternalFilesDir(null), "user"); }
    static File jitCacheDir(Activity a) { return new File(userDir(a), "jit_cache"); }

    private int dp(int v) { return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics()); }

    private static long dirSize(File f) {
        if (f == null || !f.exists()) return 0L;
        if (f.isFile()) return f.length();
        File[] list = f.listFiles();
        if (list == null) return 0L;
        long s = 0L;
        for (File c : list) s += dirSize(c);
        return s;
    }

    private static void deleteRecursive(File f) {
        if (f == null || !f.exists()) return;
        File[] list = f.listFiles();
        if (list != null) for (File c : list) deleteRecursive(c);
        f.delete();
    }

    private String driverLabel(SharedPreferences p) {
        String mode = p.getString(VulkanDriverManager.PREF_DRIVER_MODE, "system");
        if ("turnip".equals(mode)) return getString(R.string.drv_turnip);
        if ("system".equals(mode)) return getString(R.string.drv_system);
        VulkanDriverManager.CustomDriver cd = VulkanDriverManager.findSelected(this, p);
        if (cd != null) return getString(R.string.drv_custom, cd.name);
        return getString(R.string.drv_auto);
    }

    private boolean isLowRamDevice() {
        android.app.ActivityManager am = (android.app.ActivityManager) getSystemService(ACTIVITY_SERVICE);
        if (am == null) return false;
        android.app.ActivityManager.MemoryInfo mi = new android.app.ActivityManager.MemoryInfo();
        am.getMemoryInfo(mi);
        return mi.totalMem > 0L && mi.totalMem <= (9L << 30);
    }

    private String defaultPreset() { return "balanced"; }
    private int defaultFps() { return isLowRamDevice() ? 30 : 60; }
    private String defaultRes() {
        if (!isLowRamDevice()) return "720";
        android.util.DisplayMetrics dm = new android.util.DisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(dm);
        int maxDim = Math.max(dm.widthPixels, dm.heightPixels);
        if (maxDim >= 2400) return "1080";
        if (maxDim >= 1600) return "900";
        return "720";
    }

    static int[] panelSize(android.content.Context c) {
        android.util.DisplayMetrics dm = new android.util.DisplayMetrics();
        ((android.app.Activity) c).getWindowManager().getDefaultDisplay().getRealMetrics(dm);
        return new int[]{Math.max(dm.widthPixels, dm.heightPixels), Math.min(dm.widthPixels, dm.heightPixels)};
    }
    private void updateSettingButtons() {
        SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);

        String preset = p.getString(PREF_PRESET, defaultPreset());
        int pStr = R.string.preset_low;
        if ("balanced".equals(preset)) pStr = R.string.preset_balanced;
        else if ("high".equals(preset)) pStr = R.string.preset_high;
        presetBtn.setText("custom".equals(preset) ? "Preset: Custom" : getString(R.string.setting_preset, getString(pStr)));

        String res = p.getString(PREF_RES, defaultRes());
        int[] panel = panelSize(this);
        resBtn.setText(getString(R.string.setting_res, RenderRes.label(res, p.getString(PREF_ASPECT, "16_9"), panel[0], panel[1])));

        int fps = p.getInt(PREF_FPS, defaultFps());
        int fpsStr = (fps == 30) ? R.string.fps_30 : (fps == 48) ? R.string.fps_48 : R.string.fps_60;
        fpsBtn.setText(getString(R.string.setting_fps, getString(fpsStr)));

        String touch = p.getString(PREF_TOUCH, "auto");
        int tStr = R.string.touch_auto;
        if ("on".equals(touch)) tStr = R.string.touch_on;
        else if ("off".equals(touch)) tStr = R.string.touch_off;
        touchBtn.setText(getString(R.string.setting_touch, getString(tStr)));

        drvBtn.setText(getString(R.string.setting_driver, driverLabel(p)));
        VulkanDriverManager.CustomDriver selCustom = VulkanDriverManager.findSelected(this, p);
        removeDrvBtn.setVisibility(selCustom != null ? View.VISIBLE : View.GONE);
        if (gfxMenu != null) { gfxMenu.syncOverrides(); gfxMenu.refresh(); }
        if (interlacedBtn != null) interlacedBtn.setVisibility(View.GONE);

        boolean hud = p.getBoolean(PREF_FPS_HUD, false);
        hudBtn.setText(getString(R.string.setting_fps_hud, getString(hud ? R.string.opt_on : R.string.opt_off)));
        boolean turbo = p.getBoolean(PREF_ADRENO_TURBO, false);
        turboBtn.setText(getString(R.string.setting_turbo, getString(turbo ? R.string.opt_on : R.string.opt_off)));
        boolean perf = p.getBoolean(PREF_PERF_LOG, false);
        perfLogBtn.setText(getString(R.string.setting_perf_log, getString(perf ? R.string.opt_on : R.string.opt_off)));

        String cpus = p.getString(PREF_CPU_CORES, "auto");
        cpuBtn.setText(getString(R.string.setting_cpu_cores, "auto".equals(cpus) ? "Auto" : cpus));
        String sh = p.getString(PREF_SHADER_THREADS, "2");
        shaderBtn.setText(getString(R.string.setting_shader_threads, sh));
        String asp = p.getString(PREF_ASPECT, "16_9");
        int aspStr = R.string.aspect_full;
        if (!"full".equals(asp)) aspStr = R.string.aspect_16_9;
        aspectBtn.setText(getString(R.string.setting_aspect, getString(aspStr)));

        String il = p.getString(PREF_INTERLACED, "auto");
        int ilStr = R.string.opt_auto;
        if ("on".equals(il)) ilStr = R.string.opt_on;
        else if ("off".equals(il)) ilStr = R.string.opt_off;
        interlacedBtn.setText(getString(R.string.setting_interlaced, getString(ilStr)));

        boolean gprof = p.getBoolean(PREF_GPU_PROF, false);
        gpuProfBtn.setText(getString(R.string.setting_gpu_prof, getString(gprof ? R.string.opt_on : R.string.opt_off)));

        int fq = p.getInt(PREF_FRAME_QUEUE, 1);
        int fqStr = (fq == 2) ? R.string.fq_2 : (fq == 3) ? R.string.fq_3 : R.string.fq_1;
        frameQueueBtn.setText(getString(R.string.setting_frame_queue, getString(fqStr)));

        boolean tbdrSafe = p.getBoolean(PREF_TBDR_SAFE, false);
        tbdrSafeBtn.setText(getString(R.string.setting_tbdr_safe, getString(tbdrSafe ? R.string.opt_on : R.string.opt_off)));

        String dxvkVer = p.getString(PREF_DXVK_VER, "2.6.9");
        dxvkBtn.setText(getString(R.string.setting_dxvk, getString("3.2.1".equals(dxvkVer) ? R.string.dxvk_321 : "2.6.9".equals(dxvkVer) ? R.string.dxvk_269 : R.string.dxvk_192)));

        String asyncMode = p.getString(PREF_DXVK_ASYNC, "auto");
        int aStr = R.string.async_gpl;
        if ("async".equals(asyncMode)) aStr = R.string.async_only;
        else if ("off".equals(asyncMode) || isMaliDevice()) aStr = R.string.async_off;
        asyncBtn.setText(getString(R.string.setting_async, getString(aStr)));

        String vram = p.getString(PREF_VRAM_MB, "auto");
        int vStr = R.string.vram_auto;
        if ("512".equals(vram)) vStr = R.string.vram_512m;
        else if ("1024".equals(vram)) vStr = R.string.vram_1g;
        else if ("2048".equals(vram)) vStr = R.string.vram_2g;
        else if ("3072".equals(vram)) vStr = R.string.vram_3g;
        else if ("4096".equals(vram)) vStr = R.string.vram_4g;
        else if ("6144".equals(vram)) vStr = R.string.vram_6g;
        vramBtn.setText(getString(R.string.setting_vram, getString(vStr)));

        int rumble = p.getInt(PREF_RUMBLE, 3);
        int rStr = R.string.rumble_both;
        if (rumble == 1) rStr = R.string.rumble_pad;
        else if (rumble == 2) rStr = R.string.rumble_phone;
        else if (rumble == 0) rStr = R.string.rumble_off;
        rumbleBtn.setText(getString(R.string.setting_rumble, getString(rStr)));
        fgBtn.setText("Frame Generation: " + (p.getBoolean(PREF_LSFG_ON, false) ? "On" : "Off"));
        fgBtn.setText("Frame Generation: " + (p.getBoolean(PREF_LSFG_ON, false) ? "On" : "Off"));
        fgGenBtn.setText("Generator: " + ("builtin".equals(p.getString(PREF_LSFG_GEN, "lossless")) ? "Built-in" : "Lossless Scaling"));
        fgModelBtn.setText("LSFG Model: " + p.getString(PREF_LSFG_MODEL, "3.1"));
        fgMultBtn.setText("Multiplier: x" + p.getInt(PREF_LSFG_MULT, 2));
        fgFlowBtn.setText("Flow Scale: " + p.getInt(PREF_LSFG_FLOW, 25) + "%");
        java.io.File dll = lsfgDll(this);
        importLsfgBtn.setText(dll.isFile() ? "Lossless.dll: Imported (" + (dll.length() / 1048576) + " MB) - Replace" : "Import Lossless.dll");
        removeLsfgBtn.setVisibility(dll.isFile() ? View.VISIBLE : View.GONE);
    }

    private void cycleDriver() {
        SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
        List<String> modes = new ArrayList<>();
        modes.add("system");
        if (!isMaliDevice()) { modes.add("auto"); modes.add("turnip"); }
        for (VulkanDriverManager.CustomDriver d : VulkanDriverManager.list(this)) {
            modes.add("custom:" + d.id);
        }
        String cur = p.getString(VulkanDriverManager.PREF_DRIVER_MODE, "system");
        int idx = modes.indexOf(cur);
        String next = modes.get((idx + 1) % modes.size());
        p.edit().putString(VulkanDriverManager.PREF_DRIVER_MODE, next).apply();
        updateSettingButtons();
    }

    private void updateJitCacheButton() {
        if (clearJitBtn == null) return;
        File u = userDir(this);
        long bytes = dirSize(jitCacheDir(this))
                + dirSize(new File(u, "dxvk_cache"))
                + dirSize(new File(u, "dxvk269_cache"))
                + dirSize(new File(u, "mesa_cache"))
                + dirSize(new File(getCacheDir(), "mesa_cache"))
                + dirSize(new File(u, "app_process64.dxvk-cache"))
                + dirSize(new File(u, "vk_pipeline.cache"));
        String sz = bytes <= 0L
                ? getString(R.string.status_jit_cache_empty)
                : String.format(Locale.ROOT, "%.1f MB", bytes / (1024.0 * 1024.0));
        clearJitBtn.setText(getString(R.string.btn_clear_jit_cache, sz));
        clearJitBtn.setEnabled(bytes > 0L);
    }

    private String readSmallFile(File f) {
        if (!f.isFile()) return "";
        try (FileInputStream fis = new FileInputStream(f)) {
            byte[] b = new byte[(int) Math.min(f.length(), 4096)];
            int n = fis.read(b);
            return n > 0 ? new String(b, 0, n, StandardCharsets.UTF_8).trim() : "";
        } catch (Exception e) {
            return "";
        }
    }

    private void appendDiagnosticHeader(StringBuilder sb) {
        SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
        sb.append("=== Devil May Cry 5 Diagnostic Header ===\n");
        boolean hasAot = Dmc5Activity.hasBundledAot(this);
        sb.append("App: v").append(BuildConfig.VERSION_NAME)
          .append(" (code ").append(BuildConfig.VERSION_CODE)
          .append(hasAot ? ", ARM64 AOT + Lazy JIT dmc5jit-v4" : (BuildConfig.LAZY_JIT ? ", Lazy JIT dmc5jit-v4" : ", AOT")).append(")\n");
        sb.append("Device: ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL)
          .append(" (Android ").append(Build.VERSION.RELEASE).append(" / API ").append(Build.VERSION.SDK_INT);
        if (Build.VERSION.SDK_INT >= 31 && Build.SOC_MODEL != null && !Build.SOC_MODEL.isEmpty()) {
            sb.append(" / SoC ").append(Build.SOC_MODEL);
        }
        sb.append(")\n");
        int[] hdrPanel = panelSize(this);
        int[] hdrRs = RenderRes.renderSize(p.getString(PREF_RES, defaultRes()), p.getString(PREF_ASPECT, "16_9"), hdrPanel[0], hdrPanel[1]);
        sb.append("Render: ").append(hdrRs[0]).append('x').append(hdrRs[1]).append(" panel=").append(hdrPanel[0]).append('x').append(hdrPanel[1]).append('\n');
        sb.append("Launcher Settings: res=").append(p.getString(PREF_RES, defaultRes()))
          .append(" aspect=").append(p.getString(PREF_ASPECT, "16_9"))
          .append(" interlaced=").append(p.getString(PREF_INTERLACED, "auto"))
          .append(" gpuprof=").append(p.getBoolean(PREF_GPU_PROF, false))
          .append(" fq=").append(p.getInt(PREF_FRAME_QUEUE, 1))
          .append(" tbdrSafe=").append(p.getBoolean(PREF_TBDR_SAFE, false))
          .append(" dxvk=").append(p.getString(PREF_DXVK_VER, "2.6.9"))
          .append(" async=").append(p.getString(PREF_DXVK_ASYNC, "auto"))
          .append(" vram=").append(p.getString(PREF_VRAM_MB, "auto"))
          .append(" rumble=").append(p.getInt(PREF_RUMBLE, 3))
          .append(" preset=").append(p.getString(PREF_PRESET, defaultPreset()))
          .append(" fps=").append(p.getInt(PREF_FPS, defaultFps()))
          .append(" driver=").append(p.getString(VulkanDriverManager.PREF_DRIVER_MODE, "system"))
          .append(" touch=").append(p.getString(PREF_TOUCH, "auto"))
          .append(" hud=").append(p.getBoolean(PREF_FPS_HUD, false))
          .append(" turbo=").append(p.getBoolean(PREF_ADRENO_TURBO, false))
          .append(" perf=").append(p.getBoolean(PREF_PERF_LOG, false))
          .append(" cpu=").append(p.getString(PREF_CPU_CORES, "auto"))
          .append(" shaders=").append(p.getString(PREF_SHADER_THREADS, "2")).append('\n');
        VulkanDriverManager.CustomDriver cd = VulkanDriverManager.findSelected(this, p);
        if (cd != null) {
            sb.append("Custom Vulkan Driver: ").append(cd.name).append(" (").append(cd.dirPath).append('/').append(cd.libName).append(")\n");
        }
        String lastDiag = readSmallFile(new File(userDir(this), "last_diag.txt"));
        if (!lastDiag.isEmpty()) {
            sb.append(lastDiag).append('\n');
        } else {
            String gpuModel = readSmallFile(new File("/sys/class/kgsl/kgsl-3d0/gpu_model"));
            if (!gpuModel.isEmpty()) sb.append("GPU: ").append(gpuModel).append('\n');
        }
        sb.append("GameDir: ").append(gameDir(this).getAbsolutePath()).append('\n');
        File jitDir = new File(userDir(this), "jit_cache");
        File[] jfs = jitDir.listFiles();
        if (jfs != null && jfs.length > 0) {
            long aotBytes = 0, ovlBytes = 0;
            for (File jf : jfs) {
                if (jf == null || !jf.isFile()) continue;
                if (jf.getName().contains("-aot-")) aotBytes += jf.length();
                else if (jf.getName().endsWith(".bin")) ovlBytes += jf.length();
            }
            sb.append("JIT Cache: AOT=").append(aotBytes / (1024 * 1024)).append(" MiB, Overlay=")
              .append(ovlBytes >= 1024 * 1024 ? (ovlBytes / (1024 * 1024)) + " MiB" : (ovlBytes / 1024) + " KiB").append('\n');
        }
        sb.append("=================================================\n");
    }

    private void appendTailFiltered(StringBuilder sb, File f, long maxBytes, String tag) {
        if (!f.isFile()) { sb.append("(not present)\n"); return; }
        long len = f.length();
        if (len <= 0L) { sb.append("(empty)\n"); return; }
        try (java.io.RandomAccessFile raf = new java.io.RandomAccessFile(f, "r")) {
            int cap = (int) Math.min(len, maxBytes);
            if (len > cap) {
                raf.seek(len - cap);
                sb.append("[").append(tag).append("] truncated first ").append((len - cap) / 1024L).append(" KB of ").append(f.getName()).append('\n');
            }
            byte[] buf = new byte[cap];
            raf.readFully(buf);
            String text = new String(buf, StandardCharsets.UTF_8);
            String[] lines = text.split("\n");
            int start = len > cap && lines.length > 1 ? 1 : 0;
            int suppressed = 0;
            for (int i = start; i < lines.length; i++) {
                String line = lines[i];
                /* Collapse repetitive teardown/DXGI query spam so real errors stay visible */
                if (line.contains("Unknown interface query") || line.contains("DeleteCriticalSection")
                        || line.contains("VirtualFree") || line.startsWith("warn:  hp: fence sync")) {
                    suppressed++;
                    continue;
                }
                sb.append(line).append('\n');
            }
            if (suppressed > 0) sb.append("[").append(tag).append("] filtered ").append(suppressed).append(" noisy lines\n");
        } catch (Exception e) {
            sb.append("[").append(tag).append("] read error (").append(f.getName()).append("): ").append(e.getMessage()).append('\n');
        }
    }

    private void copyRuntimeLog() {
        StringBuilder sb = new StringBuilder();
        appendDiagnosticHeader(sb);
        File logFile = new File(userDir(this), "runtime.log");
        boolean hasLog = logFile.isFile() && logFile.length() > 0L;
        if (hasLog) {
            appendTailFiltered(sb, logFile, 256L * 1024L, "copy-log");
        }
        File errFile = new File(userDir(this), "stderr.log");
        if (errFile.isFile() && errFile.length() > 0L) {
            String errTail = readSmallFile(errFile);
            if (!errTail.isEmpty()) {
                sb.append("\n--- stderr / JIT ---\n").append(errTail).append('\n');
            }
        }
        String out = sb.toString();
        ClipboardManager cm = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
        if (cm != null) {
            cm.setPrimaryClip(ClipData.newPlainText("dmc5-runtime.log", out));
            if (hasLog) status.setText(getString(R.string.status_log_copied, Math.max(1, out.length() / 1024)));
            else status.setText(R.string.status_log_empty);
        }
    }

    private String buildExportLog() {
        StringBuilder sb = new StringBuilder(65536);
        appendDiagnosticHeader(sb);
        File u = userDir(this);
        sb.append("\n=== runtime.log ===\n");
        appendTailFiltered(sb, new File(u, "runtime.log"), 2L * 1024L * 1024L, "export-log");

        File errFile = new File(u, "stderr.log");
        if (errFile.isFile() && errFile.length() > 0L) {
            sb.append("\n=== stderr.log ===\n");
            appendTailFiltered(sb, errFile, 512L * 1024L, "export-log");
        }

        File[] extras = u.listFiles((dir, name) -> {
            String lo = name.toLowerCase(Locale.US);
            return lo.startsWith("crash") || lo.startsWith("stopdump") || lo.startsWith("port-last-trap")
                    || lo.endsWith("_d3d11.log") || lo.endsWith(".dmp.txt");
        });
        if (extras != null && extras.length > 0) {
            java.util.Arrays.sort(extras, (a, b) -> Long.compare(b.lastModified(), a.lastModified()));
            int count = Math.min(extras.length, 4);
            for (int i = 0; i < count; i++) {
                if (!extras[i].isFile() || extras[i].length() <= 0L) continue;
                sb.append("\n=== ").append(extras[i].getName()).append(" ===\n");
                appendTailFiltered(sb, extras[i], 256L * 1024L, "export-log");
            }
        }

        sb.append("\n=== logcat (recent process lines) ===\n");
        try {
            Process proc = new ProcessBuilder("logcat", "-d", "-t", "200", "--pid=" + android.os.Process.myPid())
                    .redirectErrorStream(true).start();
            try (BufferedReader br = new BufferedReader(new InputStreamReader(proc.getInputStream(), StandardCharsets.UTF_8))) {
                String line;
                int totalChars = 0;
                while ((line = br.readLine()) != null && totalChars < 65536) {
                    sb.append(line).append('\n');
                    totalChars += line.length() + 1;
                }
            }
            proc.destroy();
        } catch (Exception e) {
            sb.append("(logcat unavailable: ").append(e.getMessage()).append(")\n");
        }
        return sb.toString();
    }

    private void exportRuntimeLog() {
        String ts = new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new java.util.Date());
        Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("text/plain");
        i.putExtra(Intent.EXTRA_TITLE, "dmc5-log-" + ts + ".txt");
        try {
            startActivityForResult(i, EXPORT_LOG);
        } catch (Exception e) {
            status.setText(getString(R.string.status_log_export_failed, String.valueOf(e.getMessage())));
        }
    }


    private static native String nativeGpuProbe(String mode, String dir, String lib, String name, String tmp);
    private static native String nativeGpuName();

    private boolean isMaliDevice() {
        SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
        String gpu = p.getString("gpu_name", null);
        if (gpu == null) {
            try { System.loadLibrary("gpuprobe"); gpu = nativeGpuName(); }
            catch (Throwable e) { gpu = ""; }
            if (gpu == null) gpu = "";
            p.edit().putString("gpu_name", gpu).apply();
        }
        return gpu.contains("Mali") || gpu.contains("Immortalis");
    }
    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        if (!isTaskRoot() && Intent.ACTION_MAIN.equals(getIntent().getAction())
                && getIntent().hasCategory(Intent.CATEGORY_LAUNCHER)) {
            finish();
            return;
        }
        for (File d : allImportDirs(this)) d.mkdirs();
        userDir(this).mkdirs();
        saveDir(this);

        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(dp(20), dp(18), dp(24), dp(18));
        LinearLayout rail = new LinearLayout(this);
        rail.setOrientation(LinearLayout.VERTICAL);
        rail.setPadding(dp(18), dp(20), 0, dp(16));
        rail.setBackgroundColor(getColor(R.color.dmc_panel));
        col.setBackgroundColor(Color.TRANSPARENT);

        TextView title = new TextView(this);
        title.setText(R.string.app_name);
        title.setTextColor(getColor(R.color.dmc_bone));
        Dmc5Ui.type(title, 22, true, 0.08f);
        rail.addView(title);
        rail.addView(Dmc5Ui.divider(this, getColor(R.color.dmc_crimson)), new LinearLayout.LayoutParams(-1, dp(14)));

        TextView credit = new TextView(this);
        credit.setText("Modified and Enhanced by Shaka Huang");
        credit.setTextColor(getColor(R.color.dmc_ash));
        credit.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        credit.setPaintFlags(credit.getPaintFlags() | android.graphics.Paint.UNDERLINE_TEXT_FLAG);
        credit.setPadding(0, dp(2), 0, dp(4));
        credit.setOnClickListener(v -> {
            try { startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(""))); }
            catch (Throwable ignored) { }
        });
        rail.addView(credit);
        TextView tg = new TextView(this);
        tg.setText("Telegram: @shakahuangrecomp");
        tg.setTextColor(getColor(R.color.dmc_nero));
        tg.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        tg.setPaintFlags(tg.getPaintFlags() | android.graphics.Paint.UNDERLINE_TEXT_FLAG);
        tg.setPadding(0, 0, 0, dp(4));
        tg.setOnClickListener(v -> {
            try { startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("https://t.me/shakahuangrecomp"))); }
            catch (Throwable ignored) { }
        });
        rail.addView(tg);

        TextView sub = new TextView(this);
        sub.setText(getString((!BuildConfig.LAZY_JIT || Dmc5Activity.hasBundledAot(this)) ? R.string.subtitle_aot : R.string.subtitle_lazy, BuildConfig.VERSION_NAME));
        sub.setTextColor(getColor(R.color.dmc_ash));
        sub.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        sub.setPadding(0, 0, 0, dp(14));
        rail.addView(sub);

        status = new TextView(this);
        status.setTextColor(getColor(R.color.dmc_bone));
        status.setShadowLayer(8f, 0f, 2f, getColor(R.color.dmc_ink));
        status.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        status.setPadding(0, 0, 0, dp(8));
        col.addView(status);

        permBtn = new Dmc5Ui.Row(this);
        permBtn.setText("Grant All Files Access (folder DMC5)");
        permBtn.setOnClickListener(v -> {
            try {
                startActivity(new Intent(android.provider.Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
            } catch (Throwable e) {
                try { startActivity(new Intent(android.provider.Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)); }
                catch (Throwable ignored) { }
            }
        });
        col.addView(permBtn);
        chooseBtn = new Dmc5Ui.Row(this);
        chooseBtn.setText("Choose Game Folder");
        chooseBtn.setOnClickListener(v -> {
            if (!hasAllFiles()) { permBtn.performClick(); return; }
            String saved = getSharedPreferences(PREFS, MODE_PRIVATE).getString(PREF_GAME_DIR, null);
            File start = saved != null && new File(saved).isDirectory() ? new File(saved)
                    : Environment.getExternalStorageDirectory();
            browseFolder(start);
        });
        col.addView(chooseBtn);
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        bar.setVisibility(View.GONE);
        Dmc5Ui.tint(bar);
        col.addView(bar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(14)));

        String[] menuNames = {"Data game", "Grafis", "Driver", "Frame generation", "Sistem", "Log"};
        pages = new LinearLayout[menuNames.length];
        menuBtns = new Button[menuNames.length];
        LinearLayout menuRow = new LinearLayout(this);
        menuRow.setOrientation(LinearLayout.VERTICAL);
        menuRow.setPadding(0, 0, 0, 0);
        for (int i = 0; i < menuNames.length; i++) {
            final int idx = i;
            Button mb = new Button(this);
            mb.setText(menuNames[i]);
            mb.setAllCaps(false);
            mb.setGravity(android.view.Gravity.CENTER_VERTICAL | android.view.Gravity.START);
            mb.setPadding(dp(14), 0, dp(8), 0);
            mb.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
            mb.setOnClickListener(v -> showPage(idx));
            menuBtns[i] = mb;
            LinearLayout.LayoutParams mlp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(48));
            mlp.setMargins(0, dp(2), 0, dp(2));
            menuRow.addView(mb, mlp);
        }
        rail.addView(menuRow);
        for (int i = 0; i < pages.length; i++) {
            pages[i] = new LinearLayout(this);
            pages[i].setOrientation(LinearLayout.VERTICAL);
            if (i != 0) pages[i].setBackground(new Dmc5Ui.Cut(this, getColor(R.color.dmc_panel), getColor(R.color.dmc_line), 0, false));
            pages[i].setPadding(dp(10), dp(10), dp(10), dp(10));
            pages[i].setVisibility(i == 0 ? View.VISIBLE : View.GONE);
        }

        LinearLayout.LayoutParams wp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f);

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(0, dp(8), 0, 0);
        play = new Button(this);
        play.setText(R.string.btn_play);
        play.setOnClickListener(v -> startGame());
        importBtn = new Dmc5Ui.Row(this);
        importBtn.setText(R.string.btn_import_folder);
        importBtn.setOnClickListener(v -> pickFolder());
        packBtn = new Dmc5Ui.Row(this);
        packBtn.setText(R.string.btn_import_pack);
        packBtn.setOnClickListener(v -> pickPack());
        cancelBtn = new Button(this);
        cancelBtn.setText(R.string.btn_cancel);
        cancelBtn.setVisibility(View.GONE);
        cancelBtn.setOnClickListener(v -> { if (importer != null) importer.cancel(); });
        row.addView(play, new LinearLayout.LayoutParams(dp(300), dp(64)));
        row.addView(cancelBtn, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));
        pages[0].addView(row);
        Button gpuBtn = new Dmc5Ui.Row(this);
        gpuBtn.setText("GPU Test (selected driver)");
        gpuBtn.setOnClickListener(v -> {
            try {
                System.loadLibrary("gpuprobe");
                SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
                VulkanDriverManager.CustomDriver cd = VulkanDriverManager.findSelected(this, p);
                status.setText(cd != null
                    ? nativeGpuProbe("custom", cd.dirPath, cd.libName, cd.name, getCacheDir().getAbsolutePath())
                    : nativeGpuProbe(p.getString(VulkanDriverManager.PREF_DRIVER_MODE, "system"), null, null, null, getCacheDir().getAbsolutePath()));
            }
            catch (Throwable e) { status.setText("GPU probe failed: " + e); }
        });
        pages[0].addView(gpuBtn, new LinearLayout.LayoutParams(dp(300), ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout settingsRow1 = new LinearLayout(this);
        settingsRow1.setOrientation(LinearLayout.HORIZONTAL);
        settingsRow1.setPadding(0, dp(8), 0, 0);
        presetBtn = new Dmc5Ui.Row(this);
        presetBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            String cur = p.getString(PREF_PRESET, defaultPreset());
            String next = "low".equals(cur) ? "balanced" : "balanced".equals(cur) ? "high" : "high".equals(cur) ? "custom" : "low";
            p.edit().putString(PREF_PRESET, next).apply();
            updateSettingButtons();
        });
        resBtn = new Dmc5Ui.Row(this);
        resBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            String cur = p.getString(PREF_RES, defaultRes());
            String next = RenderRes.next(cur);
            p.edit().putString(PREF_RES, next).apply();
            updateSettingButtons();
        });
        fpsBtn = new Dmc5Ui.Row(this);
        fpsBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            int cur = p.getInt(PREF_FPS, defaultFps());
            int next = (cur == 60) ? 48 : (cur == 48) ? 30 : 60;
            p.edit().putInt(PREF_FPS, next).apply();
            updateSettingButtons();
        });
        settingsRow1.addView(presetBtn, wp);
        settingsRow1.addView(resBtn, wp);
        final Button upscaleBtn = new Dmc5Ui.Row(this);
        final SharedPreferences up = getSharedPreferences(PREFS, MODE_PRIVATE);
        upscaleBtn.setText("Upscaler: " + (up.getBoolean("present_fsr", false) ? "SGSR 1" : "Off"));
        upscaleBtn.setOnClickListener(v -> {
            boolean on = !up.getBoolean("present_fsr", false);
            up.edit().putBoolean("present_fsr", on).apply();
            upscaleBtn.setText("Upscaler: " + (on ? "SGSR 1" : "Off"));
        });
        settingsRow1.addView(upscaleBtn, wp);
        settingsRow1.addView(fpsBtn, wp);
        pages[1].addView(settingsRow1);
        gfxMenu = new GfxMenu(this);
        pages[1].addView(gfxMenu.view());

        LinearLayout settingsRow2 = new LinearLayout(this);
        settingsRow2.setOrientation(LinearLayout.HORIZONTAL);
        settingsRow2.setPadding(0, dp(6), 0, 0);
        drvBtn = new Dmc5Ui.Row(this);
        drvBtn.setOnClickListener(v -> cycleDriver());
        importDrvBtn = new Dmc5Ui.Row(this);
        importDrvBtn.setText(R.string.btn_import_driver);
        importDrvBtn.setOnClickListener(v -> pickDriver());
        removeDrvBtn = new Dmc5Ui.Row(this);
        removeDrvBtn.setText(R.string.btn_remove_driver);
        removeDrvBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            VulkanDriverManager.CustomDriver cd = VulkanDriverManager.findSelected(this, p);
            if (cd != null) {
                VulkanDriverManager.remove(this, cd.id);
                p.edit().putString(VulkanDriverManager.PREF_DRIVER_MODE, "system").apply();
                updateSettingButtons();
                status.setText(R.string.drv_removed);
            }
        });
        touchBtn = new Dmc5Ui.Row(this);
        touchBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            String cur = p.getString(PREF_TOUCH, "auto");
            String next = "auto".equals(cur) ? "on" : "on".equals(cur) ? "off" : "auto";
            p.edit().putString(PREF_TOUCH, next).apply();
            updateSettingButtons();
        });
        settingsRow2.addView(drvBtn, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1.3f));
        settingsRow2.addView(importDrvBtn, wp);
        settingsRow2.addView(removeDrvBtn, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));
        settingsRow2.addView(touchBtn, wp);
        pages[2].addView(settingsRow2);

        LinearLayout settingsRow3 = new LinearLayout(this);
        settingsRow3.setOrientation(LinearLayout.HORIZONTAL);
        settingsRow3.setPadding(0, dp(6), 0, 0);
        hudBtn = new Dmc5Ui.Row(this);
        hudBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            p.edit().putBoolean(PREF_FPS_HUD, !p.getBoolean(PREF_FPS_HUD, false)).apply();
            updateSettingButtons();
        });
        turboBtn = new Dmc5Ui.Row(this);
        turboBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            p.edit().putBoolean(PREF_ADRENO_TURBO, !p.getBoolean(PREF_ADRENO_TURBO, false)).apply();
            updateSettingButtons();
        });
        perfLogBtn = new Dmc5Ui.Row(this);
        perfLogBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            p.edit().putBoolean(PREF_PERF_LOG, !p.getBoolean(PREF_PERF_LOG, false)).apply();
            updateSettingButtons();
        });
        settingsRow3.addView(hudBtn, wp);
        settingsRow3.addView(turboBtn, wp);
        settingsRow3.addView(perfLogBtn, wp);
        pages[4].addView(settingsRow3);

        LinearLayout settingsRow4 = new LinearLayout(this);
        settingsRow4.setOrientation(LinearLayout.HORIZONTAL);
        settingsRow4.setPadding(0, dp(6), 0, 0);
        cpuBtn = new Dmc5Ui.Row(this);
        cpuBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            String cur = p.getString(PREF_CPU_CORES, "auto");
            String next = "auto".equals(cur) ? "6" : "6".equals(cur) ? "4" : "4".equals(cur) ? "8" : "auto";
            p.edit().putString(PREF_CPU_CORES, next).apply();
            updateSettingButtons();
        });
        shaderBtn = new Dmc5Ui.Row(this);
        shaderBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            String cur = p.getString(PREF_SHADER_THREADS, "2");
            String next = "2".equals(cur) ? "4" : "2";
            p.edit().putString(PREF_SHADER_THREADS, next).apply();
            updateSettingButtons();
        });
        aspectBtn = new Dmc5Ui.Row(this);
        aspectBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            String cur = p.getString(PREF_ASPECT, "16_9");
            String next = "full".equals(cur) ? "16_9" : "full";
            p.edit().putString(PREF_ASPECT, next).apply();
            updateSettingButtons();
        });
        settingsRow4.addView(cpuBtn, wp);
        settingsRow4.addView(shaderBtn, wp);
        settingsRow4.addView(aspectBtn, wp);
        pages[4].addView(settingsRow4);

        LinearLayout settingsRow5 = new LinearLayout(this);
        settingsRow5.setOrientation(LinearLayout.HORIZONTAL);
        settingsRow5.setPadding(0, dp(6), 0, 0);
        interlacedBtn = new Dmc5Ui.Row(this);
        interlacedBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            String cur = p.getString(PREF_INTERLACED, "auto");
            String next = "auto".equals(cur) ? "on" : "on".equals(cur) ? "off" : "auto";
            p.edit().putString(PREF_INTERLACED, next).apply();
            updateSettingButtons();
        });
        gpuProfBtn = new Dmc5Ui.Row(this);
        gpuProfBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            p.edit().putBoolean(PREF_GPU_PROF, !p.getBoolean(PREF_GPU_PROF, false)).apply();
            updateSettingButtons();
        });
        settingsRow5.addView(interlacedBtn, wp);
        settingsRow5.addView(gpuProfBtn, wp);
        pages[1].addView(settingsRow5);

        LinearLayout settingsRow6 = new LinearLayout(this);
        settingsRow6.setOrientation(LinearLayout.HORIZONTAL);
        settingsRow6.setPadding(0, dp(6), 0, 0);
        frameQueueBtn = new Dmc5Ui.Row(this);
        frameQueueBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            int cur = p.getInt(PREF_FRAME_QUEUE, 1);
            int next = (cur == 1) ? 2 : (cur == 2) ? 3 : 1;
            p.edit().putInt(PREF_FRAME_QUEUE, next).apply();
            updateSettingButtons();
        });
        tbdrSafeBtn = new Dmc5Ui.Row(this);
        tbdrSafeBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            p.edit().putBoolean(PREF_TBDR_SAFE, !p.getBoolean(PREF_TBDR_SAFE, false)).apply();
            updateSettingButtons();
        });
        settingsRow6.addView(frameQueueBtn, wp);
        settingsRow6.addView(tbdrSafeBtn, wp);
        pages[2].addView(settingsRow6);

        LinearLayout settingsRow7 = new LinearLayout(this);
        settingsRow7.setOrientation(LinearLayout.HORIZONTAL);
        settingsRow7.setPadding(0, dp(6), 0, 0);
        dxvkBtn = new Dmc5Ui.Row(this);
        dxvkBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            String cur = p.getString(PREF_DXVK_VER, "2.6.9");
            String next = "2.6.9".equals(cur) ? "3.2.1" : "3.2.1".equals(cur) ? "1.9.2" : "2.6.9";
            p.edit().putString(PREF_DXVK_VER, next).apply();
            updateSettingButtons();
        });
        asyncBtn = new Dmc5Ui.Row(this);
        asyncBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            String cur = p.getString(PREF_DXVK_ASYNC, "auto");
            String next = isMaliDevice() ? ("async".equals(cur) ? "off" : "async")
                : "gpl_async".equals(cur) ? "async" : "async".equals(cur) ? "off" : "gpl_async";
            p.edit().putString(PREF_DXVK_ASYNC, next).apply();
            updateSettingButtons();
        });
        vramBtn = new Dmc5Ui.Row(this);
        vramBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            String cur = p.getString(PREF_VRAM_MB, "auto");
            String next = "auto".equals(cur) ? "512" : "512".equals(cur) ? "1024" : "1024".equals(cur) ? "2048" : "2048".equals(cur) ? "3072"
                    : "3072".equals(cur) ? "4096" : "4096".equals(cur) ? "6144" : "auto";
            p.edit().putString(PREF_VRAM_MB, next).apply();
            updateSettingButtons();
        });
        rumbleBtn = new Dmc5Ui.Row(this);
        rumbleBtn.setOnClickListener(v -> {
            SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
            int cur = p.getInt(PREF_RUMBLE, 3);
            int next = (cur == 3) ? 1 : (cur == 1) ? 2 : (cur == 2) ? 0 : 3;
            p.edit().putInt(PREF_RUMBLE, next).apply();
            updateSettingButtons();
        });
        settingsRow7.addView(dxvkBtn, wp);
        settingsRow7.addView(asyncBtn, wp);
        settingsRow7.addView(vramBtn, wp);
        settingsRow7.addView(rumbleBtn, wp);
        pages[2].addView(settingsRow7);
        TextView fgNote = new TextView(this);
        fgNote.setText("Frame generation belum aktif di build ini: tombol di bawah belum berpengaruh ke game.");
        fgNote.setTextColor(getColor(R.color.dmc_ash));
        fgNote.setPadding(dp(20), dp(10), dp(20), dp(10));
        pages[3].addView(fgNote);
        LinearLayout fr1 = fgRow();
        fgBtn = fgButton(fr1, v -> { SharedPreferences p = fgPrefs(); p.edit().putBoolean(PREF_LSFG_ON, !p.getBoolean(PREF_LSFG_ON, false)).apply(); updateSettingButtons(); });
        fgGenBtn = fgButton(fr1, v -> { SharedPreferences p = fgPrefs(); p.edit().putString(PREF_LSFG_GEN, "builtin".equals(p.getString(PREF_LSFG_GEN, "lossless")) ? "lossless" : "builtin").apply(); updateSettingButtons(); });
        LinearLayout fr2 = fgRow();
        importLsfgBtn = fgButton(fr2, v -> pickLossless());
        removeLsfgBtn = fgButton(fr2, v -> { lsfgDll(this).delete(); updateSettingButtons(); status.setText("Lossless.dll removed"); }); removeLsfgBtn.setText("Remove");
        LinearLayout fr3 = fgRow();
        fgModelBtn = fgButton(fr3, v -> { SharedPreferences p = fgPrefs(); p.edit().putString(PREF_LSFG_MODEL, "4.0".equals(p.getString(PREF_LSFG_MODEL, "3.1")) ? "3.1" : "4.0").apply(); updateSettingButtons(); });
        fgMultBtn = fgButton(fr3, v -> { SharedPreferences p = fgPrefs(); int c = p.getInt(PREF_LSFG_MULT, 2); p.edit().putInt(PREF_LSFG_MULT, c >= 4 ? 2 : c + 1).apply(); updateSettingButtons(); });
        fgFlowBtn = fgButton(fr3, v -> { SharedPreferences p = fgPrefs(); int c = p.getInt(PREF_LSFG_FLOW, 25); p.edit().putInt(PREF_LSFG_FLOW, c == 25 ? 50 : c == 50 ? 100 : 25).apply(); updateSettingButtons(); });
        updateSettingButtons();

        LinearLayout toolsRow = new LinearLayout(this);
        toolsRow.setOrientation(LinearLayout.HORIZONTAL);
        toolsRow.setPadding(0, dp(6), 0, 0);
        if (BuildConfig.LAZY_JIT) {
            clearJitBtn = new Dmc5Ui.Row(this);
            clearJitBtn.setOnClickListener(v -> {
                File u = userDir(this);
                deleteRecursive(jitCacheDir(this));
                deleteRecursive(new File(u, "dxvk_cache"));
                deleteRecursive(new File(u, "dxvk269_cache"));
                deleteRecursive(new File(u, "mesa_cache"));
                deleteRecursive(new File(getCacheDir(), "mesa_cache"));
                new File(u, "app_process64.dxvk-cache").delete();
                new File(u, "vk_pipeline.cache").delete();
                updateJitCacheButton();
                status.setText(R.string.status_jit_cache_cleared);
            });
            toolsRow.addView(clearJitBtn, wp);
            updateJitCacheButton();
        }
        copyLogBtn = new Dmc5Ui.Row(this);
        copyLogBtn.setText(R.string.btn_copy_log);
        copyLogBtn.setOnClickListener(v -> copyRuntimeLog());
        toolsRow.addView(copyLogBtn, wp);
        exportLogBtn = new Dmc5Ui.Row(this);
        exportLogBtn.setText(R.string.btn_export_log);
        exportLogBtn.setOnClickListener(v -> exportRuntimeLog());
        toolsRow.addView(exportLogBtn, wp);
        pages[5].addView(toolsRow);

        helpView = new TextView(this);
        helpView.setTextColor(getColor(R.color.dmc_ash));
        helpView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        helpView.setPadding(dp(20), dp(14), dp(20), dp(14));
        pages[5].addView(helpView);

        assemble(menuNames, row, new View[]{title, credit, tg, sub});
        bgView.setScaleX(1.12f); bgView.setScaleY(1.12f);
        android.animation.ObjectAnimator zoom = android.animation.ObjectAnimator.ofFloat(bgView, "scaleX", 1.12f, 1.24f);
        zoom.setDuration(14000);
        zoom.setRepeatMode(android.animation.ValueAnimator.REVERSE);
        zoom.setRepeatCount(android.animation.ValueAnimator.INFINITE);
        zoom.start();
        android.animation.ObjectAnimator zoomY = android.animation.ObjectAnimator.ofFloat(bgView, "scaleY", 1.12f, 1.24f);
        zoomY.setDuration(14000);
        zoomY.setRepeatMode(android.animation.ValueAnimator.REVERSE);
        zoomY.setRepeatCount(android.animation.ValueAnimator.INFINITE);
        zoomY.start();
        showPage(0);
        refresh();
        if (b == null && !getIntent().getBooleanExtra("autostart", false)) showTitleScreen();
        if (getIntent().getBooleanExtra("autostart", false) && GameImporter.installed(gameDir(this))) {
            startGame();
        }
    }


    private void showPage(int idx) {
        if (pages == null) return;
        if (heading != null) {
            crumb.setText("Devil May Cry 5  /  0" + (idx + 1) + " of 0" + pages.length);
            heading.setText(PAGE_TITLES[idx]);
            blurb.setText(PAGE_BLURBS[idx]);
            for (int i = 2; i < info.getChildCount(); i++) info.getChildAt(i).setVisibility(idx == 0 ? View.VISIBLE : View.GONE);
        }
        for (int i = 0; i < pages.length; i++) {
            boolean sel = i == idx;
            pages[i].setVisibility(sel ? View.VISIBLE : View.GONE);
            if (sel) {
                pages[i].setAlpha(0f);
                pages[i].setTranslationX(dp(60));
                pages[i].animate().alpha(1f).translationX(0).setDuration(280).start();
            }
            menuBtns[i].setSelected(sel);
        }
        if (bgView != null) bgView.animate().translationX(-dp(14) * idx).setDuration(500).start();
    }

    @Override protected void onResume() {
        super.onResume();
        updateJitCacheButton();
        updateSettingButtons();
        if (play != null && importer == null) refresh();
        if (updateHome != null) updateHome.run();
    }

    private void refresh() {
        if (permBtn != null) permBtn.setVisibility(hasAllFiles() ? View.GONE : View.VISIBLE);
        File target = bestImportDir(this);
        String targetKind = getString(isSdCard(this, target) ? R.string.status_source_sdcard : R.string.status_source_internal);
        File obb = getObbDir();
        helpView.setText(getString(R.string.help_text,
                targetKind,
                GameImporter.freeBytes(target) / 1e9,
                target.getAbsolutePath(),
                obb != null ? obb.getAbsolutePath() : "Android/obb/com.shakahuang.dmc5recomp",
                saveDir(this).getAbsolutePath(),
                userDir(this).getAbsolutePath()));

        File found = gameDir(this);
        boolean ok = GameImporter.installed(found);
        List<File> packSearch = new ArrayList<>(allObbDirs(this));
        packSearch.add(GameImporter.HUB_FALLBACK);
        File pack = ok ? null : GameImporter.findPack(packSearch);
        if (pack != null && importer == null) { unpack(pack, pack::delete); return; }
        play.setEnabled(ok);
        if (updateHome != null) updateHome.run();
        if (ok) {
            String src;
            if (isSdCard(this, found)) src = getString(R.string.status_source_sdcard);
            else if (obb != null && found.getAbsolutePath().startsWith(obb.getAbsolutePath())) src = getString(R.string.status_source_hub);
            else src = getString(R.string.status_source_internal);
            status.setText(getString(R.string.status_data_found, src, found.getAbsolutePath()));
        } else {
            status.setText(R.string.status_no_data);
        }
    }

    private void setBusy(boolean busy) {
        play.setEnabled(!busy && GameImporter.installed(gameDir(this)));
        if (updateHome != null) updateHome.run();
        importBtn.setEnabled(!busy);
        packBtn.setEnabled(!busy);
        cancelBtn.setVisibility(busy ? View.VISIBLE : View.GONE);
        bar.setVisibility(busy ? View.VISIBLE : View.GONE);
    }

    private void unpack(File pack, Runnable afterwards) {
        setBusy(true);
        File dest = bestImportDir(this);
        importer = new GameImporter(this, dest, (file, done, total, bps) -> ui.post(() -> {
            bar.setProgress(total > 0 ? (int) (done * 1000 / total) : 0);
            String rate = bps > 0 ? String.format(Locale.ROOT, " (%.0f MB/s)", bps / 1e6) : "";
            status.setText(getString(R.string.progress_extracting, file, done / 1e9, total / 1e9, rate));
        }));
        final GameImporter imp = importer;
        final android.os.ParcelFileDescriptor pfd = packFd;
        new Thread(() -> {
            GameImporter.Result r;
            if (pfd != null) {
                try (java.io.FileInputStream fis = new java.io.FileInputStream(pfd.getFileDescriptor())) {
                    r = imp.extractPack(fis.getChannel(), afterwards);
                } catch (Exception e) {
                    r = new GameImporter.Result(false, getString(R.string.imp_extract_failed, String.valueOf(e.getMessage())));
                }
            } else {
                r = imp.extractPack(pack, afterwards);
            }
            final GameImporter.Result res = r;
            ui.post(() -> {
                importer = null;
                if (packFd != null) { try { packFd.close(); } catch (Exception ignored) { } packFd = null; }
                setBusy(false);
                refresh();
                boolean ok = GameImporter.installed(gameDir(this));
                play.setEnabled(ok);
                if (updateHome != null) updateHome.run();
        if (updateHome != null) updateHome.run();
                status.setText(ok ? getString(R.string.status_ready_to_play, res.message) : res.message);
            });
        }, "unpack").start();
    }

    private void startGame() {
        SharedPreferences p = getSharedPreferences(PREFS, MODE_PRIVATE);
        Intent i = new Intent(this, Dmc5Activity.class);
        i.putExtra("game_dir", gameDir(this).getAbsolutePath());
        i.putExtra("user_dir", userDir(this).getAbsolutePath());
        i.putExtra("save_dir", saveDir(this).getAbsolutePath());
        i.putExtra("res_mode", p.getString(PREF_RES, defaultRes()));
        i.putExtra("gfx_preset", p.getString(PREF_PRESET, defaultPreset()));
        i.putExtra("fps_cap", p.getInt(PREF_FPS, defaultFps()));
        i.putExtra("touch_mode", p.getString(PREF_TOUCH, "auto"));
        i.putExtra("fps_hud", p.getBoolean(PREF_FPS_HUD, false));
        i.putExtra("adreno_turbo", p.getBoolean(PREF_ADRENO_TURBO, false));
        i.putExtra("perf_log", p.getBoolean(PREF_PERF_LOG, false));
        i.putExtra("cpu_cores", p.getString(PREF_CPU_CORES, "auto"));
        i.putExtra("shader_threads", p.getString(PREF_SHADER_THREADS, "2"));
        i.putExtra("aspect_mode", p.getString(PREF_ASPECT, "16_9"));
        i.putExtra("interlaced_mode", p.getString(PREF_INTERLACED, "auto"));
        i.putExtra("gpu_prof", p.getBoolean(PREF_GPU_PROF, false));
        i.putExtra("frame_queue", p.getInt(PREF_FRAME_QUEUE, 1));
        i.putExtra("tbdr_safe", p.getBoolean(PREF_TBDR_SAFE, false));
        String overrideDxvk = getIntent() != null ? getIntent().getStringExtra("dxvk_ver") : null;
        i.putExtra("dxvk_ver", overrideDxvk != null ? overrideDxvk : p.getString(PREF_DXVK_VER, "2.6.9"));
        i.putExtra("dxvk_async", p.getString(PREF_DXVK_ASYNC, "auto"));
        i.putExtra("vram_mb", p.getString(PREF_VRAM_MB, "auto"));
        i.putExtra("rumble_mode", p.getInt(PREF_RUMBLE, 3));
        i.putExtra("mouse_sens", p.getFloat(PREF_MOUSE_SENS, 1.0f));
        VulkanDriverManager.CustomDriver cd = VulkanDriverManager.findSelected(this, p);
        if (cd != null) {
            i.putExtra("vk_driver", "custom");
            i.putExtra("vk_dir", cd.dirPath);
            i.putExtra("vk_lib", cd.libName);
            i.putExtra("vk_name", cd.name);
        } else {
            i.putExtra("vk_driver", p.getString(VulkanDriverManager.PREF_DRIVER_MODE, "system"));
        }
        startActivity(i);
    }


    /** Folder browser over real paths (needs All Files Access). */
    private void browseFolder(File dir) {
        File[] kids = dir.listFiles(f -> f.isDirectory() && !f.getName().startsWith("."));
        List<File> dirs = new ArrayList<>();
        if (kids != null) java.util.Collections.addAll(dirs, kids);
        dirs.sort((x, y) -> x.getName().compareToIgnoreCase(y.getName()));
        File parent = dir.getParentFile();
        boolean hasParent = parent != null
                && dir.getAbsolutePath().length() > Environment.getExternalStorageDirectory().getAbsolutePath().length();
        List<String> names = new ArrayList<>();
        if (hasParent) names.add("\u2B06  ..");
        for (File d : dirs) names.add("\uD83D\uDCC1  " + d.getName() + (GameImporter.installed(d) ? "   \u2713 game found" : ""));
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(dp(20), dp(16), dp(20), dp(8));
        box.setBackgroundColor(getColor(R.color.dmc_charcoal));
        TextView title = new TextView(this);
        title.setText("Choose Game Folder");
        title.setTextColor(getColor(R.color.dmc_bone));
        Dmc5Ui.type(title, 20, true, 0.14f);
        box.addView(title);
        box.addView(Dmc5Ui.divider(this, getColor(R.color.dmc_crimson)), new LinearLayout.LayoutParams(-1, dp(14)));
        TextView path = new TextView(this);
        path.setText(dir.getAbsolutePath());
        path.setTextColor(getColor(R.color.dmc_ash));
        path.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        path.setPadding(0, dp(4), 0, dp(12));
        box.addView(path);
        android.widget.ListView list = new android.widget.ListView(this);
        list.setDivider(new android.graphics.drawable.ColorDrawable(getColor(R.color.dmc_line)));
        list.setDividerHeight(1);
        list.setSelector(new android.graphics.drawable.ColorDrawable(getColor(R.color.dmc_glow)));
        list.setAdapter(new android.widget.ArrayAdapter<String>(this, android.R.layout.simple_list_item_1, names) {
            @Override public android.view.View getView(int pos, android.view.View v, android.view.ViewGroup p) {
                TextView t = (TextView) super.getView(pos, v, p);
                t.setTextColor(getColor(R.color.dmc_bone));
                t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
                t.setPadding(dp(12), dp(14), dp(12), dp(14));
                return t;
            }
        });
        box.addView(list, new LinearLayout.LayoutParams(-1, dp(320)));
        android.app.AlertDialog dlg = new android.app.AlertDialog.Builder(this)
                .setView(box)
                .setPositiveButton("Use this folder", (d, w) -> {
                    if (GameImporter.installed(dir)) {
                        getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                                .putString(PREF_GAME_DIR, dir.getAbsolutePath()).apply();
                        refresh();
                    } else {
                        status.setText("DevilMayCry5.exe / re_chunk_000.pak not found in " + dir.getAbsolutePath());
                    }
                })
                .setNegativeButton(android.R.string.cancel, null)
                .create();
        list.setOnItemClickListener((p, v, pos, id) -> {
            dlg.dismiss();
            if (hasParent && pos == 0) browseFolder(parent);
            else browseFolder(dirs.get(pos - (hasParent ? 1 : 0)));
        });
        dlg.show();
        dlg.getButton(android.app.AlertDialog.BUTTON_POSITIVE).setTextColor(getColor(R.color.dmc_crimson));
        dlg.getButton(android.app.AlertDialog.BUTTON_NEGATIVE).setTextColor(getColor(R.color.dmc_ash));
    }

    private void pickPack() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_MIME_TYPES, new String[] { "application/zip", "application/x-zip-compressed", "application/octet-stream" });
        startActivityForResult(i, PICK_PACK);
    }

    private SharedPreferences fgPrefs() { return getSharedPreferences(PREFS, MODE_PRIVATE); }
    private LinearLayout fgRow() { LinearLayout r = new LinearLayout(this); r.setOrientation(LinearLayout.HORIZONTAL); r.setPadding(0, dp(6), 0, 0); pages[3].addView(r); return r; }
    private Button fgButton(LinearLayout row, View.OnClickListener l) { Button b = new Dmc5Ui.Row(this); b.setOnClickListener(l); row.addView(b, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f)); return b; }
    private void pickLossless() { Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("*/*"); startActivityForResult(i, PICK_LSFG); }
    private void pickDriver() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        startActivityForResult(i, PICK_DRIVER);
    }

    private void pickFolder() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        startActivityForResult(i, PICK_FOLDER);
    }

    @Override protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (req == EXPORT_LOG && res == RESULT_OK && data != null && data.getData() != null) {
            Uri uri = data.getData();
            new Thread(() -> {
                try {
                    byte[] payload = buildExportLog().getBytes(StandardCharsets.UTF_8);
                    try (java.io.OutputStream os = getContentResolver().openOutputStream(uri, "wt")) {
                        if (os == null) throw new java.io.IOException("openOutputStream returned null");
                        os.write(payload);
                        os.flush();
                    }
                    int kb = Math.max(1, (payload.length + 1023) / 1024);
                    ui.post(() -> status.setText(getString(R.string.status_log_exported, kb)));
                } catch (Exception e) {
                    ui.post(() -> status.setText(getString(R.string.status_log_export_failed, String.valueOf(e.getMessage()))));
                }
            }, "log-export").start();
            return;
        }
        if (req == PICK_DRIVER && res == RESULT_OK && data != null && data.getData() != null) {
            Uri uri = data.getData();
            new Thread(() -> {
                try {
                    VulkanDriverManager.CustomDriver drv = VulkanDriverManager.importUri(this, uri);
                    getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                            .putString(VulkanDriverManager.PREF_DRIVER_MODE, "custom:" + drv.id).apply();
                    ui.post(() -> {
                        updateSettingButtons();
                        status.setText(getString(R.string.drv_imported, drv.name));
                    });
                } catch (Exception e) {
                    ui.post(() -> status.setText(getString(R.string.drv_import_failed, String.valueOf(e.getMessage()))));
                }
            }, "drv-import").start();
            return;
        }
        if (req == PICK_LSFG && res == RESULT_OK && data != null && data.getData() != null) {
            Uri uri = data.getData();
            new Thread(() -> {
                try {
                    java.io.File dst = lsfgDll(this); dst.getParentFile().mkdirs();
                    java.io.File tmp = new java.io.File(dst.getParentFile(), "Lossless.dll.tmp");
                    try (java.io.InputStream in = getContentResolver().openInputStream(uri); java.io.OutputStream os = new java.io.FileOutputStream(tmp)) {
                        if (in == null) throw new java.io.IOException("cannot open file");
                        byte[] buf = new byte[65536]; int n; while ((n = in.read(buf)) > 0) os.write(buf, 0, n);
                    }
                    byte[] magic = new byte[2];
                    try (java.io.InputStream in = new java.io.FileInputStream(tmp)) { if (in.read(magic) != 2) throw new java.io.IOException("empty file"); }
                    if (magic[0] != 77 || magic[1] != 90 || tmp.length() < 1048576) { tmp.delete(); throw new java.io.IOException("not a Lossless.dll (bad PE / too small)"); }
                    if (dst.exists()) dst.delete();
                    if (!tmp.renameTo(dst)) throw new java.io.IOException("cannot save Lossless.dll");
                    fgPrefs().edit().putBoolean(PREF_LSFG_ON, true).putString(PREF_LSFG_GEN, "lossless").apply();
                    ui.post(() -> { updateSettingButtons(); status.setText("Lossless.dll imported (" + (dst.length() / 1048576) + " MB), frame generation on"); });
                } catch (Exception e) {
                    ui.post(() -> status.setText("Lossless.dll import failed: " + e.getMessage()));
                }
            }, "lsfg-import").start();
            return;
        }
        if (req == PICK_PACK && res == RESULT_OK && data != null && data.getData() != null) {
            Uri doc = data.getData();
            try {
                packFd = getContentResolver().openFileDescriptor(doc, "r");
                if (packFd == null) { status.setText(R.string.status_pack_unreadable); return; }
                unpack(null, () -> {
                    try { android.provider.DocumentsContract.deleteDocument(getContentResolver(), doc); } catch (Exception ignored) { }
                });
            } catch (Exception e) {
                status.setText(getString(R.string.status_pack_unreadable_err, String.valueOf(e.getMessage())));
            }
            return;
        }
        if (req != PICK_FOLDER || res != RESULT_OK || data == null || data.getData() == null) return;
        Uri tree = data.getData();
        setBusy(true);
        File dest = bestImportDir(this);
        importer = new GameImporter(this, dest, (file, done, total, bps) -> ui.post(() -> {
            bar.setProgress(total > 0 ? (int) (done * 1000 / total) : 0);
            String rate = bps > 0 ? String.format(Locale.ROOT, " (%.0f MB/s)", bps / 1e6) : "";
            status.setText(getString(R.string.progress_copying, file, done / 1e9, total / 1e9, rate));
        }));
        new Thread(() -> {
            GameImporter.Result r = importer.importTree(tree);
            ui.post(() -> {
                importer = null;
                setBusy(false);
                refresh();
                if (!r.ok || !GameImporter.installed(gameDir(this))) status.setText(r.message);
                else status.setText(getString(R.string.status_ready_to_play, r.message));
            });
        }, "import").start();
    }
}
