/*
 * dmc5_perf.c - native version of the "DMC5 Performance Mod" (performance.ini).
 *
 * The PC mod ships as an MFReadWrite.dll proxy. This runtime implements MFReadWrite
 * itself and never loads DLLs from the game folder, so the mod was silently ignored.
 * Here the same code sites are patched in the mapped image after the code cache is loaded.
 * Byte patterns come from muhopensores/dmc5perfmod. Files on disk are not modified.
 * The cache is keyed on the unpatched .text; patched functions are rebuilt in RAM only.
 *
 * Every patch is in place (no code cave). disable_lods is not supported: the mod's
 * two stores plus the original load do not fit in the 7 bytes available.
 */
#include "w64.h"
#include <strings.h>

typedef struct { const char *pat; int len; const char *bytes; } site_t;
typedef struct { const char *key; int nsites; site_t site[2]; } feature_t;

static const feature_t k_features[] = {
    /* cmp [rbx+150h], r13b  ->  cmp r13b, r13b */
    { "disable_probes", 1, { { "44 38 AB 50 01 00 00", 7, "\x45\x38\xED\x0F\x1F\x40\x00" } } },
    { "disable_shadows", 2, {
        { "84 C0 74 07 C6 83 ?? ?? ?? ?? ?? 80 BB ?? ?? ?? ?? ?? 74 1A 80 BB ?? ?? ?? ?? ??",
          11, "\x90\x90\x90\x90\xC6\x83\x79\x01\x00\x00\x00" },
        { "0F 92 C0 80 BE 79 01 00 00 00 88 86 7A 01 00 00 0F 84 ?? ?? ?? ?? 80 7C 24 34 00 "
          "0F 84 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 41 8B 87 30 0E 00 00 48 8D 8E 70 01 00 00 41 8B D6",
          3, "\x31\xC0\x90" } } },
    /* cmp byte [rbx+120h], 0  ->  cmp al, al */
    { "disable_cubemaps", 1, { { "80 BB ?? ?? ?? ?? ?? 0F 84 ?? ?? ?? ?? 48 8B 73 10 80 7E 13 00",
                                 7, "\x38\xC0\x0F\x1F\x44\x00\x00" } } },
    /* cmp [rbx+81h], r12b  ->  cmp r12b, r12b */
    { "disable_fog", 1, { { "44 38 A3 ?? ?? ?? ?? 0F 85 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 8B 5B 20 E8 ?? ?? ?? ?? 48 85 DB 75 C6",
                            7, "\x45\x38\xE4\x0F\x1F\x40\x00" } } },
    /* leading 4-byte nop  ->  mov byte [rbx+31h], 0 */
    { "disable_ibl", 1, { { "0F 1F 40 00 48 8B 7B 10 80 7F 13 00 7D 08 48 8B CF E8 ?? ?? ?? ?? 80 7F 13 01 75 0A 80 7B 31 00",
                            4, "\xC6\x43\x31\x00" } } },
};
#define NFEAT ((int)(sizeof k_features / sizeof k_features[0]))

/* Journal of every runtime write into the game image: which code must not be cached, and
 * how to undo it when replaying old patch combinations. */
typedef struct { uint8_t *at; uint8_t *old; uint32_t len; int code; } patch_rec_t;
static patch_rec_t *g_rec;
static size_t g_nrec, g_caprec;
int w64_patch_quiet;

void w64_patch_note(void *at, size_t len, int code)
{
    if (g_nrec == g_caprec) {
        size_t cap = g_caprec ? g_caprec * 2 : 64;
        patch_rec_t *r = realloc(g_rec, cap * sizeof *r);
        if (!r) abort();
        g_rec = r;
        g_caprec = cap;
    }
    uint8_t *old = malloc(len);
    if (!old) abort();
    memcpy(old, at, len);
    g_rec[g_nrec++] = (patch_rec_t){ at, old, (uint32_t)len, code };
    if (!w64_patch_quiet)
        w64_log("[patch] %s %#llx..%#llx", code ? "code" : "data", (unsigned long long)(uintptr_t)at,
                (unsigned long long)(uintptr_t)at + len);
}

/* write only if it changes something, so a no-op patch invalidates nothing */
void w64_patch_write(void *at, const void *src, size_t len)
{
    if (!memcmp(at, src, len)) return;
    w64_patch_note(at, len, 1);
    memcpy(at, src, len);
}

size_t w64_patch_count(void) { return g_nrec; }

