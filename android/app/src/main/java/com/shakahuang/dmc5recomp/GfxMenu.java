package com.shakahuang.dmc5recomp;

import android.app.Activity;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Graphics options mirroring the in-game RE Engine menu.
 *  Each row cycles Preset -> values. Only non-Preset values are
 *  serialized into gfx_overrides for HP_DMC5_GFX in native. */
final class GfxMenu {
    // key, label, config values, value labels
    private static final Object[][] OPTS = {
        {"winmode", "Display Mode", new int[]{0,1,2}, new String[]{"Window","Fullscreen","Borderless"}},
        {"rmethod", "Rendering Method", new int[]{0,1}, new String[]{"Normal","Interlaced"}},
        {"imgq", "Image Quality", new int[]{0,1,2,3,4,5,6,7,8,9,10}, new String[]{"50%","60%","70%","80%","90%","100%","110%","120%","130%","140%","150%"}},
        {"fsr", "FidelityFX Super Resolution", new int[]{0,1,2,3,4}, new String[]{"Ultra Quality","Quality","Balanced","Performance","Ultra Performance"}},
        {"tex", "Texture Quality", new int[]{1,2,3,4,5,6}, new String[]{"Low","Medium","High (1 GB)","High (2 GB)","High (3 GB)","High (4 GB)"}},
        {"samp", "Texture Filtering", new int[]{0,1,2,3,4,5}, new String[]{"Bilinear","Trilinear","ANISO x2","ANISO x4","ANISO x8","ANISO x16"}},
        {"mesh", "Mesh Quality", new int[]{0,1,2,3}, new String[]{"Low","Medium","High","Max"}},
        {"aa", "Anti-Aliasing", new int[]{0,1,2,3}, new String[]{"Off","FXAA","TAA","FXAA+TAA"}},
        {"shd", "Shadow Quality", new int[]{0,1,2,3,4}, new String[]{"Low","Medium","High","Max","Max+"}},
        {"shdcache", "Shadow Cache", new int[]{0,1}, new String[]{"On","Off"}},
        {"ao", "Ambient Occlusion", new int[]{0,1,2}, new String[]{"Off","SSAO","HBAO+"}},
        {"vol", "Volume Light Quality", new int[]{0,1,2}, new String[]{"Low","Medium","High"}},
        {"refl", "Screen Space Reflection", new int[]{0,1}, new String[]{"On","Off"}},
        {"ssss", "Subsurface Scattering", new int[]{0,1}, new String[]{"On","Off"}},
        {"cshd", "Contact Shadows", new int[]{0,1}, new String[]{"On","Off"}},
        {"bloom", "Bloom", new int[]{0,1}, new String[]{"On","Off"}},
        {"flare", "Lens Flare", new int[]{0,1}, new String[]{"On","Off"}},
        {"lens", "Lens Distortion", new int[]{0,2}, new String[]{"Off","On"}},
        {"dof", "Depth of Field", new int[]{0,1}, new String[]{"On","Off"}},
        {"mblur", "Motion Blur", new int[]{0,1}, new String[]{"On","Off"}},
        {"grain", "Film Grain", new int[]{0,1}, new String[]{"On","Off"}},
        {"part", "Particle Light", new int[]{0,1}, new String[]{"On","Off"}},
        {"vsync", "VSync", new int[]{0,1}, new String[]{"On","Off"}},
    };

    private final Activity a;
    private final LinearLayout box;
    private final TextView[] valueViews = new TextView[OPTS.length];
    private final View[] rows = new View[OPTS.length];

    GfxMenu(Activity a) {
        this.a = a;
        box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        for (int i = 0; i < OPTS.length; i++) box.addView(row(i));
        refresh();
    }

    View view() { return box; }

    private int dp(int v) {
        return (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v,
                a.getResources().getDisplayMetrics());
    }

    private SharedPreferences prefs() {
        return a.getSharedPreferences(Launcher.PREFS, Activity.MODE_PRIVATE);
    }

    private View row(final int i) {
        LinearLayout r = new LinearLayout(a);
        r.setOrientation(LinearLayout.HORIZONTAL);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setPadding(dp(16), dp(11), dp(16), dp(11));
        GradientDrawable bg = new GradientDrawable();
        bg.setCornerRadius(dp(6));
        bg.setColor(Color.argb(200, 22, 22, 28));
        bg.setStroke(dp(1), Color.argb(40, 255, 255, 255));
        r.setBackground(bg);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.setMargins(dp(2), dp(2), dp(2), dp(2));
        r.setLayoutParams(lp);

        TextView label = new TextView(a);
        label.setText((String) OPTS[i][1]);
        label.setTextColor(Color.rgb(237, 237, 242));
        label.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        r.addView(label, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        TextView val = new TextView(a);
        val.setTextColor(Color.rgb(236, 132, 134));
        val.setTypeface(Typeface.DEFAULT_BOLD);
        val.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        val.setGravity(Gravity.END);
        r.addView(val);
        valueViews[i] = val;
        rows[i] = r;
        r.setOnClickListener(v -> cycle(i));
        return r;
    }

    private void cycle(int i) {
        String key = (String) OPTS[i][0];
        int[] vals = (int[]) OPTS[i][2];
        SharedPreferences p = prefs();
        int cur = p.getInt("gfx_" + key, -1);
        int idx = -1;
        for (int j = 0; j < vals.length; j++) if (vals[j] == cur) idx = j;
        int next = (idx + 1 >= vals.length) ? -1 : vals[idx + 1];
        p.edit().putInt("gfx_" + key, next).apply();
        syncOverrides();
        refresh();
    }

    /** Display Mode always applies; the rest only in Custom preset. */
    void syncOverrides() {
        SharedPreferences p = prefs();
        boolean custom = "custom".equals(p.getString(Launcher.PREF_PRESET, "balanced"));
        StringBuilder sb = new StringBuilder();
        for (Object[] o : OPTS) {
            String key = (String) o[0];
            if (!custom && !"winmode".equals(key)) continue;
            int v = p.getInt("gfx_" + key, -1);
            if (v < 0) continue;
            if (sb.length() > 0) sb.append(',');
            sb.append(key).append('=').append(v);
        }
        p.edit().putString("gfx_overrides", sb.toString()).apply();
    }

    void refresh() {
        SharedPreferences p = prefs();
        boolean custom = "custom".equals(p.getString(Launcher.PREF_PRESET, "balanced"));
        for (int i = 0; i < OPTS.length; i++) {
            String key = (String) OPTS[i][0];
            rows[i].setVisibility(custom || "winmode".equals(key) ? View.VISIBLE : View.GONE);
            int[] vals = (int[]) OPTS[i][2];
            String[] names = (String[]) OPTS[i][3];
            int cur = p.getInt("gfx_" + key, -1);
            String text = "Preset";
            for (int j = 0; j < vals.length; j++) if (vals[j] == cur) text = names[j];
            valueViews[i].setText(text + "  \u203A");
        }
    }
}
