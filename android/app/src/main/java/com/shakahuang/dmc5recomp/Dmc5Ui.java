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

    /** Button / row background for every state. Focus (gamepad, keyboard) is outlined in blue. */
    static Drawable control(Context c) {
        int fill = color(c, R.color.dmc_control), crimson = color(c, R.color.dmc_crimson);
        int glow = color(c, R.color.dmc_glow), line = color(c, R.color.dmc_line);
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[]{-android.R.attr.state_enabled}, new Cut(c, color(c, R.color.dmc_panel), line, 0, false));
        s.addState(new int[]{android.R.attr.state_pressed},
                new Cut(c, color(c, R.color.dmc_control_pressed), crimson, glow, true));
        s.addState(new int[]{android.R.attr.state_focused}, new Cut(c, fill, color(c, R.color.dmc_nero), glow, true));
        s.addState(new int[]{android.R.attr.state_selected}, new Cut(c, fill, crimson, glow, true));
        s.addState(new int[]{android.R.attr.state_activated}, new Cut(c, fill, crimson, 0, true));
        s.addState(new int[]{}, new Cut(c, fill, line, 0, false));
        return s;
    }

    /** The one dominant control: blood-red glow and a crimson outline. */
    static Drawable primary(Context c) {
        int crimson = color(c, R.color.dmc_crimson), blood = color(c, R.color.dmc_blood);
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[]{-android.R.attr.state_enabled},
                new Cut(c, color(c, R.color.dmc_control), color(c, R.color.dmc_line), 0, false));
        s.addState(new int[]{android.R.attr.state_pressed}, new Cut(c, blood, crimson, color(c, R.color.dmc_glow), true));
        s.addState(new int[]{android.R.attr.state_focused},
                new Cut(c, color(c, R.color.dmc_control), color(c, R.color.dmc_nero), blood, true));
        s.addState(new int[]{}, new Cut(c, color(c, R.color.dmc_control), crimson, blood, true));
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
