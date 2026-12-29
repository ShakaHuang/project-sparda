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
        int[] view = viewSize(aspect, pw, ph);
        if ("native".equals(res)) return view;
        int maxW = "360".equals(res) ? 640 : "450".equals(res) ? 800
            : "540".equals(res) ? 960 : "900".equals(res) ? 1600
            : "1080".equals(res) ? 1920 : 1280;
        if ("4_3".equals(aspect))
            maxW = "360".equals(res) ? 480 : "450".equals(res) ? 600
                : "540".equals(res) ? 800 : "900".equals(res) ? 1200
                : "1080".equals(res) ? 1440 : 960;
        int sw = Math.max(480, (Math.min(view[0], maxW) / 4) * 4);
        int sh;
        if ("16_9".equals(aspect)) sh = sw * 9 / 16;
        else if ("16_10".equals(aspect)) sh = sw * 10 / 16;
        else if ("4_3".equals(aspect)) sh = sw * 3 / 4;
        else sh = Math.max(360,
            Math.round((float) sw * view[1] / view[0] / 4f) * 4);
        return new int[]{sw, sh};
    }
    static String label(String res, String aspect, int pw, int ph) {
        int[] s = renderSize(res, aspect, pw, ph);
        return ("native".equals(normalize(res)) ? "Native"
            : normalize(res) + "p") + " (" + s[0] + "x" + s[1] + ")";
    }
}
