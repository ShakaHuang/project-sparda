package com.shakahuang.dmc5recomp;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.StateListDrawable;
import android.view.View;
import android.widget.ProgressBar;
import android.widget.TextView;

/** Shared look of the launcher: clipped corners, thin diagonal lines, crimson state glow. */
final class Dmc5Ui {
    private Dmc5Ui() { }

    static int color(Context c, int id) { return c.getColor(id); }

    static float px(Context c, float dp) { return dp * c.getResources().getDisplayMetrics().density; }

    static void type(TextView t, float sp, boolean bold, float spacing) {
        t.setTypeface(font(t.getContext(), false));
        t.setTextSize(sp);
        t.setLetterSpacing(spacing);
        t.setAllCaps(false);
    }

    /** Rectangle with the top-left and bottom-right corners cut off. */
    static final class Cut extends Drawable {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();
        private final float cut, line, bar;
        private final int fill, stroke, glow;

        Cut(Context c, int fill, int stroke, int glow, boolean accentBar) {
            this.fill = fill; this.stroke = stroke; this.glow = glow;
            cut = px(c, 10); line = px(c, 1); bar = accentBar ? px(c, 3) : 0;
        }

        @Override public void draw(Canvas canvas) {
            Rect b = getBounds();
            float h = line / 2, l = b.left + h, t = b.top + h, r = b.right - h, btm = b.bottom - h;
            path.reset();
            path.moveTo(l + cut, t);
            path.lineTo(r, t);
            path.lineTo(r, btm - cut);
            path.lineTo(r - cut, btm);
            path.lineTo(l, btm);
            path.lineTo(l, t + cut);
            path.close();
            paint.setStyle(Paint.Style.FILL);
            paint.setShader(null);
            paint.setColor(fill);
            canvas.drawPath(path, paint);
            if (glow != 0) {                       /* soft glow from the accent side, not a solid fill */
                paint.setShader(new LinearGradient(l, 0, l + (r - l) * 0.75f, 0, glow, 0, Shader.TileMode.CLAMP));
                canvas.drawPath(path, paint);
                paint.setShader(null);
            }
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(line);
            paint.setColor(stroke);
            canvas.drawPath(path, paint);
            if (bar > 0) {
                paint.setStyle(Paint.Style.FILL);
                canvas.drawRect(l, t + cut, l + bar, btm, paint);
            }
        }

