/*
 * core.c - loader, dispatch, host-function registry, TEB/TLS, host->guest calls.
 */
#define _GNU_SOURCE
#include "w64.h"
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

int64_t g_image_delta;
__thread uint8_t *w64_teb;
uint64_t w64_image_base, w64_image_size, w64_entry;
int w64_trace;
extern uint64_t es3_eh_image_base;
unsigned long w64_perf_cpu_mask(void);

/* ------------------------------------------------------------------ logging */
static pthread_mutex_t g_log_mu = PTHREAD_MUTEX_INITIALIZER;
static FILE *g_logf;
static uint64_t g_log_t0_ns;

/* 1 when `value` differs from the last one seen for `key`: log repeats once, keep changes. */
int w64_log_changed(const char *key, const char *value)
{
    static struct { uint64_t k, v; } tab[1024];
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    uint64_t k = 1469598103934665603ull, v = k;
    for (; *key; key++) k = (k ^ (uint8_t)*key) * 1099511628211ull;
    for (; *value; value++) v = (v ^ (uint8_t)*value) * 1099511628211ull;
    if (!k) k = 1;
    int changed = 1;
    pthread_mutex_lock(&mu);
    for (unsigned i = 0; i < 1024; i++) {
        unsigned h = (unsigned)(k + i) & 1023;
        if (tab[h].k && tab[h].k != k) continue;
        changed = !tab[h].k || tab[h].v != v;
        tab[h].k = k; tab[h].v = v;
        break;
    }
    pthread_mutex_unlock(&mu);
    return changed;
}

void w64_log(const char *fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    uint64_t now = w64_now_ns();
    pthread_mutex_lock(&g_log_mu);
    if (!g_log_t0_ns) g_log_t0_ns = now;
    uint64_t ms = (now - g_log_t0_ns) / 1000000ull;
    unsigned mins = (unsigned)(ms / 60000ull);
    unsigned secs = (unsigned)((ms / 1000ull) % 60ull);
    unsigned rem  = (unsigned)(ms % 1000ull);
    char ts[24];
    snprintf(ts, sizeof ts, "[+%02u:%02u.%03u] ", mins, secs, rem);
#ifdef __ANDROID__
    __android_log_write(ANDROID_LOG_INFO, "DMC5Recomp", buf);
#endif
    fputs(ts, stderr);
    fputs(buf, stderr);
    if (buf[0] && buf[strlen(buf) - 1] != '\n') fputc('\n', stderr);
    if (!g_logf) {
        const char *p = getenv("W64_LOGFILE");
        if (p && *p) g_logf = fopen(p, "a");
    }
    if (g_logf) {
        fputs(ts, g_logf);
        fputs(buf, g_logf);
        if (buf[0] && buf[strlen(buf) - 1] != '\n') fputc('\n', g_logf);
        fflush(g_logf);
    }
    pthread_mutex_unlock(&g_log_mu);
}

/* Return addresses on the guest stack, filtered to the image: an approximate
 * guest call chain (no frame pointers needed). */
/* Game-code return addresses on the guest stack, with the code before each call: the values
 * in module range that follow a CALL. A stack scan, so stale frames can appear. */
void w64_log_callers(CPU *c, const char *tag)
{
    extern __thread uint8_t *w64_teb;
    uint64_t end = c->rsp + 0x4000;
    uint64_t top = w64_teb ? rd64((uint64_t)(uintptr_t)w64_teb + 8) : c->rsp + 0x200;
    if (top > c->rsp && top < end) end = top;
    int k = 0;
    for (uint64_t p = c->rsp; k < 12 && p + 8 <= end; p += 8) {
        uint64_t v = rd64(p);
        w64_module_t *m = w64_module_by_va(v);
        if (!m || v <= m->base + 0x1000) continue;
        const uint8_t *q = (const uint8_t *)(uintptr_t)v;
        int call = q[-5] == 0xE8 || (q[-6] == 0xFF && q[-5] == 0x15) || (q[-2] == 0xFF && (q[-1] & 0x38) == 0x10) ||
                   (q[-3] == 0xFF && (q[-2] & 0x38) == 0x10) || (q[-6] == 0xFF && (q[-5] & 0xF8) == 0x90);
        if (!call) continue;
        char hex[2 * 112 + 1];
        for (int b = 0; b < 112; b++) snprintf(hex + 2 * b, 3, "%02x", q[b - 96]);
        w64_log("[callers] %s #%d ret=%#llx start=ret-96 %s", tag, k++, (unsigned long long)v, hex);
    }
}

void w64_backtrace(CPU *c)
{
    if (!c) return;
    w64_log("  rip %#llx rsp %#llx rax %#llx rcx %#llx rdx %#llx r8 %#llx r9 %#llx",
            (unsigned long long)c->rip, (unsigned long long)c->rsp, (unsigned long long)c->rax,
            (unsigned long long)c->rcx, (unsigned long long)c->rdx, (unsigned long long)c->r8,
            (unsigned long long)c->r9);
    w64_module_t *cm = w64_module_by_va(c->rip);
    if (cm && c->rip > cm->base + 0x1000) {
        const uint8_t *q = (const uint8_t *)(uintptr_t)c->rip - 128;
        char hex[2 * 192 + 1];
        for (int i = 0; i < 192; i++) snprintf(hex + 2 * i, 3, "%02x", q[i]);
        w64_log("[crash-code] rip-128 %s", hex);
        w64_log("[crash-regs] rbx %#llx rsi %#llx rdi %#llx rbp %#llx", (unsigned long long)c->rbx,
                (unsigned long long)c->rsi, (unsigned long long)c->rdi, (unsigned long long)c->rbp);
    }
    uint64_t base = w64_teb ? rd64((uint64_t)(uintptr_t)w64_teb + TEB_STACK_BASE) : 0;
    int n = 0;
    for (uint64_t p = c->rsp; p + 8 <= base && n < 24 && p < c->rsp + 0x8000; p += 8) {
        uint64_t v = rd64(p);
        if (w64_module_by_va(v) && v > w64_module_by_va(v)->base + 0x1000) {
            w64_log("  [rsp+%#llx] %#llx", (unsigned long long)(p - c->rsp), (unsigned long long)v);
            n++;
        }
    }
}

void w64_fatal(CPU *c, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    w64_log("FATAL: %s", buf);
    w64_backtrace(c);
    fflush(stderr);
    _exit(3);
}

static pthread_mutex_t g_todo_mu = PTHREAD_MUTEX_INITIALIZER;
void w64_todo(uint64_t va, const char *text)
{
    static uint64_t seen[8192];
    pthread_mutex_lock(&g_todo_mu);
    int dup = 0;
    uint32_t h = (uint32_t)((va * 0x9E3779B97F4A7C15ull) >> 51);
    for (uint32_t k = 0; k < 8192; k++, h = (h + 1) & 8191) {
        if (seen[h] == va) { dup = 1; break; }
        if (!seen[h]) { seen[h] = va; break; }
    }
    pthread_mutex_unlock(&g_todo_mu);
    if (!dup) w64_log("[todo] %#llx: %s", (unsigned long long)va, text);
    if (getenv("W64_TODO_FATAL")) w64_fatal(w64_cpu(), "untranslated instruction at %#llx", (unsigned long long)va);
}

/* ------------------------------------------------------------------ strings */
size_t w16len(const uint16_t *s) { size_t n = 0; if (s) while (s[n]) n++; return n; }

char *w16_to_utf8(const uint16_t *s, int len)
{
    if (!s) return strdup("");
    if (len < 0) len = (int)w16len(s);
    char *o = malloc((size_t)len * 3 + 1), *p = o;
    for (int i = 0; i < len; i++) {
        uint32_t u = s[i];
        if (u >= 0xD800 && u < 0xDC00 && i + 1 < len && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) {
            u = 0x10000 + ((u - 0xD800) << 10) + (s[i + 1] - 0xDC00); i++;
        }
        if (u < 0x80) *p++ = (char)u;
        else if (u < 0x800) { *p++ = (char)(0xC0 | (u >> 6)); *p++ = (char)(0x80 | (u & 63)); }
        else if (u < 0x10000) { *p++ = (char)(0xE0 | (u >> 12)); *p++ = (char)(0x80 | ((u >> 6) & 63)); *p++ = (char)(0x80 | (u & 63)); }
        else { *p++ = (char)(0xF0 | (u >> 18)); *p++ = (char)(0x80 | ((u >> 12) & 63)); *p++ = (char)(0x80 | ((u >> 6) & 63)); *p++ = (char)(0x80 | (u & 63)); }
    }
    *p = 0;
    return o;
}

