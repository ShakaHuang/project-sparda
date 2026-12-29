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
        t.setTypeface(Typeface.create("sans-serif-condensed", bold ? Typeface.BOLD : Typeface.NORMAL));
        t.setTextSize(sp);
        t.setLetterSpacing(spacing);
        t.setAllCaps(true);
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
    static final class Row extends android.widget.Button {
        private final android.text.TextPaint p = new android.text.TextPaint(Paint.ANTI_ALIAS_FLAG);

        Row(Context c) {
            super(c);
            setBackground(control(c));
            setStateListAnimator(null);
            setMinHeight((int) px(c, 52));
        }

        @Override protected void onDraw(Canvas canvas) {
            Context c = getContext();
            String s = getText().toString();
            int cut = s.indexOf(": ");
            String label = (cut < 0 ? s : s.substring(0, cut)).toUpperCase(java.util.Locale.ROOT);
            String value = cut < 0 ? "\u203A" : s.substring(cut + 2) + "  \u203A";
            float pad = px(c, 20), w = getWidth();
            p.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD));
            p.setTextSize(px(c, 15) * c.getResources().getConfiguration().fontScale);
            p.setLetterSpacing(0.08f);
            p.setColor(color(c, isEnabled() ? R.color.dmc_bone : R.color.dmc_ash));
            float base = getHeight() / 2f - (p.ascent() + p.descent()) / 2f;
            CharSequence l = android.text.TextUtils.ellipsize(label, p, w * 0.6f - pad, android.text.TextUtils.TruncateAt.END);
            canvas.drawText(l, 0, l.length(), pad, base, p);
            p.setTypeface(Typeface.create("sans-serif-condensed", Typeface.NORMAL));
            p.setLetterSpacing(0f);
            p.setColor(color(c, R.color.dmc_ash));
            CharSequence v = android.text.TextUtils.ellipsize(value, p, w * 0.4f - pad, android.text.TextUtils.TruncateAt.MIDDLE);
            canvas.drawText(v, 0, v.length(), w - pad - p.measureText(v, 0, v.length()), base, p);
        }
    }

    /** The one dominant control: solid crimson with clipped corners. */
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
