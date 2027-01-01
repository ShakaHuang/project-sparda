package com.shakahuang.dmc5recomp;
/* Single source of truth for render resolution (ROTTR gfx-clarity-v1
 * pattern): launcher label, cycler, early env, surface all use this. */
final class RenderRes {
    private RenderRes() { }
    static final String[] ALL = {"360","450","540","720","900","1080","native"};
    static String normalize(String m) {
        for (String s : ALL) if (s.equals(m)) return m;
        return "720";
    }
    static String next(String cur) {
        cur = normalize(cur);
        for (int i = 0; i < ALL.length; i++)
            if (ALL[i].equals(cur)) return ALL[(i + 1) % ALL.length];
        return "720";
    }
    static int[] viewSize(String aspect, int pw, int ph) {
        if (!"full".equals(aspect)) aspect = "16_9";
        int num = "16_9".equals(aspect) ? 16 : "16_10".equals(aspect) ? 16
                : "4_3".equals(aspect) ? 4 : 0;
        int den = "16_9".equals(aspect) ? 9 : "16_10".equals(aspect) ? 10
                : "4_3".equals(aspect) ? 3 : 0;
        if (num == 0) return new int[]{pw, ph};
        if (pw * den > ph * num)
            return new int[]{Math.round((float) ph * num / den), ph};
        if (pw * den < ph * num)
            return new int[]{pw, Math.round((float) pw * den / num)};
        return new int[]{pw, ph};
    }
    static int[] renderSize(String res, String aspect, int pw, int ph) {
        res = normalize(res);
        if (!"full".equals(aspect)) aspect = "16_9";
        int[] view = viewSize(aspect, pw, ph);
        if ("native".equals(res)) return view;
        /* "720p" means 720 lines; the width follows the chosen aspect. */
        int sh = Math.min(Integer.parseInt(res), view[1] > 0 ? view[1] : 1080);
        /* Full at 360 lines is 800x360, which crashed inside the Mali driver. */
        if ("full".equals(aspect)) sh = Math.max(sh, 450);
        float ratio = "16_9".equals(aspect) ? 16f / 9f : "16_10".equals(aspect) ? 1.6f
                : "4_3".equals(aspect) ? 4f / 3f : (float) view[0] / view[1];
        int sw = Math.max(480, Math.round(sh * ratio / 4f) * 4);
        return new int[]{sw, sh};
    }
    static String label(String res, String aspect, int pw, int ph) {
        int[] s = renderSize(res, aspect, pw, ph);
        return ("native".equals(normalize(res)) ? "Native"
            : normalize(res) + "p") + " (" + s[0] + "x" + s[1] + ")";
    }
}