/* writes at most cap units (incl. NUL when it fits); returns units needed incl. NUL */
int utf8_to_w16(const char *s, uint16_t *out, int cap)
{
    const unsigned char *p = (const unsigned char *)s;
    int n = 0;
    while (*p) {
        uint32_t u = *p++;
        if (u >= 0xF0 && p[0] && p[1] && p[2]) { u = ((u & 7) << 18) | ((p[0] & 63) << 12) | ((p[1] & 63) << 6) | (p[2] & 63); p += 3; }
        else if (u >= 0xE0 && p[0] && p[1]) { u = ((u & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
        else if (u >= 0xC0 && p[0]) { u = ((u & 31) << 6) | (p[0] & 63); p += 1; }
        if (u >= 0x10000) {
            u -= 0x10000;
            if (out && n < cap) out[n] = (uint16_t)(0xD800 + (u >> 10));
            n++;
            if (out && n < cap) out[n] = (uint16_t)(0xDC00 + (u & 0x3FF));
            n++;
        } else {
            if (out && n < cap) out[n] = (uint16_t)u;
            n++;
        }
    }
    if (out && n < cap) out[n] = 0;
    return n + 1;
}

uint16_t *utf8_to_w16_dup(const char *s)
{
    int n = utf8_to_w16(s, NULL, 0);
    uint16_t *o = malloc((size_t)n * 2);
    utf8_to_w16(s, o, n);
    return o;
}

uint64_t w64_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* ------------------------------------------------------------------ registry */
#define REG_MAX 4096
static const w64_export_t *g_reg[REG_MAX];
static int g_nreg;

void w64_register(const w64_export_t *tab)
{
    for (; tab->name; tab++) if (g_nreg < REG_MAX) g_reg[g_nreg++] = tab;
}

static int dll_eq(const char *a, const char *b)
{
    /* "KERNEL32.dll" == "kernel32" == "kernel32.DLL" */
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x == '.' ) x = 0;
        if (y == '.') y = 0;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
        if (!x) return 1;
    }
}

w64_fn w64_find(const char *dll, const char *name)
{
    for (int i = 0; i < g_nreg; i++)
        if (!strcmp(g_reg[i]->name, name) && (!dll || !g_reg[i]->dll || dll_eq(g_reg[i]->dll, dll)))
            return g_reg[i]->fn;
    if (dll && (!strncasecmp(dll, "api-ms-win-", 11) || !strncasecmp(dll, "ext-ms-win-", 11))) {
        for (int i = 0; i < g_nreg; i++)
            if (!strcmp(g_reg[i]->name, name) && g_reg[i]->dll && dll_eq(g_reg[i]->dll, "kernel32.dll"))
                return g_reg[i]->fn;
    }
    return NULL;
}

typedef struct { w64_fn fn; const char *dll, *name; } slot_t;
static slot_t g_slots[W64_SENT_SLOTS];
static uint32_t g_nslots;
static pthread_mutex_t g_slot_mu = PTHREAD_MUTEX_INITIALIZER;

static void unimpl_import(CPU *c);

uint64_t w64_hostfn(const char *name, w64_fn fn)
{
    pthread_mutex_lock(&g_slot_mu);
    for (uint32_t i = 0; i < g_nslots; i++)
        if (g_slots[i].fn == fn && g_slots[i].name == name) { pthread_mutex_unlock(&g_slot_mu); return HLE_SENTINEL(i); }
    if (g_nslots >= W64_SENT_SLOTS) { pthread_mutex_unlock(&g_slot_mu); w64_fatal(NULL, "out of host-function slots"); }
    uint32_t i = g_nslots++;
    g_slots[i].fn = fn; g_slots[i].name = name; g_slots[i].dll = "host";
    pthread_mutex_unlock(&g_slot_mu);
    return HLE_SENTINEL(i);
}

/* An IAT slot of a lifted module that goes to the host: its own sentinel, named after the import
 * (fn NULL when the runtime does not implement it). */
uint8_t g_w64_hle_fast[W64_SENT_SLOTS];

static uint8_t classify_hle_fast(const char *name)
{
    if (!name) return W64_HLE_FAST_NONE;
    switch (name[0]) {
    case 'm':
        if (!strcmp(name, "memset"))  return W64_HLE_FAST_MEMSET;
        if (!strcmp(name, "memcpy"))  return W64_HLE_FAST_MEMCPY;
        if (!strcmp(name, "memmove")) return W64_HLE_FAST_MEMMOVE;
        if (!strcmp(name, "memcmp"))  return W64_HLE_FAST_MEMCMP;
        break;
    case 's':
        if (!strcmp(name, "sqrtf")) return W64_HLE_FAST_SQRTF;
        if (!strcmp(name, "sinf"))  return W64_HLE_FAST_SINF;
        if (!strcmp(name, "sqrt"))  return W64_HLE_FAST_SQRT;
        if (!strcmp(name, "sin"))   return W64_HLE_FAST_SIN;
        if (!strcmp(name, "strcat_s")) return W64_HLE_FAST_STRCAT_S;
        if (!strcmp(name, "strcpy_s")) return W64_HLE_FAST_STRCPY_S;
        if (!strcmp(name, "strncpy_s")) return W64_HLE_FAST_STRNCPY_S;
        if (!strcmp(name, "strlen")) return W64_HLE_FAST_STRLEN;
        break;
    case 'w':
        if (!strcmp(name, "wcslen")) return W64_HLE_FAST_WCSLEN;
        if (!strcmp(name, "wcscpy_s")) return W64_HLE_FAST_WCSCPY_S;
        break;
    case 'p':
        if (!strcmp(name, "powf")) return W64_HLE_FAST_POWF;
        break;
    case 'f':
        if (!strcmp(name, "floorf")) return W64_HLE_FAST_FLOORF;
        if (!strcmp(name, "fmodf"))  return W64_HLE_FAST_FMODF;
        if (!strcmp(name, "fabsf"))  return W64_HLE_FAST_FABSF;
        break;
    case 'c':
        if (!strcmp(name, "ceilf")) return W64_HLE_FAST_CEILF;
        if (!strcmp(name, "cosf"))  return W64_HLE_FAST_COSF;
        if (!strcmp(name, "cos"))   return W64_HLE_FAST_COS;
        break;
    case 'e':
        if (!strcmp(name, "expf")) return W64_HLE_FAST_EXPF;
        break;
    case 'l':
        if (!strcmp(name, "logf")) return W64_HLE_FAST_LOGF;
        if (!strcmp(name, "ldiv")) return W64_HLE_FAST_LDIV;
        break;
    case 'a':
        if (!strcmp(name, "atan2f")) return W64_HLE_FAST_ATAN2F;
        if (!strcmp(name, "asinf"))  return W64_HLE_FAST_ASINF;
        if (!strcmp(name, "acosf"))  return W64_HLE_FAST_ACOSF;
        if (!strcmp(name, "atanf"))  return W64_HLE_FAST_ATANF;
        break;
    case 't':
        if (!strcmp(name, "tanf")) return W64_HLE_FAST_TANF;
        break;
    case 'r':
        if (!strcmp(name, "rand")) return W64_HLE_FAST_RAND;
        break;
    case 'G':
        if (!strcmp(name, "GetCurrentThreadId")) return W64_HLE_FAST_GET_TID;
        break;
    case 'Q':
        if (!strcmp(name, "QueryPerformanceCounter")) return W64_HLE_FAST_QPC;
        break;
    case 'E':
        if (!strcmp(name, "EnterCriticalSection")) return W64_HLE_FAST_ENTER_CS;
        break;
    case 'L':
        if (!strcmp(name, "LeaveCriticalSection")) return W64_HLE_FAST_LEAVE_CS;
        break;
    case 'A':
        if (!strcmp(name, "AcquireSRWLockShared"))    return W64_HLE_FAST_ACQ_SRW_S;
        if (!strcmp(name, "AcquireSRWLockExclusive")) return W64_HLE_FAST_ACQ_SRW_X;
        break;
    case 'R':
        if (!strcmp(name, "ReleaseSRWLockShared"))    return W64_HLE_FAST_REL_SRW_S;
        if (!strcmp(name, "ReleaseSRWLockExclusive")) return W64_HLE_FAST_REL_SRW_X;
        break;
    case 'S':
        if (!strcmp(name, "SwitchToThread")) return W64_HLE_FAST_YIELD;
        break;
    case 'T':
        if (!strcmp(name, "TlsGetValue")) return W64_HLE_FAST_TLS_GET;
        break;
    case 'W':
        if (!strcmp(name, "WakeConditionVariable"))    return W64_HLE_FAST_WAKE_CV;
        if (!strcmp(name, "WakeAllConditionVariable")) return W64_HLE_FAST_WAKE_ALL_CV;
        break;
    }
    return W64_HLE_FAST_NONE;
}

extern __attribute__((weak)) void w64_jit_set_get_tid_target(uint64_t);
uint32_t w64_import_slot(const char *dll, const char *name)
{
    pthread_mutex_lock(&g_slot_mu);
    if (g_nslots >= W64_SENT_SLOTS) { pthread_mutex_unlock(&g_slot_mu); w64_fatal(NULL, "out of host-function slots"); }
    uint32_t i = g_nslots++;
    g_slots[i].fn = w64_find(dll, name); g_slots[i].name = name; g_slots[i].dll = dll;
    uint8_t fk = (g_slots[i].fn && !w64_trace) ? classify_hle_fast(name) : W64_HLE_FAST_NONE;
    __atomic_store_n(&g_w64_hle_fast[i], fk, __ATOMIC_RELEASE);
    if (fk == W64_HLE_FAST_GET_TID && w64_jit_set_get_tid_target) w64_jit_set_get_tid_target(HLE_SENTINEL(i));
    pthread_mutex_unlock(&g_slot_mu);
    return i;
}

uint64_t w64_hostfn_named(const char *dll, const char *name)
{
    w64_fn f = w64_find(dll, name);
    if (!f) return 0;
    pthread_mutex_lock(&g_slot_mu);
    for (uint32_t i = 0; i < g_nslots; i++)
        if (g_slots[i].fn == f && g_slots[i].name && !strcmp(g_slots[i].name, name)) { pthread_mutex_unlock(&g_slot_mu); return HLE_SENTINEL(i); }
    pthread_mutex_unlock(&g_slot_mu);
    char *nm = strdup(name);
    return w64_hostfn(nm, f);
}

const char *w64_hostfn_name(uint64_t va)
{
    if (!W64_IS_SENTINEL(va)) return NULL;
    uint64_t i = (va - HLE_BASE) / HLE_STRIDE;
    return i < g_nslots ? g_slots[i].name : NULL;
}

static __thread uint64_t t_cur_slot;
/* thread registry for the watchdog (W64_WATCH=<seconds>) */
typedef struct { CPU *c; uint8_t *teb; volatile int64_t slot; uint64_t tid; volatile int suspend, parked; } treg_t;
static treg_t g_threads[256];
static int g_nthreads, g_live_threads;
static __thread treg_t *t_reg;
const char *w64_current_hostfn(void) { return g_slots[t_cur_slot].name ? g_slots[t_cur_slot].name : "?"; }
void w64_reset_prof_slot(void) { if (t_reg) t_reg->slot = -1; t_cur_slot = 0; }
/* Not implemented: by default log it (once per import) and return 0 like a failed call, so a
 * bring-up run shows every missing function it reaches; W64_HARD_IMPORTS=1 stops instead. */
static void unimpl_import(CPU *c)
{
    slot_t *s = &g_slots[t_cur_slot];
    static int hard = -1;
    if (hard < 0) hard = getenv("W64_HARD_IMPORTS") != NULL;
    if (hard) w64_fatal(c, "unimplemented import %s!%s", s->dll ? s->dll : "?", s->name ? s->name : "?");
    static uint8_t seen[W64_SENT_SLOTS];
    if (!seen[t_cur_slot]) { seen[t_cur_slot] = 1; w64_log("[missing] %s!%s", s->dll ? s->dll : "?", s->name ? s->name : "?"); }
    c->rax = 0;
    c->rip = pop64(c);
}

/* ------------------------------------------------------------------ dispatch */
#define HT_BITS 20                     /* ~210k lifted functions over all modules */
#define HT_SIZE (1u << HT_BITS)
static struct { uint64_t va; void (*fn)(CPU *); } *g_ht;

static inline uint32_t ht_hash(uint64_t va) { return (uint32_t)((va * 0x9E3779B97F4A7C15ull) >> (64 - HT_BITS)); }

/* Host replacements for guest functions (runtime/src/hle_libs.c). The address must also be
 * listed in config/keep_dispatch.txt so callers go through dispatch(). */
typedef struct { uint64_t va; w64_fn fn; const char *name; } override_t;
static override_t g_ovr[64];
static int g_novr;
void w64_add_override(uint64_t va, w64_fn fn, const char *name)
{
    if (g_novr < 64) { g_ovr[g_novr].va = va; g_ovr[g_novr].fn = fn; g_ovr[g_novr].name = name; g_novr++; }
}

static void ht_build(void)
{
    g_ht = calloc(HT_SIZE, sizeof *g_ht);
    for (int m = 0; m < w64_nmodspecs; m++) {
        const recomp_entry_t *t = w64_modspecs[m].disp;
        for (uint32_t i = 0; i < *w64_modspecs[m].ndisp; i++) {
            uint32_t h = ht_hash(t[i].va);
            while (g_ht[h].va) h = (h + 1) & (HT_SIZE - 1);
            g_ht[h].va = t[i].va;
            g_ht[h].fn = t[i].fn;
        }
    }
    int off = getenv("W64_NO_OVERRIDES") != NULL;
    for (int k = 0; k < g_novr && !off; k++) {
        uint32_t h = ht_hash(g_ovr[k].va);
        while (g_ht[h].va && g_ht[h].va != g_ovr[k].va) h = (h + 1) & (HT_SIZE - 1);
        g_ht[h].va = g_ovr[k].va;
        g_ht[h].fn = g_ovr[k].fn;
        w64_log("[ovr] %#llx -> host %s", (unsigned long long)g_ovr[k].va, g_ovr[k].name);
    }
}

static void (*ht_lookup(uint64_t va))(CPU *)
{
    uint32_t h = ht_hash(va);
    while (g_ht[h].va) {
        if (g_ht[h].va == va) return g_ht[h].fn;
        h = (h + 1) & (HT_SIZE - 1);
    }
    return NULL;
}

/* W64_GLSTAT=1: calls per import/host function, reported per frame from SDL_GL_SwapWindow */
static uint32_t *g_slot_calls;
static int g_slot_stat = -1;
void w64_slotstat_report(uint64_t frames)
{
    if (!g_slot_calls || !frames) return;
    int top[16] = { 0 }; uint32_t topn[16] = { 0 };
    for (int i = 0; i < (int)W64_SENT_SLOTS; i++) {
        uint32_t n = g_slot_calls[i];
        if (!n) continue;
        for (int k = 0; k < 16; k++)
            if (n > topn[k]) {
                memmove(&top[k + 1], &top[k], (15 - k) * sizeof top[0]); memmove(&topn[k + 1], &topn[k], (15 - k) * sizeof topn[0]);
                top[k] = i; topn[k] = n; break;
            }
    }
    char buf[1024]; size_t o = 0;
    for (int k = 0; k < 16 && topn[k]; k++)
        o += (size_t)snprintf(buf + o, sizeof buf - o, " %s=%.1f", g_slots[top[k]].name ? g_slots[top[k]].name : "?", (double)topn[k] / (double)frames);
    w64_log("[glstat] calls/frame:%s", buf);
    memset(g_slot_calls, 0, W64_SENT_SLOTS * sizeof *g_slot_calls);
}

/* ---- cooperative SuspendThread (the IL2CPP Boehm GC stops the world with it) ----
 * Lifted code keeps registers in host locals between calls, so another thread's guest state is
 * only exact at a call into the runtime. A suspended thread therefore stops at its next import
 * call (before or after it); a thread that is inside an import already counts as stopped. */
static pthread_mutex_t g_susp_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_susp_cv = PTHREAD_COND_INITIALIZER;
static void w64_park(void)
{
    pthread_mutex_lock(&g_susp_mu);
    t_reg->parked = 1;
    pthread_cond_broadcast(&g_susp_cv);
    while (t_reg->suspend) pthread_cond_wait(&g_susp_cv, &g_susp_mu);
    t_reg->parked = 0;
    pthread_mutex_unlock(&g_susp_mu);
}
static treg_t *treg_of(uint64_t tid)
{
    for (int i = 0; i < g_nthreads; i++) if (g_threads[i].c && g_threads[i].tid == tid) return &g_threads[i];
    return NULL;
}
extern void hp_stutter_add_susp(uint64_t us) __attribute__((weak));
int w64_thread_suspend(uint64_t tid)            /* previous suspend count, -1 if unknown */
{
    treg_t *t = treg_of(tid);
    if (!t) return -1;
    if (t == t_reg) { w64_log("[thread] SuspendThread on itself ignored"); return 0; }
    pthread_mutex_lock(&g_susp_mu);
    int prev = t->suspend++;
    uint64_t t0 = w64_now_ns(), warned = 0;
    while (!t->parked && t->slot < 0 && t->c) {
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_nsec += 2000000;
        if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
        pthread_cond_timedwait(&g_susp_cv, &g_susp_mu, &ts);
        if (!warned && w64_now_ns() - t0 > 2000000000ull) {
            warned = 1;
            w64_log("[thread] SuspendThread(%#llx): still running guest code at %#llx after 2 s",
                    (unsigned long long)tid, (unsigned long long)t->c->rip);
        }
    }
    if (hp_stutter_add_susp) hp_stutter_add_susp((w64_now_ns() - t0) / 1000ull);
    pthread_mutex_unlock(&g_susp_mu);
    return prev;
}
int w64_thread_resume(uint64_t tid)
{
    treg_t *t = treg_of(tid);
    if (!t) return -1;
    pthread_mutex_lock(&g_susp_mu);
    int prev = t->suspend;
    if (t->suspend > 0) t->suspend--;
    pthread_cond_broadcast(&g_susp_cv);
    pthread_mutex_unlock(&g_susp_mu);
    return prev;
}
CPU *w64_thread_cpu(uint64_t tid) { treg_t *t = treg_of(tid); return t ? t->c : NULL; }

void dispatch(CPU *c, uint64_t target)
{
    uint64_t k = target - HLE_BASE;
    if (k < (uint64_t)W64_SENT_SLOTS * HLE_STRIDE) {
        uint64_t i = k / HLE_STRIDE;
        slot_t *s = &g_slots[i];
        if (g_slot_stat) {
            if (g_slot_stat < 0) { g_slot_stat = getenv("W64_GLSTAT") != NULL; if (g_slot_stat) g_slot_calls = calloc(W64_SENT_SLOTS, sizeof *g_slot_calls); }
            if (g_slot_calls) __atomic_fetch_add(&g_slot_calls[i], 1, __ATOMIC_RELAXED);
        }
        if (w64_trace) w64_log("[imp] %s", s->name);
        t_cur_slot = i;
        if (!s->fn) { unimpl_import(c); return; }
        if (t_reg) {
            int64_t sv = t_reg->slot;
            if (t_reg->suspend) w64_park();
            t_reg->slot = (int64_t)i; s->fn(c); t_reg->slot = sv;
            if (t_reg->suspend) w64_park();
        } else s->fn(c);
        return;
    }
    /* Fast path for native COM methods (DXVK D3D11/DXGI): host code never overlaps
     * guest PE VAs, so check before probing the 16 MB guest function hash table. */
    if (w64_native_code(target)) {
        static uint32_t ncslot = (uint32_t)-1;
        if (ncslot == (uint32_t)-1) ncslot = w64_import_slot("native", "COM method");
        t_cur_slot = ncslot;
        if (t_reg) {
            int64_t sv = t_reg->slot;
            if (t_reg->suspend) w64_park();
            t_reg->slot = (int64_t)ncslot; w64_native_call(c, target); t_reg->slot = sv;
            if (t_reg->suspend) w64_park();
        } else w64_native_call(c, target);
        return;
    }
    void (*fn)(CPU *) = ht_lookup(target);
    if (fn) { fn(c); return; }
    /* An import/dynapi thunk (`jmp [rip+disp]`) that is only ever used through
     * its address never made it into the catalog: follow the pointer. */
    w64_module_t *tm = w64_module_by_va(target);
    if (tm && target + 7 < tm->base + tm->size) {
        const uint8_t *b = (const uint8_t *)(uintptr_t)target;
        int rex = b[0] == 0x48;
        if (b[rex] == 0xFF && b[rex + 1] == 0x25) {
            int32_t disp;
            memcpy(&disp, b + rex + 2, 4);
            uint64_t slot = target + (uint64_t)(rex + 6) + (uint64_t)(int64_t)disp;
            dispatch(c, rd64(slot));
            return;
        }
    }
#ifdef W64_LAZY_JIT
    extern int w64_jit_dispatch(CPU *c, uint64_t target);
    if (tm && w64_jit_dispatch(c, target)) return;
#endif
    if (target == 0) w64_fatal(c, "call to NULL");
    w64_fatal(c, "dispatch to unknown guest address %#llx", (unsigned long long)target);
}

void dispatch_jmp(CPU *c, uint64_t target) { dispatch(c, target); }

/* eh64.c bookkeeping: the shadow call-stack depth is not tracked here. */
int  es3_cs_depth_get(void) { return 0; }
void es3_cs_depth_set(int d) { (void)d; }

/* ------------------------------------------------------------------ handles */
typedef struct { int type; void *obj; } hent_t;
#define HMAX 65536
static hent_t g_handles[HMAX];
static pthread_mutex_t g_h_mu = PTHREAD_MUTEX_INITIALIZER;

uint64_t w64_handle_new(int type, void *obj)
{
    pthread_mutex_lock(&g_h_mu);
    for (int i = 16; i < HMAX; i++)
        if (g_handles[i].type == H_FREE) {
            g_handles[i].type = type; g_handles[i].obj = obj;
            pthread_mutex_unlock(&g_h_mu);
            return (uint64_t)i * 4;
        }
    pthread_mutex_unlock(&g_h_mu);
    return 0;
}

static int h_index(uint64_t h) { return (h & 3) || h / 4 >= HMAX ? -1 : (int)(h / 4); }

void *w64_handle_get(uint64_t h, int type)
{
    int i = h_index(h);
    if (i < 0 || g_handles[i].type == H_FREE) return NULL;
    if (type && g_handles[i].type != type) return NULL;
    return g_handles[i].obj;
}

int w64_handle_type(uint64_t h) { int i = h_index(h); return i < 0 ? H_FREE : g_handles[i].type; }

void w64_handle_close(uint64_t h)
{
    int i = h_index(h);
    if (i < 0) return;
    pthread_mutex_lock(&g_h_mu);
    g_handles[i].type = H_FREE; g_handles[i].obj = NULL;
    pthread_mutex_unlock(&g_h_mu);
}

/* ------------------------------------------------------------------ TEB / TLS */
static uint8_t *g_peb;
static __thread CPU *t_cpu;
static atomic_uint g_next_tid = 0x1000;
__thread uint64_t w64_preset_tid;
uint64_t w64_alloc_tid(void) { return atomic_fetch_add(&g_next_tid, 4); }

void w64_set_last_error(uint32_t e) { if (w64_teb) memcpy(w64_teb + TEB_LAST_ERROR, &e, 4); }
uint32_t w64_get_last_error(void) { uint32_t e = 0; if (w64_teb) memcpy(&e, w64_teb + TEB_LAST_ERROR, 4); return e; }


/* Guest stack + TEB + implicit TLS block for the calling host thread. */
void w64_thread_attach(CPU *c)
{
    size_t stack_sz = 16u << 20;
    uint8_t *stk = mmap(NULL, stack_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (stk == MAP_FAILED) w64_fatal(NULL, "guest stack mmap failed");
    uint8_t *teb = calloc(1, TEB_SIZE);
    uint64_t hi = (uint64_t)(uintptr_t)(stk + stack_sz), lo = (uint64_t)(uintptr_t)stk;
    memcpy(teb + TEB_STACK_BASE, &hi, 8);
    memcpy(teb + TEB_STACK_LIMIT, &lo, 8);
    uint64_t self = (uint64_t)(uintptr_t)teb, peb = (uint64_t)(uintptr_t)g_peb;
    memcpy(teb + TEB_SELF, &self, 8);
    memcpy(teb + TEB_PEB, &peb, 8);
    uint64_t pid = 0x100, tid = w64_preset_tid ? w64_preset_tid : atomic_fetch_add(&g_next_tid, 4);
    memcpy(teb + TEB_PID, &pid, 8);
    memcpy(teb + TEB_TID, &tid, 8);
    { uint64_t ap = w64_tls_array_new(); memcpy(teb + TEB_TLS_PTR, &ap, 8); }
    w64_teb = teb;
    memset(c, 0, sizeof *c);
    c->rsp = hi - 0x100;
    c->mxcsr = 0x1F80;
    t_cpu = c;
    pthread_mutex_lock(&g_slot_mu);
    t_reg = NULL;
    for (int i = 0; i < g_nthreads && !t_reg; i++) if (!g_threads[i].c) t_reg = &g_threads[i];   /* entry of an exited thread */
    if (!t_reg && g_nthreads < 256) t_reg = &g_threads[g_nthreads++];
    if (t_reg) { t_reg->c = c; t_reg->teb = teb; t_reg->slot = -1; t_reg->tid = tid; }
    g_live_threads++;
    pthread_mutex_unlock(&g_slot_mu);
}

CPU *w64_cpu(void)
{
    if (!t_cpu) {
        /* Every guest thread funnels through here (CreateThread, thread pool, timers):
         * pin to perf cores once, before any guest code runs on it. */
        { unsigned long m = w64_perf_cpu_mask();
          if (m) { cpu_set_t set; CPU_ZERO(&set);
                   for (int i = 0; i < 32; i++) if (m & (1ul << i)) CPU_SET(i, &set);
                   sched_setaffinity(0, sizeof set, &set); } }
        CPU *c = calloc(1, sizeof(CPU));
        w64_thread_attach(c);
        w64_modules_thread_attach(c);       /* TLS callbacks + DllMain(DLL_THREAD_ATTACH) */
    }
    return t_cpu;
}

/* Undo w64_thread_attach when a guest thread ends (CreateThread / thread pool work): guest stack,
 * TEB (+ TLS expansion slots), implicit TLS block and the CPU struct. The game starts short-lived
 * threads all the time; keeping them would grow memory for as long as the game runs. */
void w64_thread_detach(void)
{
    CPU *c = t_cpu;
    uint8_t *teb = w64_teb;
    if (!c || !teb) return;
    pthread_mutex_lock(&g_slot_mu);
    if (t_reg) { t_reg->c = NULL; t_reg->teb = NULL; t_reg->slot = -1; t_reg->tid = 0; }
    g_live_threads--;
    pthread_mutex_unlock(&g_slot_mu);
    t_reg = NULL;
    uint64_t hi, lo, tlsp, ex;
    memcpy(&hi, teb + TEB_STACK_BASE, 8);
    memcpy(&lo, teb + TEB_STACK_LIMIT, 8);
    memcpy(&tlsp, teb + TEB_TLS_PTR, 8);
    memcpy(&ex, teb + TEB_TLS_EXP, 8);
    w64_tls_array_free(tlsp);
    if (ex) free((void *)(uintptr_t)ex);
    w64_teb = NULL;
    t_cpu = NULL;
    munmap((void *)(uintptr_t)lo, (size_t)(hi - lo));
    free(teb);
    free(c);
}

uint64_t w64_thread_id(void) { return w64_teb ? rd64((uint64_t)(uintptr_t)w64_teb + TEB_TID) : 0; }

/* ------------------------------------------------------------------ host -> guest */
#define W64_RET_MAGIC 0x00000000E5E2FFF0ull

uint64_t w64_callv(CPU *c, uint64_t fn, int n, const uint64_t *args, unsigned float_mask)
{
    uint64_t save_rsp = c->rsp, save_rip = c->rip;
    uint64_t sp = (c->rsp - 0x40) & ~15ull;
    int nst = n > 4 ? n - 4 : 0;
    sp -= (uint64_t)(0x20 + 8 * nst);
    sp &= ~15ull;
    for (int k = 0; k < nst; k++) wr64(sp + 0x20 + 8 * (uint64_t)k, args[4 + k]);
    uint64_t *r[4] = { &c->rcx, &c->rdx, &c->r8, &c->r9 };
    for (int k = 0; k < n && k < 4; k++) {
        *r[k] = args[k];
        if (float_mask & (1u << k)) { c->xmm[k].u64[0] = args[k]; c->xmm[k].u64[1] = 0; }
    }
    c->rsp = sp;
    push64(c, W64_RET_MAGIC);
    dispatch(c, fn);
    if (c->rsp != sp)
        w64_log("[call] %#llx returned with rsp off by %lld", (unsigned long long)fn, (long long)(c->rsp - sp));
    c->rsp = save_rsp;
    c->rip = save_rip;
    return c->rax;
}

uint64_t w64_call(CPU *c, uint64_t fn, int n, ...)
{
    uint64_t a[16] = { 0 };
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n && i < 16; i++) a[i] = va_arg(ap, uint64_t);
    va_end(ap);
    return w64_callv(c, fn, n, a, 0);
}

/* ------------------------------------------------------------------ loader */
static uint32_t u32at(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t u16at(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint64_t u64at(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

/* DMC5 draws 16:9 with bars on wider screens. Port of the in-memory method from TLin-Y's
 * DevilMayCry5_ARFix (MIT, github.com/TLin-Y/SteamAnyAspectRatioMods): read the display type as
 * "Fit", skip the borderless size check, and widen the four camera projections by screen/16:9
 * (same vertical view, more to the sides). Nothing is touched unless every site is found. */
static size_t uw_find(const uint8_t *img, size_t n, const int16_t *pat, size_t len, size_t *first)
{
    size_t hits = 0;
    for (size_t i = 0; i + len <= n; i++) {
        const uint8_t *p = memchr(img + i, pat[0], n - len - i + 1);
        if (!p) break;
        i = (size_t)(p - img);
        size_t k = 1;
        while (k < len && (pat[k] < 0 || img[i + k] == pat[k])) k++;
        if (k == len && !hits++) *first = i;
    }
    return hits;
}
static size_t uw_parse(const char *s, int16_t *out)
{
    size_t n = 0;
    for (; *s; s += s[2] ? 3 : 2, n++)
        out[n] = s[0] == '?' ? -1 : (int16_t)strtol((char[]){ s[0], s[1], 0 }, NULL, 16);
    return n;
}
static void uw_rel32(uint8_t *at, const uint8_t *target)
{
    int32_t d = (int32_t)(target - (at + 4));
    memcpy(at, &d, 4);
}
static void patch_dmc5_ultrawide(uint8_t *img, size_t size, int w, int h)
{
    static const char *fit_pat[2] = { "8B ?? 74 FF C8 83 F8 0F 0F 87", "8B ?? 74 83 C0 F9 83 F8 09 77" };
    static const struct { const char *pat; uint32_t end; int only_horizontal; } cam[4] = {
        { "F3 0F 10 47 38 F3 0F 59 05 ?? ?? ?? ?? F3 0F 59 05 ?? ?? ?? ?? E8 ?? ?? ?? ?? F3 0F 10 6F 30", 0x1A, 0 },
        { "F3 0F 10 47 38 F3 0F 59 05 ?? ?? ?? ?? 0F 29 74 24 30 F3 0F 10 77 30 F3 0F 59 05 ?? ?? ?? ?? 0F 29 7C 24 20 F3 0F 10 7F 34 F3 0F 59 05 ?? ?? ?? ?? E8 ?? ?? ?? ?? 80 7F 40 00", 0x36, 1 },
        { "F3 0F 10 87 C0 02 00 00 F3 0F 59 05 ?? ?? ?? ?? F3 0F 59 05 ?? ?? ?? ?? E8 ?? ?? ?? ?? F3 0F 10 AF B8 02 00 00", 0x1D, 0 },
        { "F3 0F 10 87 C0 02 00 00 F3 0F 59 05 ?? ?? ?? ?? 0F 29 74 24 30 F3 0F 10 B7 B8 02 00 00 F3 0F 59 05 ?? ?? ?? ?? 0F 29 7C 24 20 F3 0F 10 BF BC 02 00 00 F3 0F 59 05 ?? ?? ?? ?? E8 ?? ?? ?? ??", 0x3F, 0 },
    };
    float k = (float)w / (float)h / (16.0f / 9.0f);
    if (k < 1.005f) return;
    int16_t p[96];
    size_t n, at = 0, call[4], size_call = 0;

    for (int i = 0; i < 4; i++) {
        n = uw_parse(cam[i].pat, p);
        if (uw_find(img, size, p, n, &at) != 1) { w64_log("[dmc5] ultrawide skipped: camera %d not found", i + 1); return; }
        call[i] = at + cam[i].end - 5;
        if (img[call[i]] != 0xE8) return;
    }
    n = uw_parse(fit_pat[0], p);
    if (uw_find(img, size, p, n, &at) != 1 || at < 0x80) { w64_log("[dmc5] ultrawide skipped: display type not found"); return; }
    for (size_t q = at - 0x80; q < at && !size_call; q++) {   /* call to `movzx eax, byte [rcx+x]; ret` */
        if (img[q] != 0xE8) continue;
        int32_t d;
        memcpy(&d, img + q + 1, 4);
        int64_t t = (int64_t)q + 5 + d;
        if (t >= 0 && (size_t)t + 8 <= size && img[t] == 0x0F && img[t + 1] == 0xB6 && img[t + 2] == 0x81 && img[t + 7] == 0xC3)
            size_call = q;
    }
    if (!size_call) { w64_log("[dmc5] ultrawide skipped: size check not found"); return; }

    /* Room for the stubs: the zero padding after a code section, else the spare header page. */
    const size_t need = 4 + 4 * 40;
    size_t cave = 0, pe = u32at(img + 0x3c);
    const uint8_t *sh = img + pe + 24 + u16at(img + pe + 20);
    for (int i = 0; i < u16at(img + pe + 6) && !cave; i++, sh += 40) {
        if (!(u32at(sh + 36) & 0x20000000u)) continue;
        size_t end = ((size_t)u32at(sh + 12) + u32at(sh + 8) + 15) & ~(size_t)15;
        size_t lim = ((size_t)u32at(sh + 12) + u32at(sh + 8) + 0xFFF) & ~(size_t)0xFFF;
        if (end + need <= lim && lim <= size) cave = end;
    }
    if (!cave) cave = (0x1000 - need) & ~(size_t)15;
    for (size_t i = 0; i < need; i++)
        if (img[cave + i]) { w64_log("[dmc5] ultrawide skipped: no room for stubs"); return; }

    w64_patch_note(img + cave, 4, 0);
    w64_patch_note(img + cave + 4, need - 4, 1);
    memcpy(img + cave, &k, 4);
    for (int i = 0; i < 4; i++) {
        uint8_t *s = img + cave + 4 + 40 * i, *o = s;
        int32_t d;
        memcpy(&d, img + call[i] + 1, 4);
        const uint8_t *orig = img + call[i] + 5 + d;
        memcpy(o, "\x48\x83\xEC\x28\xE8", 5); uw_rel32(o + 5, orig); o += 9;      /* sub rsp,28h; call */
        if (cam[i].only_horizontal) { memcpy(o, "\x80\x7F\x40\x00\x75\x08", 6); o += 6; }
        memcpy(o, "\xF3\x0F\x59\x05", 4); uw_rel32(o + 4, img + cave); o += 8;    /* mulss xmm0,[k] */
        memcpy(o, "\x48\x83\xC4\x28\xC3", 5);                                    /* add rsp,28h; ret */
        w64_patch_note(img + call[i] + 1, 4, 1);
        uw_rel32(img + call[i] + 1, s);
    }
    for (int i = 0; i < 2; i++) {
        n = uw_parse(fit_pat[i], p);
        for (size_t from = 0; from < size && uw_find(img + from, size - from, p, n, &at); from += at + 1)
            if (!((img[from + at + 1] >> 3) & 7)) w64_patch_write(img + from + at, "\x31\xC0\x90", 3);
    }
    w64_patch_write(img + size_call, "\x31\xC0\x0F\x1F\x00", 5);
    if (!w64_patch_quiet) w64_log("[dmc5] ultrawide patched: %dx%d, view widened x%.3f", w, h, (double)k);
}

/* DMC5 writes its output size as a literal 1920x1080 at two call sites (create and resize of the
 * engine's swapchain), overriding the resolution it just applied from its own options. Rewrite the
 * immediates to the launcher size. Runs after the code cache is loaded. All four instructions must match, otherwise nothing is touched (other exe version). */
static void patch_dmc5_output_size(const w64_module_t *exe, int w, int h)
{
    static const struct { uint32_t rva; uint8_t op; uint32_t imm; } site[] = {
        { 0x24b79c9, 0xb9, 1080 }, { 0x24b79d6, 0xb8, 1920 },
        { 0x24b7ad9, 0xb9, 1080 }, { 0x24b7ae5, 0xb8, 1920 },
    };
    if (w < 320 || h < 240 || w > 4096 || h > 4096) return;
    for (size_t i = 0; i < sizeof site / sizeof *site; i++) {
        uint8_t want[6] = { 0x41, site[i].op };
        memcpy(want + 2, &site[i].imm, 4);
        if (site[i].rva + 6 > exe->size || memcmp((const void *)(uintptr_t)(exe->base + site[i].rva), want, 6)) {
            w64_log("[dmc5] output size patch skipped: unknown exe at rva %#x", site[i].rva);
            return;
        }
    }
    for (size_t i = 0; i < sizeof site / sizeof *site; i++) {
        uint32_t v = (uint32_t)(site[i].op == 0xb8 ? w : h);
        w64_patch_write((void *)(uintptr_t)(exe->base + site[i].rva + 2), &v, 4);
    }
    if (!w64_patch_quiet) w64_log("[dmc5] output size patched: 1920x1080 -> %dx%d", w, h);
    patch_dmc5_ultrawide((uint8_t *)(uintptr_t)exe->base, exe->size, w, h);
}

void w64_apply_output_patches(int w, int h) { patch_dmc5_output_size(&g_mods[0], w, h); }

int w64_load(const char *gamedir)
{
    /* Reserve the sentinel range so no host allocation can land there. */
    void *sres = mmap((void *)(uintptr_t)(HLE_BASE & ~0xFFFFull), (size_t)W64_SENT_SLOTS * HLE_STRIDE + 0x10000,
                      PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (sres == MAP_FAILED) w64_log("warning: could not reserve the sentinel range (%s)", strerror(errno));
    { void w64_fonts_init(void); w64_fonts_init(); }
    { char td[1200]; snprintf(td, sizeof td, "%s/C", w64_userdir); mkdir(td, 0777); snprintf(td, sizeof td, "%s/C/Temp", w64_userdir); mkdir(td, 0777); }
    { void w64_memreport_start(void); w64_memreport_start(); }
    if (w64_modules_init(gamedir)) return -1;
    w64_module_t *exe = &g_mods[0];
    uint64_t base = exe->base;
    w64_image_base = base;
    w64_image_size = exe->size;
    w64_entry = exe->entry;
    es3_eh_image_base = base;
    g_image_delta = 0;

    /* PEB: the fields the static CRT and common library code read directly */
    g_peb = calloc(1, 0x1000);
    memcpy(g_peb + 0x10, &base, 8);          /* ImageBaseAddress */
    {
        uint8_t *pp = calloc(1, 0x800);      /* RTL_USER_PROCESS_PARAMETERS */
        uint32_t ml = 0x800;
        memcpy(pp, &ml, 4); memcpy(pp + 4, &ml, 4);
        static uint16_t img[] = u"C:\\Game\\DevilMayCry5.exe", cmd[] = u"\"C:\\Game\\DevilMayCry5.exe\"", cwd[] = u"C:\\Game\\";
        uint16_t l;
        uint64_t q;
        l = (uint16_t)(sizeof img - 2); memcpy(pp + 0x60, &l, 2); l += 2; memcpy(pp + 0x62, &l, 2); q = (uint64_t)(uintptr_t)img; memcpy(pp + 0x68, &q, 8);
        l = (uint16_t)(sizeof cmd - 2); memcpy(pp + 0x70, &l, 2); l += 2; memcpy(pp + 0x72, &l, 2); q = (uint64_t)(uintptr_t)cmd; memcpy(pp + 0x78, &q, 8);
        l = (uint16_t)(sizeof cwd - 2); memcpy(pp + 0x38, &l, 2); l += 2; memcpy(pp + 0x3A, &l, 2); q = (uint64_t)(uintptr_t)cwd; memcpy(pp + 0x40, &q, 8);
        q = (uint64_t)(uintptr_t)pp; memcpy(g_peb + 0x20, &q, 8);
        uint8_t *ldr = calloc(1, 0x100);     /* PEB_LDR_DATA with empty module lists */
        uint32_t len = 0x58, init = 1;
        memcpy(ldr, &len, 4); memcpy(ldr + 4, &init, 4);
        for (int k = 0; k < 3; k++) { q = (uint64_t)(uintptr_t)(ldr + 0x10 + 16 * k); memcpy(ldr + 0x10 + 16 * k, &q, 8); memcpy(ldr + 0x18 + 16 * k, &q, 8); }
        q = (uint64_t)(uintptr_t)ldr; memcpy(g_peb + 0x18, &q, 8);
        q = 0x150000ull; memcpy(g_peb + 0x30, &q, 8);   /* ProcessHeap */
        uint32_t v;
        v = 10; memcpy(g_peb + 0x118, &v, 4);           /* OSMajorVersion */
        v = 0; memcpy(g_peb + 0x11C, &v, 4);
        uint16_t b = 19045; memcpy(g_peb + 0x120, &b, 2);
        v = 2; memcpy(g_peb + 0x124, &v, 4);            /* OSPlatformId */
        extern int w64_reported_cpus(void);
        v = (uint32_t)w64_reported_cpus();
        memcpy(g_peb + 0xB8, &v, 4);             /* NumberOfProcessors */
    }
    ht_build();
#ifdef W64_LAZY_JIT
    { extern int w64_jit_setup(const char *userdir); if (w64_jit_setup(w64_userdir)) return -1; }
#endif
    return 0;
}

static void *watchdog(void *arg)
{
    int secs = (int)(intptr_t)arg;
    for (;;) {
        sleep((unsigned)secs);
        { void w64_live_dump(void); if (getenv("W64_ALLOCLOG")) w64_live_dump(); }
        pthread_mutex_lock(&g_slot_mu);
        w64_log("[watch] ---- %d threads ----", g_live_threads);
        for (int i = 0; i < g_nthreads; i++) {
            treg_t *t = &g_threads[i];
            CPU *c = t->c;
            if (!c) continue;
            char buf[512];
            size_t o = 0;
            /* rsp is live state of a running thread: it may be anything. Stay inside the
             * guest stack, and copy through the kernel so a stale range fails, not faults. */
            uint64_t base = rd64((uint64_t)(uintptr_t)t->teb + TEB_STACK_BASE);
            uint64_t limit = rd64((uint64_t)(uintptr_t)t->teb + TEB_STACK_LIMIT);
            uint64_t rsp = c->rsp, stk[256];
            size_t words = 0;
            if (rsp >= limit && rsp < base) {
                size_t len = base - rsp < sizeof stk ? (size_t)(base - rsp) : sizeof stk;
                struct iovec dst = { stk, len }, src = { (void *)(uintptr_t)rsp, len };
                ssize_t got = syscall(SYS_process_vm_readv, getpid(), &dst, 1, &src, 1, 0);
                if (got > 0) words = (size_t)got / 8;
            }
            int n = 0;
            for (size_t w = 0; w < words && n < 8; w++) {
                uint64_t v = stk[w];
                if (w64_module_by_va(v) && v > w64_module_by_va(v)->base + 0x1000) {
                    o += (size_t)snprintf(buf + o, sizeof buf - o, " %llx", (unsigned long long)v); n++;
                }
            }
            buf[o] = 0;
            w64_log("[watch] tid %#llx rip %#llx in %s |%s", (unsigned long long)t->tid, (unsigned long long)c->rip,
                    t->slot >= 0 ? (g_slots[t->slot].name ? g_slots[t->slot].name : "?") : "-", buf);
        }
        pthread_mutex_unlock(&g_slot_mu);
    }
    return NULL;
}

/* ---- sampling profiler (W64_PROF=1): guest rip of every thread at ~1 kHz ---- */
static uint64_t func_of(uint64_t rip)
{
    for (int m = 0; m < w64_nmodspecs; m++) {
        const recomp_entry_t *t = w64_modspecs[m].disp;
        int n = (int)*w64_modspecs[m].ndisp;
        if (!n || rip < t[0].va || rip > t[n - 1].va + 0x100000) continue;
        int lo = 0, hi = n - 1, best = -1;
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            if (t[mid].va <= rip) { best = mid; lo = mid + 1; } else hi = mid - 1;
        }
        if (best >= 0) return t[best].va;
    }
    return 0;
}
#define PROF_N 8192
typedef struct { uint64_t va; uint64_t n; } prof_ent_t;
static prof_ent_t g_prof[PROF_N], g_prof_main[PROF_N];
volatile int g_w64_prof_enabled = 0;
uint64_t g_w64_com_calls = 0;

static void prof_add_tab(prof_ent_t *tab, uint64_t f)
{
    uint32_t h = (uint32_t)((f * 0x9E3779B97F4A7C15ull) >> 51) & (PROF_N - 1);
    for (int k = 0; k < PROF_N; k++, h = (h + 1) & (PROF_N - 1)) {
        if (tab[h].va == f) { tab[h].n++; return; }
        if (!tab[h].va) { tab[h].va = f; tab[h].n = 1; return; }
    }
}
static void prof_add(uint64_t f) { prof_add_tab(g_prof, f); }

static int is_idle_import(const char *nm)
{
    if (!nm) return 0;
    return !strcmp(nm, "WaitForSingleObject") || !strcmp(nm, "WaitForSingleObjectEx")
        || !strcmp(nm, "WaitForMultipleObjects") || !strcmp(nm, "WaitForMultipleObjectsEx")
        || !strcmp(nm, "Sleep") || !strcmp(nm, "SleepEx")
        || !strcmp(nm, "SleepConditionVariableCS") || !strcmp(nm, "SleepConditionVariableSRW")
        || !strcmp(nm, "SwitchToThread") || !strcmp(nm, "MsgWaitForMultipleObjectsEx")
        || !strcmp(nm, "GetMessageW") || !strcmp(nm, "GetMessageA");
}

static long read_sysfs_long(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    long v = -1;
    if (fscanf(f, "%ld", &v) != 1) v = -1;
    fclose(f);
    return v;
}

static void log_sys_snapshot(uint64_t *jit_out, uint64_t *com_out)
{
    long rss_kb = 0, swap_kb = 0, thr_cnt = 0;
    FILE *f = fopen("/proc/self/status", "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, "VmRSS:", 6)) sscanf(line + 6, "%ld", &rss_kb);
            else if (!strncmp(line, "VmSwap:", 7)) sscanf(line + 7, "%ld", &swap_kb);
            else if (!strncmp(line, "Threads:", 8)) sscanf(line + 8, "%ld", &thr_cnt);
        }
        fclose(f);
    }
    uint64_t com_n = __atomic_exchange_n(&g_w64_com_calls, 0, __ATOMIC_RELAXED);
    uint64_t jit_comp = 0, jit_cached = 0;
#ifdef W64_LAZY_JIT
    extern void w64_jit_stats(uint64_t *compiled_out, uint64_t *cached_out);
    w64_jit_stats(&jit_comp, &jit_cached);
#endif
    if (jit_out) *jit_out = jit_comp;
    if (com_out) *com_out = com_n;
    long c0 = read_sysfs_long("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
    long c2 = read_sysfs_long("/sys/devices/system/cpu/cpu2/cpufreq/scaling_cur_freq");
    long c7 = read_sysfs_long("/sys/devices/system/cpu/cpu7/cpufreq/scaling_cur_freq");
    long tz = read_sysfs_long("/sys/class/thermal/thermal_zone0/temp");
    char extra[160] = "";
    size_t pos = 0;
    if (c0 > 0 || c2 > 0 || c7 > 0)
        pos += (size_t)snprintf(extra + pos, sizeof extra - pos, " | cpu_mhz=%ld/%ld/%ld",
                                c0 > 0 ? c0 / 1000 : -1, c2 > 0 ? c2 / 1000 : -1, c7 > 0 ? c7 / 1000 : -1);
    if (tz > 0)
        snprintf(extra + pos, sizeof extra - pos, " | temp=%.1fC", tz > 1000 ? tz / 1000.0 : (double)tz);
    w64_log("[sys] rss=%ldMB swap=%ldMB threads=%ld | jit=%llu/%llu com=%llu%s",
            rss_kb >> 10, swap_kb >> 10, thr_cnt,
            (unsigned long long)jit_comp, (unsigned long long)jit_cached,
            (unsigned long long)com_n, extra);
}

static void *profiler(void *arg)
{
    /* Lightweight 250 Hz sampling profiler (dumps every 30 s): top ACTIVE guest functions &
     * host imports (excluding idle waits), per-thread active %, main-thread top 15,
     * process/JIT/COM/CPU/thermal snapshot ([sys]), and sleeping-thread stall dump ([prof-wait]). */
    (void)arg;
    uint64_t last = w64_now_ns(), total = 0, active = 0, main_act = 0;
    uint64_t thr_act[256] = { 0 }, thr_tot[256] = { 0 };
    uint64_t prev_jit = 0;
    int flat_jit_windows = 0;
    for (;;) {
        usleep(4000);
        pthread_mutex_lock(&g_slot_mu);
        for (int i = 0; i < g_nthreads && i < 256; i++) {
            treg_t *t = &g_threads[i];
            if (!t->c) continue;
            int64_t sl = t->slot;
            total++; thr_tot[i]++;
            if (sl >= 0) {
                const char *nm = g_slots[sl].name;
                if (!is_idle_import(nm)) {
                    uint64_t sv = HLE_SENTINEL(sl);
                    prof_add(sv); active++; thr_act[i]++;
                    if (i == 0) { prof_add_tab(g_prof_main, sv); main_act++; }
                }
                continue;
            }
            uint64_t rip = t->c->rip;
            if (!rip) continue;
            uint64_t f = func_of(rip);
            if (!f) f = rip;
            prof_add(f); active++; thr_act[i]++;
            if (i == 0) { prof_add_tab(g_prof_main, f); main_act++; }
        }
        pthread_mutex_unlock(&g_slot_mu);
        if (w64_now_ns() - last > 30000000000ull) {
            last = w64_now_ns();
            uint64_t top[20] = { 0 }, topn[20] = { 0 };
            for (int h = 0; h < PROF_N; h++) {
                if (!g_prof[h].va) continue;
                for (int k = 0; k < 20; k++)
                    if (g_prof[h].n > topn[k]) {
                        memmove(&top[k + 1], &top[k], (19 - k) * 8); memmove(&topn[k + 1], &topn[k], (19 - k) * 8);
                        top[k] = g_prof[h].va; topn[k] = g_prof[h].n; break;
                    }
            }
            uint64_t cur_jit = 0, cur_com = 0;
            log_sys_snapshot(&cur_jit, &cur_com);
            if (cur_jit > 0 && cur_jit == prev_jit) flat_jit_windows++;
            else flat_jit_windows = 0;
            prev_jit = cur_jit;
            w64_log("[prof] %llu active / %llu total samples (%d live threads)",
                    (unsigned long long)active, (unsigned long long)total, g_live_threads);
            for (int i = 0; i < g_nthreads && i < 256; i++) {
                if (thr_tot[i] && thr_act[i] * 10 >= thr_tot[i])
                    w64_log("[prof-thr] idx=%d tid=%#llx active=%llu/%llu (%.0f%%)",
                            i, (unsigned long long)g_threads[i].tid, (unsigned long long)thr_act[i],
                            (unsigned long long)thr_tot[i], 100.0 * (double)thr_act[i] / (double)thr_tot[i]);
            }
            if (flat_jit_windows >= 2) {
                /* Possible loading stall/deadlock: snapshot every waiting thread's host wait API and caller RIP. */
                pthread_mutex_lock(&g_slot_mu);
                for (int i = 0; i < g_nthreads && i < 256; i++) {
                    treg_t *t = &g_threads[i];
                    if (!t->c || !thr_tot[i] || thr_act[i] * 20 >= thr_tot[i]) continue;
                    int64_t sl = t->slot;
                    const char *nm = (sl >= 0 && sl < (int64_t)W64_SENT_SLOTS && g_slots[sl].name) ? g_slots[sl].name : "guest";
                    uint64_t rip = t->c->rip;
                    uint64_t a0 = t->c->rcx;
                    w64_log("[prof-wait] idx=%d tid=%#llx in=%s caller=%#llx a0=%#llx",
                            i, (unsigned long long)t->tid, nm, (unsigned long long)rip, (unsigned long long)a0);
                }
                pthread_mutex_unlock(&g_slot_mu);
            }
            for (int k = 0; k < 15 && top[k]; k++) {
                uint64_t va = top[k];
                const char *nm = NULL;
                if (va >= HLE_SENTINEL(0) && va < HLE_SENTINEL(W64_SENT_SLOTS)) nm = g_slots[(va - HLE_SENTINEL(0)) / 8].name;
                w64_log("[prof] %5.1f%% %#llx %s", 100.0 * (double)topn[k] / (double)(active ? active : 1),
                        (unsigned long long)va, nm ? nm : "");
            }
            uint64_t mtop[15] = { 0 }, mtopn[15] = { 0 };
            for (int h = 0; h < PROF_N; h++) {
                if (!g_prof_main[h].va) continue;
                for (int k = 0; k < 15; k++)
                    if (g_prof_main[h].n > mtopn[k]) {
                        memmove(&mtop[k + 1], &mtop[k], (14 - k) * 8); memmove(&mtopn[k + 1], &mtopn[k], (14 - k) * 8);
                        mtop[k] = g_prof_main[h].va; mtopn[k] = g_prof_main[h].n; break;
                    }
            }
            for (int k = 0; k < 15 && mtop[k]; k++) {
                uint64_t va = mtop[k];
                const char *nm = NULL;
                if (va >= HLE_SENTINEL(0) && va < HLE_SENTINEL(W64_SENT_SLOTS)) nm = g_slots[(va - HLE_SENTINEL(0)) / 8].name;
                w64_log("[prof-main] %5.1f%% %#llx %s", 100.0 * (double)mtopn[k] / (double)(main_act ? main_act : 1),
                        (unsigned long long)va, nm ? nm : "");
                /* Dump code around the hottest samples, to tell a spin-wait from real work.
                 * A sample may not be a block or instruction boundary, so start 16 bytes early. */
                if (k < 4 && va >= w64_image_base && va < w64_image_base + w64_image_size) {
                    uint64_t start = va >= w64_image_base + 16 ? va - 16 : va;
                    uint64_t left = w64_image_base + w64_image_size - start;
                    int len = left < 64 ? (int)left : 64;
                    char hex[129];
                    for (int b = 0; b < len; b++) snprintf(hex + 2 * b, 3, "%02x", ((const uint8_t *)(uintptr_t)start)[b]);
                    w64_log("[prof-code] va=%#llx start=%#llx off=%u %s", (unsigned long long)va,
                            (unsigned long long)start, (unsigned)(va - start), hex);
                    /* `call [rip+disp32]` right before va: name the import it goes through. */
                    const uint8_t *p = (const uint8_t *)(uintptr_t)va;
                    if (va >= w64_image_base + 6 && p[-6] == 0xFF && p[-5] == 0x15) {
                        int32_t disp;
                        memcpy(&disp, p - 4, 4);
                        uint64_t iat = va + (uint64_t)(int64_t)disp, target = 0;
                        if (iat >= w64_image_base && iat + 8 <= w64_image_base + w64_image_size)
                            memcpy(&target, (const void *)(uintptr_t)iat, 8);
                        const char *to = "?";
                        if (target >= HLE_SENTINEL(0) && target < HLE_SENTINEL(W64_SENT_SLOTS))
                            to = g_slots[(target - HLE_SENTINEL(0)) / 8].name;
                        else if (target && w64_native_code(target))
                            to = "native COM";
                        w64_log("[prof-call] va=%#llx after call to %s", (unsigned long long)va, to ? to : "?");
                    }
                }
            }
            memset(g_prof, 0, sizeof g_prof);
            memset(g_prof_main, 0, sizeof g_prof_main);
            memset(thr_act, 0, sizeof thr_act);
            memset(thr_tot, 0, sizeof thr_tot);
            total = active = main_act = 0;
        }
    }
    return NULL;
}

int w64_run_entry(void)
{
    if (getenv("W64_PROF") && atoi(getenv("W64_PROF")) != 0) { g_w64_prof_enabled = 1; pthread_t th; pthread_create(&th, NULL, profiler, NULL); }
    /* diagnostics only, and opt-in: dumping other threads' live state can itself segfault */
    { const char *w = getenv("W64_WATCH"); int s = w ? atoi(w) : 0;
      if (s > 0) { pthread_t th; pthread_create(&th, NULL, watchdog, (void *)(intptr_t)s); } }
    CPU *c = calloc(1, sizeof(CPU));
    w64_thread_attach(c);
    if (w64_module_attach(&g_mods[0])) w64_fatal(c, "module initialisation failed");
    w64_log("[run] entry %#llx", (unsigned long long)w64_entry);
    uint64_t r = w64_call(c, w64_entry, 0);
    w64_log("[run] entry returned %#llx", (unsigned long long)r);
    return (int)r;
}
