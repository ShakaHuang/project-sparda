/* Older builds named the overlay cache after the PATCHED code, leaving one file per setting.
 * A file is deleted only when replaying a patch combination on this exe reproduces its hash,
 * which proves it is a leftover of this exe. Anything else (another exe version, unknown
 * setting) is kept. Must run on the clean image, before patches are applied. */
#include "w64.h"
#include <dirent.h>
#include <unistd.h>

extern void w64_jit_code_sha16(const uint8_t *image, size_t size, char out[17]);

#define MAX_FILES 128

static int overlay_hash(const char *name, char hash[17])
{
    char arch[16];
    unsigned caps, tso;
    int end = 0;
    if (sscanf(name, "dmc5jit-v4-%15[a-z0-9_]-c%u-t%u-%16[0-9a-f].bin%n", arch, &caps, &tso, hash, &end) != 4)
        return 0;
    return end > 0 && !name[end] && strlen(hash) == 16;
}

void w64_migrate_overlays(const char *cdir, const uint8_t *img, size_t size, const char *gamedir)
{
    static char names[MAX_FILES][128], hashes[MAX_FILES][17];
    char clean[17], path[1400], hash[17];
    const char *env = getenv("DMC5_LEGACY_SCREENS"), *cur = getenv("W64_SCREEN");
    char list[1024];
    int n = 0;
    w64_jit_code_sha16(img, size, clean);
    DIR *d = opendir(cdir);
    if (!d) return;
    for (struct dirent *e; n < MAX_FILES && (e = readdir(d));) {
        if (strlen(e->d_name) >= sizeof names[0] || !overlay_hash(e->d_name, hash) || !strcmp(hash, clean)) continue;
        strcpy(names[n], e->d_name);
        strcpy(hashes[n], hash);
        n++;
    }
    closedir(d);
    if (!n) return;

    /* Replaying costs seconds: do it once per set of files and settings. */
    snprintf(list, sizeof list, "%s;%s", env ? env : "", cur ? cur : "");
    uint64_t key = 1469598103934665603ull;
    for (const char *p = list; *p; p++) key = (key ^ (uint8_t)*p) * 1099511628211ull;
    for (const char *p = clean; *p; p++) key = (key ^ (uint8_t)*p) * 1099511628211ull;
    for (int i = 0; i < n; i++) {       /* order independent */
        uint64_t h = 1469598103934665603ull;
        for (const char *p = names[i]; *p; p++) h = (h ^ (uint8_t)*p) * 1099511628211ull;
        key += h;
    }
    unsigned long long seen = 0;
    snprintf(path, sizeof path, "%s/.legacy_scan", cdir);
    FILE *fp = fopen(path, "r");
    if (fp) {
        if (fscanf(fp, "%llx", &seen) != 1) seen = 0;
        fclose(fp);
    }
    if (seen == (unsigned long long)key) return;

    w64_log("[cache] checking %d old overlay file(s) for patched duplicates (one time)", n);
    int left = n;
    w64_patch_quiet = 1;
    for (int perf = 0; perf < 2 && left; perf++) {
        const char *p = list;
        int first = 1;
        while (left && (first || *p)) {
            int w = 0, h = 0;
            if (!first) {
                if (sscanf(p, "%dx%d", &w, &h) != 2) w = h = 0;
                p += strcspn(p, ";");
                while (*p == ';') p++;
                if (!w) continue;
                w64_apply_output_patches(w, h);
            }
            first = 0;
            size_t before = w64_patch_count();
            if (perf) w64_perf_apply((uint8_t *)img, size, gamedir);
            if (w64_patch_count() && (!perf || w64_patch_count() != before)) {
                w64_jit_code_sha16(img, size, hash);
                for (int i = 0; i < n; i++) {
                    if (!hashes[i][0] || strcmp(hashes[i], hash) || !strcmp(hash, clean)) continue;
                    snprintf(path, sizeof path, "%s/%s", cdir, names[i]);
                    if (!unlink(path)) w64_log("[cache] removed patched duplicate %s", names[i]);
                    hashes[i][0] = 0;
                    left--;
                }
            }
            w64_patch_undo_all();
        }
    }
    w64_patch_quiet = 0;
    if (left) w64_log("[cache] kept %d overlay file(s) of unknown origin", left);
    /* remember the state that remains */
    for (int i = 0; i < n; i++) {
        if (hashes[i][0]) continue;
        uint64_t h = 1469598103934665603ull;
        for (const char *q = names[i]; *q; q++) h = (h ^ (uint8_t)*q) * 1099511628211ull;
        key -= h;
    }
    snprintf(path, sizeof path, "%s/.legacy_scan", cdir);
    fp = fopen(path, "w");
    if (fp) {
        fprintf(fp, "%llx\n", (unsigned long long)key);
        fclose(fp);
    }
}
