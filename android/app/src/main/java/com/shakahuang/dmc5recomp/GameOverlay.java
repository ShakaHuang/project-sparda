package com.shakahuang.dmc5recomp;

import android.app.Activity;
import android.content.SharedPreferences;
import android.graphics.drawable.GradientDrawable;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.RelativeLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/** In-game pause panel. Only settings that are safe to change while the renderer runs apply live;
 *  the rest are saved for the next start and say so. */
final class GameOverlay {
    private final Activity a;
    private final PadView pad;
    private final SharedPreferences p;
    private final RelativeLayout root;
    private final LinearLayout list;
    private final Dmc5Ui.Row[] rows = new Dmc5Ui.Row[10];

    GameOverlay(Activity a, ViewGroup parent, PadView pad) {
        this.a = a;
        this.pad = pad;
        p = a.getSharedPreferences(Launcher.PREFS, Activity.MODE_PRIVATE);
        root = new RelativeLayout(a);
        root.setClickable(true);
        root.setVisibility(View.GONE);
        list = new LinearLayout(a);
        list.setOrientation(LinearLayout.VERTICAL);
        TextView title = new TextView(a);
        title.setText("Jeda");
        title.setTypeface(Dmc5Ui.font(a, true));
        title.setTextSize(28);
        title.setTextColor(0xFFE8E2DA);
        list.addView(title);
        add(0, () -> p.edit().putInt(Launcher.PREF_FPS, next(p.getInt(Launcher.PREF_FPS, 30), 30, 48, 60)).apply());
        add(1, () -> flip("frame_pacing", true));
        add(2, () -> p.edit().putInt("brightness", next(p.getInt("brightness", 100), 30, 40, 50, 60, 70, 80, 90, 100)).apply());
        add(3, () -> p.edit().putInt("volume", next(p.getInt("volume", 100), 0, 20, 40, 60, 80, 100)).apply());
        add(4, () -> flip(Launcher.PREF_FPS_HUD, false));
        add(5, () -> flip("corner_btn", true));
        add(6, () -> {
            String[] all = RenderRes.ALL;
            String cur = RenderRes.normalize(p.getString(Launcher.PREF_RES, "360"));
            p.edit().putString(Launcher.PREF_RES, RenderRes.next(cur)).apply();
        });
        add(7, () -> flip("vsync", false));
        add(8, () -> { close(); pad.openDrawer(); });
        add(9, this::close);
        ScrollView sv = new ScrollView(a);
        sv.addView(list);
        int pad24 = (int) Dmc5Ui.px(a, 24);
        sv.setPadding(pad24, pad24 / 2, pad24, pad24 / 2);
        sv.setBackground(new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT,
                new int[]{0xE60A090B, 0xD90A090B}));
        root.addView(sv, new RelativeLayout.LayoutParams((int) Dmc5Ui.px(a, 480), -1));
        parent.addView(root, new RelativeLayout.LayoutParams(-1, -1));
        refresh();
        brightness();
    }

    private void add(int i, Runnable change) {
        Dmc5Ui.Row r = new Dmc5Ui.Row(a);
        r.setFocusableInTouchMode(false);
        r.setOnClickListener(v -> {
            change.run();
            if (i < 8) { refresh(); apply(); }
        });
        rows[i] = r;
        list.addView(r, new LinearLayout.LayoutParams(-1, (int) Dmc5Ui.px(a, 42)));
    }

    private void flip(String key, boolean def) { p.edit().putBoolean(key, !p.getBoolean(key, def)).apply(); }

    private static int next(int cur, int... values) {
        for (int i = 0; i < values.length; i++) if (values[i] == cur) return values[(i + 1) % values.length];
        return values[0];
    }

    private void refresh() {
        rows[0].setText("Batas FPS: " + p.getInt(Launcher.PREF_FPS, 30));
        rows[1].setText("Frame pacing: " + (p.getBoolean("frame_pacing", true) ? "Halus" : "Mati"));
        rows[2].setText("Kecerahan: " + p.getInt("brightness", 100) + "%");
        rows[3].setText("Volume: " + p.getInt("volume", 100) + "%");
        rows[4].setText("Penghitung FPS: " + (p.getBoolean(Launcher.PREF_FPS_HUD, false) ? "Tampil" : "Sembunyi"));
        rows[5].setText("Tombol sudut: " + (p.getBoolean("corner_btn", true) ? "Tampil" : "Sembunyi"));
        rows[6].setText("Resolusi (restart): " + RenderRes.normalize(p.getString(Launcher.PREF_RES, "360")) + "p");
        rows[7].setText("VSync (restart): " + (p.getBoolean("vsync", false) ? "Nyala" : "Mati"));
        rows[8].setText("Kontrol sentuh");
        rows[9].setText("Lanjutkan");
    }

    private void brightness() {
        WindowManager.LayoutParams lp = a.getWindow().getAttributes();
        int b = p.getInt("brightness", 100);
        lp.screenBrightness = b >= 100 ? WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE : b / 100f;
        a.getWindow().setAttributes(lp);
    }

    private void apply() {
        brightness();
        pad.setFpsOverlay(p.getBoolean(Launcher.PREF_FPS_HUD, false));
        Dmc5Activity.nativeSetLive(p.getInt(Launcher.PREF_FPS, 30), p.getBoolean("frame_pacing", true),
                isOpen(), p.getInt("volume", 100) / 100f);
    }

    boolean isOpen() { return root.getVisibility() == View.VISIBLE; }

    void open() {
        if (isOpen()) return;
        Dmc5Activity.nativeSetPad(0, 0, 0, 0, 0, 0, 0);
        refresh();
        root.setVisibility(View.VISIBLE);
        root.bringToFront();
        root.setTranslationX(-Dmc5Ui.px(a, 60));
        root.setAlpha(0f);
        root.animate().translationX(0).alpha(1f).setDuration(180).start();
        apply();
    }

    void close() {
        root.setVisibility(View.GONE);
        apply();
        pad.invalidate();
    }

    /** D-pad / keyboard navigation while open. */
    void key(KeyEvent e) {
        if (e.getAction() != KeyEvent.ACTION_DOWN) return;
        int at = 0;
        for (int i = 0; i < rows.length; i++) if (rows[i].isFocused()) at = i;
        int k = e.getKeyCode();
        if (k == KeyEvent.KEYCODE_DPAD_UP || k == KeyEvent.KEYCODE_DPAD_DOWN) {
            View r = rows[(at + (k == KeyEvent.KEYCODE_DPAD_UP ? rows.length - 1 : 1)) % rows.length];
            r.setFocusableInTouchMode(true);
            r.requestFocus();
            r.setFocusableInTouchMode(false);
        } else if (k == KeyEvent.KEYCODE_BUTTON_A || k == KeyEvent.KEYCODE_ENTER) {
            rows[at].performClick();
        } else {
            rows[at].onKeyDown(k, e);
        }
    }
}