        @Override public void setAlpha(int a) { paint.setAlpha(a); }
        @Override public void setColorFilter(ColorFilter f) { paint.setColorFilter(f); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** Flat list row: hairline below; pressed/selected adds a red bar and a fading red wash. */
    static final class Flat extends Drawable {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final int fill, glow, bar, line;
        private final float one;

        Flat(Context c, int fill, int glow, int bar) {
            this.fill = fill; this.glow = glow; this.bar = bar;
            line = color(c, R.color.dmc_line); one = px(c, 1);
        }

        @Override public void draw(Canvas canvas) {
            Rect b = getBounds();
            paint.setShader(null);
            paint.setColor(fill);
            canvas.drawRect(b, paint);
            if (glow != 0) {
                paint.setColor(0xFFFFFFFF);
                paint.setShader(new LinearGradient(b.left, 0, b.right, 0, glow, glow & 0x22FFFFFF, Shader.TileMode.CLAMP));
                canvas.drawRect(b, paint);
                paint.setShader(null);
            }
            paint.setColor(line);
            canvas.drawRect(b.left, b.bottom - one, b.right, b.bottom, paint);
            if (bar != 0) {
                paint.setColor(bar);
                canvas.drawRect(b.left, b.top, b.left + 4 * one, b.bottom, paint);
            }
        }

        @Override public void setAlpha(int a) { paint.setAlpha(a); }
        @Override public void setColorFilter(ColorFilter f) { paint.setColorFilter(f); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    static Drawable control(Context c) {
        int crimson = color(c, R.color.dmc_crimson), glow = color(c, R.color.dmc_glow);
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[]{android.R.attr.state_pressed}, new Flat(c, 0, glow, crimson));
        s.addState(new int[]{android.R.attr.state_focused}, new Flat(c, 0, glow, color(c, R.color.dmc_nero)));
        s.addState(new int[]{android.R.attr.state_activated}, new Flat(c, 0, 0, crimson));
        s.addState(new int[]{}, new Flat(c, 0, 0, 0));
        return s;
    }

    /** Category tab: a short segment under the label, red for the current page. */
    static Drawable tab(Context c) {
        StateListDrawable s = new StateListDrawable();
        int[][] states = {{android.R.attr.state_selected}, {android.R.attr.state_focused}, {}};
        int[] colors = {color(c, R.color.dmc_crimson), color(c, R.color.dmc_nero), color(c, R.color.dmc_line)};
        for (int i = 0; i < states.length; i++) {
            final int col = colors[i];
            final float h = px(c, 3), gap = px(c, 3);
            s.addState(states[i], new Drawable() {
                private final Paint p = new Paint();
                @Override public void draw(Canvas canvas) {
                    Rect b = getBounds();
                    p.setColor(col);
                    canvas.drawRect(b.left + gap, b.bottom - h, b.right - gap, b.bottom, p);
                }
                @Override public void setAlpha(int a) { p.setAlpha(a); }
                @Override public void setColorFilter(ColorFilter f) { p.setColorFilter(f); }
                @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
            });
        }
        return s;
    }

    /** A settings row: "Label: value" drawn as label on the left, value on the right. */
    private static Typeface serif, sans;
    static Typeface font(Context c, boolean title) {
        if (serif == null) {
            serif = android.os.Build.VERSION.SDK_INT >= 26
                    ? new Typeface.Builder(c.getAssets(), "fonts/cormorant.ttf").setFontVariationSettings("'wght' 600").build()
                    : Typeface.createFromAsset(c.getAssets(), "fonts/cormorant.ttf");
            sans = Typeface.createFromAsset(c.getAssets(), "fonts/barlow.ttf");
        }
        return title ? serif : sans;
    }

    /** Keeps one highlighted entry among siblings, so the selection stays visible on touch. */
    static void select(android.view.View v) {
        if (v.getParent() instanceof android.view.ViewGroup) {
            android.view.ViewGroup g = (android.view.ViewGroup) v.getParent();
            for (int i = 0; i < g.getChildCount(); i++) g.getChildAt(i).setSelected(false);
        }
        v.setSelected(true);
    }

    /** "Name: value" drawn as  name   < value >. Tap the left half of the value, swipe right-to-left
     *  or press D-pad left to go back; anything else goes forward. */
    static final class Row extends android.widget.Button {
        private final android.text.TextPaint p = new android.text.TextPaint(Paint.ANTI_ALIAS_FLAG);
        private final Path slash = new Path();
        private float downX;
        private boolean back;
        Row(Context c) {
            super(c);
            setBackground(null);
            setStateListAnimator(null);
            setMinHeight((int) px(c, 44));
            setFocusable(true);
        }
        private boolean hasValue() { return getText().toString().contains(": "); }

        /* Every setting is a forward-only cycle: "back" walks forward until just before the start. */
        private void stepBack() {
            String start = getText().toString(), prev = start;
            for (int i = 0; i < 32; i++) {
                super.performClick();
                String now = getText().toString();
                if (now.equals(start)) break;
                prev = now;
            }
            for (int i = 0; i < 32 && !getText().toString().equals(prev); i++) super.performClick();
        }
        @Override public boolean performClick() {
            if (back && hasValue()) { back = false; stepBack(); return true; }
            back = false;
            return super.performClick();
        }
        @Override public boolean onTouchEvent(android.view.MotionEvent e) {
            if (e.getAction() == android.view.MotionEvent.ACTION_DOWN) {
                downX = e.getX();
                select(this);
            }
            if (e.getAction() == android.view.MotionEvent.ACTION_UP) {
                float dx = e.getX() - downX;
                back = Math.abs(dx) > px(getContext(), 32) ? dx < 0
                        : e.getX() > getWidth() * 0.6f && e.getX() < getWidth() * 0.8f;
            }
            return super.onTouchEvent(e);
        }
        @Override public boolean onKeyDown(int code, android.view.KeyEvent e) {
            if (hasValue() && (code == android.view.KeyEvent.KEYCODE_DPAD_LEFT || code == android.view.KeyEvent.KEYCODE_DPAD_RIGHT)) {
                back = code == android.view.KeyEvent.KEYCODE_DPAD_LEFT;
                performClick();
                return true;
            }
            return super.onKeyDown(code, e);
        }
        @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }
        @Override protected void onDraw(Canvas canvas) {
            Context c = getContext();
            String s = getText().toString();
            int cut = s.indexOf(": ");
            String label = cut < 0 ? s : s.substring(0, cut);
            float w = getWidth(), h = getHeight(), pad = px(c, 22);
            boolean on = isSelected() || isFocused() || isPressed();
            p.setShader(null);
            if (on) {
                p.setShader(new LinearGradient(0, 0, w, 0, 0xFFA4101F, 0x00A4101F, Shader.TileMode.CLAMP));
                slash.reset();
                slash.moveTo(px(c, 14), 0); slash.lineTo(w, 0); slash.lineTo(w - px(c, 14), h); slash.lineTo(0, h); slash.close();
                canvas.drawPath(slash, p);
                p.setShader(null);
            }
            p.setTypeface(font(c, false));
            p.setTextSize(px(c, on ? 20 : 18));
            p.setColor(on ? 0xFFFFFFFF : isEnabled() ? 0xFFA29B9D : 0xFF5E585B);
            float base = h / 2f - (p.ascent() + p.descent()) / 2f;
            canvas.drawText(label, pad, base, p);
            if (cut < 0) return;
            CharSequence v = android.text.TextUtils.ellipsize(s.substring(cut + 2), p, w * 0.32f, android.text.TextUtils.TruncateAt.MIDDLE);
            canvas.drawText(v, 0, v.length(), w * 0.8f - p.measureText(v, 0, v.length()) / 2, base, p);
            p.setColor(on ? 0xFFE0263A : 0xFF6D676B);
            p.setTextSize(px(c, 26));
            canvas.drawText("\u2039", w * 0.61f, base + px(c, 1), p);
            canvas.drawText("\u203A", w - pad, base + px(c, 1), p);
        }
    }

    static Drawable primary(Context c) {
        int crimson = color(c, R.color.dmc_crimson), blood = color(c, R.color.dmc_blood);
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[]{-android.R.attr.state_enabled},
                new Cut(c, color(c, R.color.dmc_control), color(c, R.color.dmc_line), 0, false));
        s.addState(new int[]{android.R.attr.state_pressed}, new Cut(c, blood, crimson, 0, false));
        s.addState(new int[]{android.R.attr.state_focused}, new Cut(c, crimson, color(c, R.color.dmc_nero), 0, false));
        s.addState(new int[]{}, new Cut(c, crimson, crimson, 0, false));
        return s;
    }