size_t w64_patch_code_ranges(uint64_t *out, size_t cap)
{
    size_t n = 0;
    for (size_t i = 0; i < g_nrec; i++) {
        if (!g_rec[i].code) continue;
        if (out && n < cap) {
            out[2 * n] = (uint64_t)(uintptr_t)g_rec[i].at;
            out[2 * n + 1] = out[2 * n] + g_rec[i].len;
        }
        n++;
    }
    return n;
}

void w64_patch_undo_all(void)
{
    while (g_nrec) {
        patch_rec_t *r = &g_rec[--g_nrec];
        memcpy(r->at, r->old, r->len);
        free(r->old);
    }
}

/* performance.ini: key = 0|1, anything after the value (e.g. "# comment") is ignored */
static int read_ini(const char *gamedir, int *on, int *lods)
{
    char path[1200], line[256];
    snprintf(path, sizeof path, "%s/performance.ini", gamedir);
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;
    while (fgets(line, sizeof line, fp)) {
        char key[64];
        int val;
        if (sscanf(line, " %63[A-Za-z_] = %d", key, &val) != 2) continue;
        for (int i = 0; i < NFEAT; i++)
            if (!strcasecmp(key, k_features[i].key)) on[i] = val != 0;
        if (!strcasecmp(key, "disable_lods")) *lods = val != 0;
    }
    fclose(fp);
    return 1;
}

static int parse_pattern(const char *s, int16_t *out, int cap)
{
    int n = 0;
    while (*s && n < cap) {
        if (*s == ' ') { s++; continue; }
        out[n++] = *s == '?' ? -1 : (int16_t)strtol(s, NULL, 16);
        s += 2;
    }
    return n;
}

/* number of matches in the executable sections (stops at 2); *hit is the first */
static int find_code(uint8_t *img, size_t size, const char *pattern, uint8_t **hit)
{
    int16_t pat[96];
    int n = parse_pattern(pattern, pat, 96), found = 0;
    uint32_t pe, nsec, optsz;
    if (size < 0x40) return 0;
    pe = rd32((uint64_t)(uintptr_t)(img + 0x3c));
    if ((size_t)pe + 24 > size) return 0;
    nsec = rd32((uint64_t)(uintptr_t)(img + pe + 6)) & 0xFFFF;
    optsz = rd32((uint64_t)(uintptr_t)(img + pe + 20)) & 0xFFFF;
    for (uint32_t i = 0; i < nsec; i++) {
        size_t so = (size_t)pe + 24 + optsz + i * 40;
        if (so + 40 > size) break;
        if (!(rd32((uint64_t)(uintptr_t)(img + so + 36)) & 0x20000000u)) continue;
        size_t vs = rd32((uint64_t)(uintptr_t)(img + so + 8));
        size_t va = rd32((uint64_t)(uintptr_t)(img + so + 12));
        if (va >= size) continue;
        if (vs > size - va) vs = size - va;
        for (size_t o = va; o + (size_t)n <= va + vs; o++) {
            int k = 0;
            while (k < n && (pat[k] < 0 || img[o + k] == (uint8_t)pat[k])) k++;
            if (k != n) continue;
            if (!found) *hit = img + o;
            if (++found > 1) return found;
        }
    }
    return found;
}

void w64_perf_apply(uint8_t *img, size_t size, const char *gamedir)
{
    int on[NFEAT] = {0}, lods = 0;
    if (!read_ini(gamedir, on, &lods)) return;
    if (lods && !w64_patch_quiet) w64_log("[perf] disable_lods: not supported, ignored");
    for (int i = 0; i < NFEAT; i++) {
        const feature_t *f = &k_features[i];
        uint8_t *at[2] = {0};
        if (!on[i]) continue;
        int ok = 1;
        for (int s = 0; s < f->nsites; s++) {
            int m = find_code(img, size, f->site[s].pat, &at[s]);
            if (m != 1) {
                w64_log("[perf] %s: skipped, site %d matched %s (game version differs from the mod)",
                        f->key, s + 1, m ? "more than once" : "nowhere");
                ok = 0;
            }
        }
        if (!ok) continue;                      /* all sites of a feature or none */
        for (int s = 0; s < f->nsites; s++) w64_patch_write(at[s], f->site[s].bytes, (size_t)f->site[s].len);
        if (!w64_patch_quiet) w64_log("[perf] %s: applied", f->key);
    }
}