    static ColorStateList text(Context c) {
        return new ColorStateList(new int[][]{{-android.R.attr.state_enabled}, {}},
                new int[]{color(c, R.color.dmc_ash), color(c, R.color.dmc_bone)});
    }

    static void tint(ProgressBar bar) {
        ColorStateList crimson = ColorStateList.valueOf(color(bar.getContext(), R.color.dmc_crimson));
        bar.setProgressTintList(crimson);
        bar.setIndeterminateTintList(crimson);
        bar.setProgressBackgroundTintList(ColorStateList.valueOf(color(bar.getContext(), R.color.dmc_line)));
    }

    /** A thin rule ending in two slashes. */
    static View divider(Context c, final int accent) {
        return new View(c) {
            private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            @Override protected void onDraw(Canvas canvas) {
                float y = getHeight() / 2f, d = px(getContext(), 8);
                p.setColor(accent);
                p.setStrokeWidth(px(getContext(), 1.5f));
                canvas.drawLine(0, y, getWidth() * 0.45f, y, p);
                for (int i = 0; i < 2; i++) {
                    float x = getWidth() * 0.45f + px(getContext(), 6) + i * px(getContext(), 7);
                    canvas.drawLine(x, y + d / 2, x + d, y - d / 2, p);
                }
            }
        };
    }
}
