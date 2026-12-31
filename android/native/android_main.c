/*
 * android_main.c - SDL3 entry on Android for Devil May Cry 5 (RE Engine) (RE Engine, DX11).
 * SDLActivity calls SDL_main on its SDLThread with <game dir> <user dir>.
 */
#define _GNU_SOURCE
#include "w64.h"
#include <SDL3/SDL.h>
#include <android/log.h>
#include <android/native_window.h>
#include <dirent.h>
#include <dlfcn.h>
#include <jni.h>
#include <malloc.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

unsigned long w64_perf_cpu_mask(void);
void *hp_wsi_set_window(ANativeWindow *window);
int hp_wsi_has_window(void);
void hp_wsi_set_screen(uint32_t w, uint32_t h);
void hp_wsi_set_hz(uint32_t hz);
void hp_wsi_pause(int paused, int wait_ms);
void hp_dxvk_save_pipeline_cache(void) __attribute__((weak));
void dmc5LoadCustomVulkanDriver(const char *tempDir);
void *dmc5GetVulkanInstanceProcAddr(void);
const char *dmc5GetVulkanDriverSummary(void);
const char *dmc5GetDetectedGpu(void);
int hp_dxvk_load_backend(const char *ver, const char *userdir, void *vk_gipa);
const char *hp_dxvk_backend_name(void);
void w64_user32_set_screen(int w, int h);
void w64_user32_set_hz(int hz);
volatile int g_w64_paused = 0;
void w64_user32_post_input(uint32_t msg, uint64_t wp, uint64_t lp);
void w64_user32_key_state(int vk, int down);
void w64_user32_mouse_pos(int x, int y);
void w64_user32_mouse_delta(int dx, int dy);
void w64_user32_mouse_btn(int btn, int down);
void w64_user32_mouse_wheel(int wheel);
int w64_user32_cursor_shown(void);
void w64_user32_raw_mouse(int dx, int dy, uint16_t buttons, int16_t wheel);
void w64_user32_key(int vk, int down);
void w64_user32_click(int x, int y);
void w64_user32_hold_frames(int n);
unsigned long hp_present_count(void);
void w64_xinput_set(int idx, int connected, uint16_t buttons, uint8_t lt, uint8_t rt,
                    int16_t lx, int16_t ly, int16_t rx, int16_t ry);

extern __thread uint8_t *w64_teb;
CPU *w64_cpu(void);
const char *w64_current_hostfn(void);
int w64_user32_mode(int i, int *w, int *h);

static void on_fault(int sig, siginfo_t *si, void *uc)
{
    void *hpc = NULL;
    unsigned long long lr = 0, sp = 0;
#if defined(__aarch64__)
    if (uc) {
        const mcontext_t *mc = &((ucontext_t *)uc)->uc_mcontext;
        hpc = (void *)(uintptr_t)mc->pc;
        lr = (unsigned long long)mc->regs[30];
        sp = (unsigned long long)mc->sp;
    }
#elif defined(__x86_64__)
    if (uc) hpc = (void *)((ucontext_t *)uc)->uc_mcontext.gregs[REG_RIP];
#endif
    Dl_info dli;
    memset(&dli, 0, sizeof dli);
    const char *hsym = (hpc && dladdr(hpc, &dli) && dli.dli_sname) ? dli.dli_sname : "?";
    const char *hobj = (hpc && dli.dli_fname) ? dli.dli_fname : "?";
    uint64_t gva = 0;
    size_t goff = 0;
#ifdef W64_LAZY_JIT
    extern uint64_t w64_jit_lookup_host_pc(size_t host_pc, size_t *off_out);
    if (hpc) gva = w64_jit_lookup_host_pc((size_t)(uintptr_t)hpc, &goff);
#endif
    w64_log("[CRASH] signal %d addr=%p host_pc=%p (%s in %s) lr=%#llx sp=%#llx guest_fn=%#llx+%#zx last_hostfn=%s",
            sig, si ? si->si_addr : NULL, hpc, hsym, hobj, lr, sp,
            (unsigned long long)gva, goff, w64_current_hostfn());
#if defined(__aarch64__)
    /* Native frames (frame-pointer walk): which library called into the faulting one.
     * Symbolize with: llvm-addr2line -Cfe <unstripped .so> <offset> */
    if (uc) {
        uintptr_t fp = ((ucontext_t *)uc)->uc_mcontext.regs[29], low = (uintptr_t)sp;
        for (int i = 0; i < 24 && fp >= low && fp - (uintptr_t)sp < (1u << 20) && !(fp & 7); i++) {
            uintptr_t next = ((const uintptr_t *)fp)[0], ret = ((const uintptr_t *)fp)[1];
            Dl_info f;
            if (ret && dladdr((const void *)ret, &f) && f.dli_fname)
                w64_log("[CRASH] #%d %s+%#lx %s", i, f.dli_fname, (unsigned long)(ret - (uintptr_t)f.dli_fbase),
                        f.dli_sname ? f.dli_sname : "");
            if (next <= fp) break;
            low = next;
            fp = next;
        }
    }
#endif
#ifdef W64_LAZY_JIT
    { void w64_jit_sync_fault(CPU *c); if (w64_teb) w64_jit_sync_fault(w64_cpu()); }
#endif
    if (w64_teb) w64_backtrace(w64_cpu());
    /* Loop analysis: stack locals (loop count at rsp+0x20) and the whole faulting guest block. */
    if (w64_teb) {
        CPU *c = w64_cpu();
        const uint32_t *s = (const uint32_t *)(uintptr_t)c->rsp;
        w64_log("[loop] ebx=%#x rdi=%#llx [rsp+20]=%#x [rsp+28]=%#llx [rsp+44]=%#x", (unsigned)c->rbx,
                (unsigned long long)c->rdi, s[8], *(const unsigned long long *)(s + 10), s[17]);
    }
    if (gva && w64_module_by_va(gva)) {
        const uint8_t *q = (const uint8_t *)(uintptr_t)gva;
        for (int off = 0; off < 0x300; off += 64) {
            char hex[129];
            for (int i = 0; i < 64; i++) snprintf(hex + 2 * i, 3, "%02x", q[off + i]);
            w64_log("[loop-code] %#llx %s", (unsigned long long)(gva + off), hex);
        }
    }
    fflush(stderr);
    _exit(128 + sig);
}

void w64_shutdown(int code)
{
    w64_log("[android] exit %d", code);
    _exit(code);
}

static void env_from_property(void)
{
    char v[PROP_VALUE_MAX] = "";
    __system_property_get("debug.dmc5recomp.env", v);
    if (!v[0]) return;
    char *save = NULL;
    for (char *t = strtok_r(v, ";", &save); t; t = strtok_r(NULL, ";", &save)) {
        char *eq = strchr(t, '=');
        if (!eq) continue;
        *eq = 0;
        setenv(t, eq + 1, 1);
        __android_log_print(ANDROID_LOG_INFO, "DMC5Recomp", "env %s=%s", t, eq + 1);
    }
}

static int g_rc = -1;
static void *game_thread(void *arg)
{
    (void)arg;
    { unsigned long m = w64_perf_cpu_mask();
      if (m) { cpu_set_t set; CPU_ZERO(&set);
               for (int i = 0; i < 32; i++) if (m & (1ul << i)) CPU_SET(i, &set);
               if (sched_setaffinity(0, sizeof set, &set) == 0)
                   w64_log("[cpu] main game thread pinned mask=0x%lx", m);
               else w64_log("[cpu] main thread affinity failed"); } }
    if (w64_load(w64_gamedir)) { w64_log("[android] cannot load the game from %s", w64_gamedir); g_rc = 2; return NULL; }
    g_rc = w64_run_entry();
    w64_log("[android] game returned %d", g_rc);
    w64_shutdown(g_rc);
    return NULL;
}

static SDL_Window *g_win;
static SDL_AudioStream *g_astream;
/* Live settings from the in-game overlay: {fps cap, pacing on, paused}. The DXVK plugin reads it
 * through HP_LIVE_CTL (same process). */
static int g_live[3] = { 60, 1, 0 };
static float g_volume = 1.0f;
JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeSetLive(JNIEnv *env, jclass cls,
        jint cap, jboolean pacing, jboolean paused, jfloat volume)
{
    (void)env; (void)cls;
    __atomic_store_n(&g_live[0], cap, __ATOMIC_RELAXED);
    __atomic_store_n(&g_live[1], pacing ? 1 : 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_live[2], paused ? 1 : 0, __ATOMIC_RELAXED);
    g_volume = volume;
    if (g_astream) SDL_SetAudioStreamGain(g_astream, paused ? 0.0f : volume);
    if (!getenv("HP_LIVE_CTL")) {
        char p[32];
        snprintf(p, sizeof p, "%p", (void *)g_live);
        setenv("HP_LIVE_CTL", p, 1);
    }
}
static int g_ach = 2;
static pthread_mutex_t g_audio_mu = PTHREAD_MUTEX_INITIALIZER;

static void attach_surface(void)
{
    ANativeWindow *nw = SDL_GetPointerProperty(SDL_GetWindowProperties(g_win), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, NULL);
    hp_wsi_set_window(nw);
    w64_log("[android] surface %p", (void *)nw);
}

#define WM_ACTIVATEAPP 0x001C

static void heap_trim(void)
{
#ifdef M_PURGE
    mallopt(M_PURGE, 0);
#endif
}

static bool SDLCALL app_lifecycle_watch(void *userdata, SDL_Event *e)
{
    (void)userdata;
    if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        g_w64_paused = 1;
        if (g_astream) {
            SDL_PauseAudioStreamDevice(g_astream);
            SDL_ClearAudioStream(g_astream);
        }
        w64_user32_post_input(WM_ACTIVATEAPP, 0, 0);
        hp_wsi_pause(1, 2000);
        hp_wsi_set_window(NULL);
        if (hp_dxvk_save_pipeline_cache) hp_dxvk_save_pipeline_cache();
        void w64_rumble_set(uint16_t left, uint16_t right);
        w64_rumble_set(0, 0);
        heap_trim();
        w64_log("[android] paused (surface detached, heap purged)");
    } else if (e->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        g_w64_paused = 0;
        attach_surface();
        hp_wsi_pause(0, 0);
        if (g_astream) SDL_ResumeAudioStreamDevice(g_astream);
        w64_user32_post_input(WM_ACTIVATEAPP, 1, 0);
    }
    return true;
}

/* ---- audio: WASAPI -> single smooth SDL3 stereo float stream ---- */
static int g_dev_frames = 1024;
int w64_audio_sink_open(int rate, int channels)
{
    pthread_mutex_lock(&g_audio_mu);
    if (g_astream) {
        pthread_mutex_unlock(&g_audio_mu);
        return 0;
    }
    const char *ll_env = getenv("W64_AUDIO_LL");
    int low_latency = (ll_env && *ll_env) ? atoi(ll_env) : 1;
    SDL_SetHint(SDL_HINT_ANDROID_LOW_LATENCY_AUDIO, low_latency ? "1" : "0");
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, low_latency ? "512" : "1024");
    SDL_AudioSpec spec = { SDL_AUDIO_F32, channels, rate };
    g_astream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (!g_astream && low_latency) {
        low_latency = 0;
        SDL_SetHint(SDL_HINT_ANDROID_LOW_LATENCY_AUDIO, "0");
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "1024");
        g_astream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    }
    if (g_astream) SDL_SetAudioStreamGain(g_astream, g_volume);
    if (!g_astream) {
        w64_log("[android] audio: %s", SDL_GetError());
        pthread_mutex_unlock(&g_audio_mu);
        return -1;
    }
    g_ach = channels;
    SDL_AudioSpec dev_spec = { 0 };
    int dev_frames = 0;
    SDL_AudioDeviceID dev_id = SDL_GetAudioStreamDevice(g_astream);
    if (dev_id && SDL_GetAudioDeviceFormat(dev_id, &dev_spec, &dev_frames) && dev_frames > 0)
        g_dev_frames = dev_frames;
    w64_log("[android] audio opened: driver=%s dev=%dHz %dch frames=%d (req=%dHz %dch) ll=%d",
            SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?",
            dev_spec.freq, dev_spec.channels, g_dev_frames, rate, channels, low_latency);
    SDL_ResumeAudioStreamDevice(g_astream);
    pthread_mutex_unlock(&g_audio_mu);
    return 0;
}
void w64_audio_sink_write(const float *frames, int n) { if (g_astream) SDL_PutAudioStreamData(g_astream, frames, n * g_ach * (int)sizeof(float)); }
int w64_audio_sink_queued(void) { return g_astream ? SDL_GetAudioStreamQueued(g_astream) / (g_ach * (int)sizeof(float)) : 0; }
int w64_audio_sink_dev_frames(void) { return g_dev_frames; }

/* ---- gamepads -> XInput pad 0 (SDL hardware gamepad + on-screen PadView) ---- */
static SDL_Gamepad *g_pad;
static struct { uint16_t buttons; uint8_t lt, rt; int16_t lx, ly, rx, ry; } g_hw, g_vpad;
static pthread_mutex_t g_pad_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_sw, g_sh;

/* ---- Rumble (hardware gamepad + Android phone Vibrator) & live sensitivity/FPS ---- */
static volatile int g_rumble_mode = 3; /* 0=off, 1=gamepad, 2=phone, 3=both */
static volatile float g_mouse_sens = 1.0f;
static JavaVM *g_jvm = NULL;
static jclass g_act_cls = NULL;
static jmethodID g_rumble_mid = NULL;
static pthread_mutex_t g_rumble_mu = PTHREAD_MUTEX_INITIALIZER;
static uint16_t g_last_rl = 0, g_last_rr = 0;
static uint64_t g_last_rumble_ms = 0, g_last_phone_ms = 0;

static uint64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

static void phone_rumble_jni(uint16_t left, uint16_t right)
{
    JavaVM *jvm = __atomic_load_n(&g_jvm, __ATOMIC_ACQUIRE);
    jclass cls = __atomic_load_n(&g_act_cls, __ATOMIC_ACQUIRE);
    jmethodID mid = __atomic_load_n(&g_rumble_mid, __ATOMIC_ACQUIRE);
    if (!jvm || !cls || !mid) return;
    JNIEnv *env = NULL;
    int attached = 0;
    jint st = (*jvm)->GetEnv(jvm, (void **)&env, JNI_VERSION_1_6);
    if (st == JNI_EDETACHED) {
        if ((*jvm)->AttachCurrentThread(jvm, &env, NULL) != JNI_OK || !env) return;
        attached = 1;
    } else if (st != JNI_OK || !env) {
        return;
    }
    (*env)->CallStaticVoidMethod(env, cls, mid, (jint)left, (jint)right);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (attached) (*jvm)->DetachCurrentThread(jvm);
}

void w64_rumble_set(uint16_t left, uint16_t right)
{
    int mode = __atomic_load_n(&g_rumble_mode, __ATOMIC_RELAXED);
    if (mode == 0) { left = 0; right = 0; }
    uint64_t now = mono_ms();
    pthread_mutex_lock(&g_rumble_mu);
    int changed = (left != g_last_rl || right != g_last_rr);
    int keepalive = ((left || right) && (now - g_last_rumble_ms >= 220));
    if (!changed && !keepalive) {
        pthread_mutex_unlock(&g_rumble_mu);
        return;
    }
    g_last_rl = left;
    g_last_rr = right;
    g_last_rumble_ms = now;
    int do_phone = (mode & 2) && (left == 0 && right == 0 ? 1 : (now - g_last_phone_ms >= 40));
    if (do_phone) g_last_phone_ms = now;
    pthread_mutex_unlock(&g_rumble_mu);

    if (mode & 1) {
        pthread_mutex_lock(&g_pad_mu);
        SDL_Gamepad *pad = g_pad;
        if (pad) SDL_RumbleGamepad(pad, left, right, (left || right) ? 600 : 0);
        pthread_mutex_unlock(&g_pad_mu);
    }
    if (do_phone) {
        phone_rumble_jni(left, right);
    }
}

JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeBindHost(JNIEnv *env, jclass cls)
{
    JavaVM *jvm = NULL;
    if ((*env)->GetJavaVM(env, &jvm) == JNI_OK && jvm) {
        jclass gcls = (jclass)(*env)->NewGlobalRef(env, cls);
        jmethodID mid = gcls ? (*env)->GetStaticMethodID(env, gcls, "onNativeRumble", "(II)V") : NULL;
        if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); mid = NULL; }
        __atomic_store_n(&g_act_cls, gcls, __ATOMIC_RELEASE);
        __atomic_store_n(&g_rumble_mid, mid, __ATOMIC_RELEASE);
        __atomic_store_n(&g_jvm, jvm, __ATOMIC_RELEASE);
    }
}

JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeSetRumbleMode(JNIEnv *env, jclass cls, jint mode)
{
    (void)env; (void)cls;
    int m = (int)mode;
    if (m < 0 || m > 3) m = 3;
    __atomic_store_n(&g_rumble_mode, m, __ATOMIC_RELAXED);
    if (!(m & 1)) {
        pthread_mutex_lock(&g_pad_mu);
        if (g_pad) SDL_RumbleGamepad(g_pad, 0, 0, 0);
        pthread_mutex_unlock(&g_pad_mu);
    }
    if (!(m & 2)) phone_rumble_jni(0, 0);
}

JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeSetMouseSens(JNIEnv *env, jclass cls, jfloat sens)
{
    (void)env; (void)cls;
    if (sens < 0.2f) sens = 0.2f;
    if (sens > 4.0f) sens = 4.0f;
    g_mouse_sens = sens;
}

JNIEXPORT jint JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeGetFpsTenths(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    static unsigned long s_prev_n = 0;
    static uint64_t s_prev_ms = 0;
    static int s_fps10 = 0;
    unsigned long n = hp_present_count();
    uint64_t now = mono_ms();
    if (s_prev_ms == 0) { s_prev_n = n; s_prev_ms = now; return 0; }
    uint64_t dt = now - s_prev_ms;
    if (dt >= 400) {
        unsigned long dn = (n >= s_prev_n) ? (n - s_prev_n) : 0;
        s_fps10 = (int)((dn * 10000ull + dt / 2) / dt);
        s_prev_n = n;
        s_prev_ms = now;
    }
    return (jint)s_fps10;
}

JNIEXPORT jstring JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeGetDxvkName(JNIEnv *env, jclass cls)
{
    (void)cls;
    return (*env)->NewStringUTF(env, hp_dxvk_backend_name());
}

static void pad_publish(void)
{
    pthread_mutex_lock(&g_pad_mu);
    #define PICK(f) (g_vpad.f ? g_vpad.f : g_hw.f)
    w64_xinput_set(0, 1, g_hw.buttons | g_vpad.buttons,
                   g_hw.lt > g_vpad.lt ? g_hw.lt : g_vpad.lt,
                   g_hw.rt > g_vpad.rt ? g_hw.rt : g_vpad.rt,
                   PICK(lx), PICK(ly), PICK(rx), PICK(ry));
    #undef PICK
    pthread_mutex_unlock(&g_pad_mu);
}

static uint16_t xbutton(int b)
{
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return 0x1000; case SDL_GAMEPAD_BUTTON_EAST: return 0x2000;
    case SDL_GAMEPAD_BUTTON_WEST: return 0x4000; case SDL_GAMEPAD_BUTTON_NORTH: return 0x8000;
    case SDL_GAMEPAD_BUTTON_BACK: return 0x20; case SDL_GAMEPAD_BUTTON_START: return 0x10;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return 0x40; case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return 0x80;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return 0x100; case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return 0x200;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return 0x1; case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return 0x2;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return 0x4; case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return 0x8;
    }
    return 0;
}

static int16_t inv(int16_t v) { return v == -32768 ? 32767 : (int16_t)-v; }

static int gamepad_event_update(const SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        if (!g_pad) { g_pad = SDL_OpenGamepad(e->gdevice.which); w64_log("[android] gamepad %s", g_pad ? SDL_GetGamepadName(g_pad) : "?"); }
        return 1;
    case SDL_EVENT_GAMEPAD_REMOVED:
        if (g_pad && SDL_GetGamepadID(g_pad) == e->gdevice.which) { SDL_CloseGamepad(g_pad); g_pad = NULL; memset(&g_hw, 0, sizeof g_hw); }
        return 1;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        uint16_t m = xbutton(e->gbutton.button);
        if (e->gbutton.down) g_hw.buttons |= m; else g_hw.buttons &= (uint16_t)~m;
        return 1;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        int16_t v = e->gaxis.value;
        switch (e->gaxis.axis) {
        case SDL_GAMEPAD_AXIS_LEFTX: g_hw.lx = v; break;
        case SDL_GAMEPAD_AXIS_LEFTY: g_hw.ly = inv(v); break;
        case SDL_GAMEPAD_AXIS_RIGHTX: g_hw.rx = v; break;
        case SDL_GAMEPAD_AXIS_RIGHTY: g_hw.ry = inv(v); break;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: g_hw.lt = (uint8_t)(v > 0 ? v >> 7 : 0); break;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: g_hw.rt = (uint8_t)(v > 0 ? v >> 7 : 0); break;
        }
        return 1;
    }
    default: return 0;
    }
}

JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeSetPad(JNIEnv *env, jclass cls, jint buttons, jint lt, jint rt,
                                                                       jint lx, jint ly, jint rx, jint ry)
{
    (void)env; (void)cls;
    pthread_mutex_lock(&g_pad_mu);
    g_vpad.buttons = (uint16_t)buttons; g_vpad.lt = (uint8_t)lt; g_vpad.rt = (uint8_t)rt;
    g_vpad.lx = (int16_t)lx; g_vpad.ly = (int16_t)ly; g_vpad.rx = (int16_t)rx; g_vpad.ry = (int16_t)ry;
    pthread_mutex_unlock(&g_pad_mu);
    pad_publish();
}

static void *tap_thread(void *arg)
{
    uint64_t packed = (uint64_t)(uintptr_t)arg;
    int px = (int)(uint32_t)(packed & 0xFFFFFFFFu);
    int py = (int)(uint32_t)(packed >> 32);
    w64_user32_click(px, py);
    return NULL;
}

JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeTap(JNIEnv *env, jclass cls, jfloat x, jfloat y)
{
    (void)env; (void)cls;
    int px = (int)(x * (float)(g_sw > 0 ? g_sw : 1280));
    int py = (int)(y * (float)(g_sh > 0 ? g_sh : 720));
    uint64_t packed = (uint64_t)(uint32_t)px | ((uint64_t)(uint32_t)py << 32);
    pthread_t th;
    if (pthread_create(&th, NULL, tap_thread, (void *)(uintptr_t)packed) == 0) pthread_detach(th);
}

JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeLook(JNIEnv *env, jclass cls, jfloat dx, jfloat dy)
{
    (void)env; (void)cls;
    float s = g_mouse_sens;
    int mx = (int)(dx * (float)(g_sw > 0 ? g_sw : 1280) * 1.2f * s);
    int my = (int)(dy * (float)(g_sh > 0 ? g_sh : 720) * 1.2f * s);
    if (mx || my) w64_user32_raw_mouse(mx, my, 0, 0);
}

JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeKey(JNIEnv *env, jclass cls, jint vk, jboolean down)
{
    (void)env; (void)cls;
    if (vk) w64_user32_key((int)vk, down ? 1 : 0);
}

JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeMouseMove(JNIEnv *env, jclass cls, jfloat x, jfloat y, jboolean relative)
{
    (void)env; (void)cls;
    if (relative) {
        float s = g_mouse_sens;
        float sx = x * s, sy = y * s;
        int dx = (int)(sx + (sx >= 0 ? 0.5f : -0.5f));
        int dy = (int)(sy + (sy >= 0 ? 0.5f : -0.5f));
        if (dx || dy) w64_user32_mouse_delta(dx, dy);
    } else {
        int px = (int)(x * (float)(g_sw > 0 ? g_sw : 1280));
        int py = (int)(y * (float)(g_sh > 0 ? g_sh : 720));
        w64_user32_mouse_pos(px, py);
        uint64_t lp = ((uint64_t)(uint16_t)px) | ((uint64_t)(uint16_t)py << 16);
        w64_user32_post_input(0x0200 /* WM_MOUSEMOVE */, 0, lp);
    }
}

JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeMouseButton(JNIEnv *env, jclass cls, jint btn, jboolean down)
{
    (void)env; (void)cls;
    w64_user32_mouse_btn((int)btn, down ? 1 : 0);
}

JNIEXPORT void JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeMouseWheel(JNIEnv *env, jclass cls, jint wheel)
{
    (void)env; (void)cls;
    w64_user32_mouse_wheel((int)wheel);
}

JNIEXPORT jboolean JNICALL Java_com_shakahuang_dmc5recomp_Dmc5Activity_nativeCursorShown(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return w64_user32_cursor_shown() ? JNI_TRUE : JNI_FALSE;
}

static int vk_from_scancode(int sc)
{
    if (sc >= 4 && sc <= 29) return 'A' + (sc - 4);
    if (sc >= 30 && sc <= 38) return '1' + (sc - 30);
    if (sc == 39) return '0';
    if (sc >= 58 && sc <= 69) return 0x70 + (sc - 58);
    switch (sc) {
    case 40: return 0x0D; case 41: return 0x1B; case 42: return 0x08; case 43: return 0x09; case 44: return 0x20;
    case 45: return 0xBD; case 46: return 0xBB; case 47: return 0xDB; case 48: return 0xDD; case 49: return 0xDC;
    case 51: return 0xBA; case 52: return 0xDE; case 53: return 0xC0; case 54: return 0xBC; case 55: return 0xBE;
    case 56: return 0xBF; case 57: return 0x14;
    case 73: return 0x2D; case 74: return 0x24; case 75: return 0x21; case 76: return 0x2E; case 77: return 0x23;
    case 78: return 0x22; case 79: return 0x27; case 80: return 0x25; case 81: return 0x28; case 82: return 0x26;
    case 224: case 228: return 0x11;
    case 225: case 229: return 0x10;
    case 226: case 230: return 0x12;
    }
    return 0;
}

static void key(const SDL_KeyboardEvent *k)
{
    int vk = vk_from_scancode(k->scancode);
    if (vk) w64_user32_key(vk, k->type == SDL_EVENT_KEY_DOWN);
}

static void mkdirs(const char *path)
{
    char buf[1400];
    snprintf(buf, sizeof buf, "%s", path);
    for (char *p = buf + 1; *p; p++) {
        if (*p == '/') { *p = '\0'; mkdir(buf, 0777); *p = '/'; }
    }
    mkdir(buf, 0777);
}

/* The game saves dmc5config.ini itself, so an old 1920x1080 can survive there while the launcher
 * settings (and the seed signature) stay the same. Rewrite only the resolution keys every launch. */
static void enforce_dmc5_resolution(const char *path, int sw, int sh, int res_idx)
{
    FILE *f = fopen(path, "rb");
    if (!f) return;
    int write_pc = res_idx >= 0;
    char line[1024], nw[64], pc[32];
    snprintf(nw, sizeof nw, "NormalWindowResolution=%d,%d\r\n", sw, sh);
    snprintf(pc, sizeof pc, "PCResolution=%d\r\n", res_idx);
    int has_nw = 0, has_pc = 0, has_sec = 0, in_sec = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '[') { in_sec = !strncmp(line, "[RenderConfig]", 14); if (in_sec) has_sec = 1; }
        else if (in_sec && !strncmp(line, "NormalWindowResolution=", 23)) { has_nw = 1; w64_log("[android] ini before: %.*s", (int)strcspn(line, "\r\n"), line); }
        else if (in_sec && !strncmp(line, "PCResolution=", 13)) { has_pc = 1; w64_log("[android] ini before: %.*s", (int)strcspn(line, "\r\n"), line); }
    }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return; }
    char tmp[1600];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *o = fopen(tmp, "wb");
    if (!o) { fclose(f); return; }
    in_sec = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '[') in_sec = !strncmp(line, "[RenderConfig]", 14);
        if (in_sec && !strncmp(line, "NormalWindowResolution=", 23)) fputs(nw, o);
        else if (in_sec && !strncmp(line, "PCResolution=", 13)) fputs(write_pc ? pc : line, o);
        else {
            fputs(line, o);
            if (!strncmp(line, "[RenderConfig]", 14)) {
                if (!strchr(line, '\n')) fputs("\r\n", o);
                if (!has_nw) fputs(nw, o);
                if (!has_pc && write_pc) fputs(pc, o);
            }
        }
    }
    if (!has_sec && (!has_nw || (!has_pc && write_pc)))
        fprintf(o, "\r\n[RenderConfig]\r\n%s%s", has_nw ? "" : nw, (!has_pc && write_pc) ? pc : "");
    int bad = ferror(f) || ferror(o);
    fclose(f);
    if (fclose(o) != 0) bad = 1;
    if (bad || rename(tmp, path) != 0) { unlink(tmp); w64_log("[android] dmc5config.ini update failed"); return; }
    w64_log("[android] dmc5config.ini now %dx%d, PCResolution=%d", sw, sh, res_idx);
}

/* RE Engine's own render scale (the PC ini key is ImageQualityRate). The game keeps a 1920x1080
 * swapchain, so scale the 3D render by launcher width / 1920, times the menu's Image Quality.
 * The in-game slider goes down to 50%. */
static void set_dmc5_key(const char *path, const char *key, const char *val)
{
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char tmp[1600], line[1024];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *o = fopen(tmp, "wb");
    if (!o) { fclose(f); return; }
    size_t kl = strlen(key);
    int written = 0, in_sec = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '[') in_sec = !strncmp(line, "[RenderConfig]", 14);
        else if (in_sec && !strncmp(line, key, kl) && line[kl] == '=') continue;
        fputs(line, o);
        if (!written && !strncmp(line, "[RenderConfig]", 14)) {
            if (!strchr(line, '\n')) fputs("\r\n", o);
            fprintf(o, "%s=%s\r\n", key, val);
            written = 1;
        }
    }
    if (!written) fprintf(o, "\r\n[RenderConfig]\r\n%s=%s\r\n", key, val);
    int bad = ferror(f) || ferror(o);
    fclose(f);
    if (fclose(o) != 0) bad = 1;
    if (bad || rename(tmp, path) != 0) { unlink(tmp); w64_log("[android] %s update failed", key); }
}

static void set_dmc5_image_rate(const char *path, int sw, const char *gfx_env)
{
    int imgq = 5;                                   /* menu index: 0 = 50% ... 5 = 100% */
    const char *q = gfx_env ? strstr(gfx_env, "imgq=") : NULL;
    if (q) imgq = atoi(q + 5);
    double rate = (50 + 10 * imgq) / 100.0;   /* output == launcher res now, slider only */
    /* The in-game slider moves in 10% steps; an off-step value (0.6667) may be why the game
     * resets it to 1. */
    int step = (int)(rate * 10.0 + 0.5);
    if (step < 5) step = 5;
    if (step > 15) step = 15;
    char v[16];
    snprintf(v, sizeof v, "%d.%d", step / 10, step % 10);
    set_dmc5_key(path, "ImageQualityRate", v);
    w64_log("[android] ImageQualityRate=%s (internal height %d)", v, sw);
}

/* Display keys follow the launcher on every start; the game rewrites them on its own. */
static void enforce_dmc5_display(const char *path, int res_idx, const char *gfx_env)
{
    const char *q = gfx_env ? strstr(gfx_env, "winmode=") : NULL;
    int window = q && atoi(q + 8) == 0;
    /* Android has one surface, so Fullscreen and Borderless both map to "FullScreen". */
    set_dmc5_key(path, "WindowMode", window ? "Normal" : "Borderless");
    set_dmc5_key(path, "FullScreenMode", window ? "false" : "False");
    if (res_idx >= 0) {
        char v[16];
        snprintf(v, sizeof v, "%d", res_idx);
        set_dmc5_key(path, "FullScreenDisplayMode", v);
    }
}

#define PICK(t, i) t[(i) < 0 ? 0 : (i) >= (int)(sizeof t / sizeof *t) ? (int)(sizeof t / sizeof *t) - 1 : (i)]

/* Seed dmc5config.ini into <userdir>/game_overlay/ on first run or whenever the user
 * switches Resolution, Graphics Preset, or FPS cap in the launcher (original PC folder stays RO).
 * Uses exact RE Engine DX11 INI keys & inverted boolean indices (0 = On, 1 = Off) verified on device. */
static void seed_dmc5_config(const char *userdir, int sw, int sh, int fps_cap, const char *preset)
{
    char dir[1400], p[1500], mp[1500];
    snprintf(dir, sizeof dir, "%s/game_overlay", userdir);
    mkdirs(dir);
    snprintf(p, sizeof p, "%s/dmc5config.ini", dir);
    snprintf(mp, sizeof mp, "%s/.cfg_dmc5_v14", userdir);
    long pages = sysconf(_SC_PHYS_PAGES), ps = sysconf(_SC_PAGESIZE);
    uint64_t ram = (pages > 0 && ps > 0) ? (uint64_t)pages * (uint64_t)ps : (8ull << 30);
    int low_ram = (ram <= (9ull << 30));
    int is_low = (preset && strcmp(preset, "low") == 0);
    int is_high = (preset && strcmp(preset, "high") == 0);
    const char *il_env = getenv("HP_DMC5_INTERLACED");
    /* Use RE Engine native temporal Interlaced rendering by default on Low, and on <=8 GB / 30 FPS
     * mobile thermal profiles at Balanced/900p+ (cuts G-buffer & deferred lighting ~42% while TAA
     * reconstructs a crisp frame; >=12 GB flagships like Odin 3 stay full Progressive). */
    int auto_il = is_low || (low_ram && (fps_cap == 30 || sw >= 1600));
    int rmethod = (il_env && *il_env) ? (atoi(il_env) != 0 ? 1 : 0) : (auto_il ? 1 : 0);
    const char *fsr_env = getenv("HP_DMC5_FSR");
    const char *gfx_env = getenv("HP_DMC5_GFX");
    int fsr_ovr = (fsr_env && *fsr_env) ? atoi(fsr_env) : -1;
    char want_sig[512], have_sig[512] = "";
    snprintf(want_sig, sizeof want_sig, "%s:%d:%dx%d:r%d:m%d:f%d:%s\n",
             preset ? preset : "balanced", fps_cap, sw, sh, low_ram, rmethod, fsr_ovr, gfx_env ? gfx_env : "");
    FILE *mf = fopen(mp, "rb");
    if (mf) {
        size_t n = fread(have_sig, 1, sizeof have_sig - 1, mf);
        have_sig[n] = 0;
        fclose(mf);
    }
    int res_idx = -1;
    for (int i = 0, mw = 0, mh = 0; w64_user32_mode(i, &mw, &mh); i++) {
        if (mw == sw && mh == sh) { res_idx = i; break; }
    }
    if (res_idx < 0)
        w64_log("[android] WARN %dx%d not in mode list, PCResolution left alone", sw, sh);
    { const char *e = getenv("W64_PCRES"); if (e && *e) res_idx = atoi(e); }

    /* Default: Balanced.
     * - >=12 GB flagships (e.g. Odin 3 / Adreno 830): full Progressive, 3 GB tex, 8x AF, High mesh/shadows,
     *   HBAO+, Mid Volumetrics, SSR, SSSS, Contact Shadows, FXAA+TAA, FSR Ultra Quality.
     * - <=8 GB devices (e.g. Tab S8 Ultra / Adreno 730): mobile thermal Balanced — High 1 GB tex, 8x AF,
     *   Mid mesh, 512px Shadows + Shadow Cache, SSAO, Low Volumetrics, Bloom, TAA, Lens Distortion off
     *   (sharper + faster), Interlaced + resolution-scaled FSR (UQ @ <=720p, Quality @ 900p, Balanced @ 1080p+)
     *   for sustained locked 30 fps even at 900p/1080p under Snapdragon 8 Gen 1 thermal equilibrium. */
    int tex = 5, samp = 4, mesh = 2, aa = 3, shd = 3, ao = 2, flare = 0;
    int vol = 1, refl = 0, ssss = 0, dof = 1, lens = 2, cshd = 0, part = 0, fsr = 1;
    if (is_low) {
        /* Crisp 0.5-1 GB textures + 2x AF + Shadow Cache + FSR for maximum headroom. */
        tex = low_ram ? 2 : 3; samp = 2; mesh = 1; aa = 1; shd = 1; ao = 0; flare = 1;
        vol = 0; refl = 1; ssss = 1; dof = 1; lens = 0; cshd = 1; part = 1;
        fsr = (low_ram && sw >= 1920) ? 3 : 2;
    } else if (is_high) {
        /* High PC fidelity: 4 GB textures (2 GB on <=8 GB RAM), 16x AF, HBAO+, SSR, Volumetrics. */
        tex = low_ram ? 4 : 6; samp = 5; mesh = low_ram ? 2 : 3; aa = 3;
        shd = low_ram ? 2 : 4; ao = 2; flare = 0; vol = low_ram ? 1 : 2;
        refl = 0; ssss = 0; dof = 0; lens = 2; cshd = 0; part = 0;
        fsr = (low_ram && sw >= 1920) ? 1 : 0;
    } else if (low_ram) {
        tex = 3; samp = 4; mesh = 1; aa = 2; shd = 1; ao = 1; flare = 1;
        vol = 0; refl = 1; ssss = 1; dof = 1; lens = 0; cshd = 1; part = 1;
        fsr = (sw >= 1920) ? 3 : (sw >= 1500) ? 2 : 1;
    }
    if (fsr_ovr >= 0 && fsr_ovr <= 4) fsr = fsr_ovr;
    /* RE Engine's Interlaced checkerboard renderer requires TAA (aa >= 2) to reconstruct cleanly. */
    if (rmethod && aa < 2) aa = 2;
    /* Always use PCFrame_Rate=2 (Variable) in DMC5 so the precision monotonic pacer in
     * hp_native_present() is the single source of truth for 30/60 FPS pacing (avoids double-limiting
     * with DMC5's FIXING30 sleeper and prevents 150-300 fps menu thermal spikes on 120 Hz MAILBOX). */
    int fr = 2;
    int imgq = 5, mblur = 1, bloom = 0, shdcache = 0, grain = 1, vsync = 1, winmode = 2;
    if (gfx_env && *gfx_env) {
        char buf[512]; snprintf(buf, sizeof buf, "%s", gfx_env);
        struct { const char *k; int *v; } ov[] = {
            {"tex",&tex},{"samp",&samp},{"mesh",&mesh},{"aa",&aa},{"shd",&shd},{"ao",&ao},
            {"flare",&flare},{"vol",&vol},{"refl",&refl},{"ssss",&ssss},{"dof",&dof},{"lens",&lens},
            {"cshd",&cshd},{"part",&part},{"fsr",&fsr},{"rmethod",&rmethod},{"imgq",&imgq},
            {"mblur",&mblur},{"bloom",&bloom},{"shdcache",&shdcache},{"grain",&grain},
            {"winmode",&winmode},{0,0}};
        for (char *tok = strtok(buf, ","); tok; tok = strtok(0, ",")) {
            char *eq = strchr(tok, '='); if (!eq) continue; *eq = 0;
            for (int i = 0; ov[i].k; i++) if (!strcmp(tok, ov[i].k)) *ov[i].v = atoi(eq + 1);
        }
        if (rmethod && aa < 2) aa = 2;
    }
    const char *win_name = winmode == 0 ? "Window" : winmode == 1 ? "Fullscreen" : "Borderless";
    FILE *f = fopen(p, "wb");
    if (!f) return;
    fprintf(f,
        "[Render]\r\n"
        "Capability=DirectX11\r\n"
        "TargetPlatform=DirectX11\r\n"
        "MainMenu=True\r\n"
        "LastCrashReport=\r\n"
        "[RenderConfig]\r\n"
        "RenderConfigEnable=True\r\n"
        "NormalWindowResolution=%d,%d\r\n"
        "FullScreenMode=%s\r\n"
        "WindowMode=%s\r\n"
        "VSync=False\r\n"
        "FramerateSetting=%s\r\n"
        "PCDXver=DirectX11\r\n"
        "PCColorSpace=0\r\n"
        "PCWindowMode=%d\r\n"
        "PCResolution=%d\r\n"
        "PCRefreshRate=0\r\n"
        "PCFrame_Rate=%d\r\n"
        "PCVSync=%d\r\n"
        "PCRenderingMethod=%d\r\n"
        "PCImage_Quality=%d\r\n"
        "PCTextureQuality=%d\r\n"
        "PCSamplerQuality=%d\r\n"
        "PCMeshQuality=%d\r\n"
        "PCAntiAliasing=%d\r\n"
        "PCMotionBlurEnable=%d\r\n"
        "PCShadowQuality=%d\r\n"
        "PCShadowCacheEnable=%d\r\n"
        "PCAOSetting=%d\r\n"
        "PCBloomEnable=%d\r\n"
        "PCLensFlareEnable=%d\r\n"
        "PCVolumeLight=%d\r\n"
        "PCReflection=%d\r\n"
        "PCSSSS=%d\r\n"
        "PCDOF=%d\r\n"
        "PCLensDistortion=%d\r\n"
        "PCFilmGrainNoise=%d\r\n"
        "PCContactShadow=%d\r\n"
        "PCParticleLight=%d\r\n"
        "PCGIReflection=0\r\n"
        "PCRaytracingReflection=0\r\n"
        "PCFidelityFXResolution=%d\r\n"
        "PCRaytracingAO=0\r\n"
        "[Display]\r\n"
        "HDRmode=0\r\n",
        sw, sh, winmode == 1 ? "True" : "False", win_name, "VARIABLE",
        winmode, res_idx < 0 ? 0 : res_idx, fr, vsync, rmethod, imgq, tex, samp, mesh, aa, mblur, shd, shdcache, ao, bloom, flare, vol, refl, ssss, dof, lens, grain, cshd, part, fsr);
    fclose(f);

    /* The game reads these legacy keys, not the PC* ones above. */
    static const char *const sh_q[] = {"LOWEST", "LOW", "STANDARD", "HIGH", "HIGHEST", "HIGHEST"};
    static const char *const mesh_q[] = {"LOW", "STANDARD", "HIGH", "HIGHEST"};
    static const char *const tex_q[] = {"LOWEST", "LOW", "LOW", "STANDARD", "HIGH", "HIGHEST", "HIGHEST"};
    static const char *const samp_q[] = {"Bilinear", "Trilinear", "Anisotropic2", "Anisotropic4", "Anisotropic8", "Anisotropic16"};
    static const char *const aa_q[] = {"NONE", "FXAA", "TAA", "FXAA_TAA"};
    static const char *const ao_q[] = {"NONE", "LOW", "HIGH"};
#define ON(x) ((x) == 0 ? "true" : "false")          /* menu booleans: 0 = On */
    const struct { const char *k, *v; } legacy[] = {
        {"RenderingMethod", rmethod ? "Interlaced" : "Normal"},
        {"AntiAliasing", PICK(aa_q, aa)},
        {"MotionBlurEnable", ON(mblur)},
        {"DepthOfFiledEnable", ON(dof)},
        {"ShadowQuality", PICK(sh_q, shd)},
        {"ContactShadowSetting", cshd == 0 ? "ON" : "OFF"},
        {"DynamicShadowEnable", "true"},
        {"ShadowCacheEnable", ON(shdcache)},
        {"TransparentBufferQuality", is_high ? "HIGH" : "STANDARD"},
        {"MeshQuality", PICK(mesh_q, mesh)},
        {"TextureQuality", PICK(tex_q, tex)},
        {"StreamingTextureLoadLevelBias", tex <= 2 ? "1" : "0"},
        {"SamplerQuality", PICK(samp_q, samp)},
        {"AOSetting", PICK(ao_q, ao)},
        {"SSRSetting", refl == 0 ? "CUSTOM" : "OFF"},
        {"SSSSSetting", ssss == 0 ? "CUSTOM" : "OFF"},
        {"BloomEnable", ON(bloom)},
        {"LensFlareEnable", ON(flare)},
        {"ChromaticAberration", lens ? "true" : "false"},
        {"ColorSpace", "SRGB"},
        {"OptionRenderReset", "false"},
        {"FovHackEnable", "false"},
        {"Fov", "40"},
        {"EffectVolume", "1"},
    };
#undef ON
    for (size_t i = 0; i < sizeof legacy / sizeof *legacy; i++)
        set_dmc5_key(p, legacy[i].k, legacy[i].v);
    set_dmc5_image_rate(p, sh, gfx_env);
    enforce_dmc5_display(p, res_idx, gfx_env);
    mf = fopen(mp, "wb");
    if (mf) { fputs(want_sig, mf); fclose(mf); }
    w64_log("[android] wrote dmc5config.ini (DX11 Borderless %dx%d, preset=%s, %d fps, rmethod=%d, fsr=%d, tex=%d, low_ram=%d)",
            sw, sh, preset ? preset : "balanced", fps_cap, rmethod, fsr, tex, low_ram);
}

static int cmp_str_asc(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void archive_prev_log(const char *userdir, const char *logp)
{
    struct stat st;
    if (stat(logp, &st) != 0 || st.st_size <= 0) return;
    char ldir[1200];
    snprintf(ldir, sizeof ldir, "%s/logs", userdir);
    mkdir(ldir, 0777);
    struct tm tm;
    time_t mt = st.st_mtime ? st.st_mtime : time(NULL);
    localtime_r(&mt, &tm);
    char dst[1280];
    snprintf(dst, sizeof dst, "%s/runtime_%04d%02d%02d_%02d%02d%02d.log",
             ldir, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
    if (rename(logp, dst) != 0) unlink(logp);

    /* Keep the 10 most recent archived session logs */
    DIR *d = opendir(ldir);
    if (!d) return;
    char *names[128];
    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < 128) {
        if (!strncmp(de->d_name, "runtime_", 8) && strstr(de->d_name, ".log"))
            names[n++] = strdup(de->d_name);
    }
    closedir(d);
    if (n > 10) {
        qsort(names, (size_t)n, sizeof names[0], cmp_str_asc);
        for (int i = 0; i < n - 10; i++) {
            char oldp[1344];
            snprintf(oldp, sizeof oldp, "%s/%s", ldir, names[i]);
            unlink(oldp);
        }
    }
    for (int i = 0; i < n; i++) free(names[i]);
}

__attribute__((visibility("default"))) int SDL_main(int argc, char *argv[])
{
    env_from_property();
    snprintf(w64_gamedir, sizeof w64_gamedir, "%s", argc > 1 ? argv[1] : "/sdcard/DMC5");
    snprintf(w64_userdir, sizeof w64_userdir, "%s", argc > 2 ? argv[2] : "/sdcard/Android/data/com.shakahuang.dmc5recomp/files/user");
    mkdir(w64_userdir, 0777);
    setenv("DXVK_STATE_CACHE_PATH", w64_userdir, 0);
    setenv("DXVK_LOG_PATH", w64_userdir, 0);
    {
        const char *mcache_env = getenv("DMC5_MESA_CACHE_DIR");
        char mcache[1200];
        if (mcache_env && *mcache_env)
            snprintf(mcache, sizeof mcache, "%s", mcache_env);
        else
            snprintf(mcache, sizeof mcache, "%s/mesa_cache", w64_userdir);
        mkdirs(mcache);
        setenv("MESA_SHADER_CACHE_DIR", mcache, 0);
        setenv("XDG_CACHE_HOME", mcache, 0);
    }
    /* TBDR Safe Mode (default OFF on RE Engine 2019 for max FPS; toggle ON in Launcher for strict barriers). */
    const char *tbdr_safe_env = getenv("HP_TBDR_SAFE");
    int tbdr_safe = (tbdr_safe_env && *tbdr_safe_env) ? (atoi(tbdr_safe_env) != 0) : 0;
    if (tbdr_safe) {
        setenv("HP_DXVK_TBDR_OPT", "0", 1);
        setenv("HP_DXVK_RP_OPT", "0", 1);
        setenv("HP_DXVK_NO_ROBUST", "0", 1);
    } else {
        setenv("HP_DXVK_TBDR_OPT", "1", 0);
        setenv("HP_DXVK_RP_OPT", "2", 0);
    }
    const char *fq_env = getenv("HP_MAX_FRAME_LATENCY");
    int frame_q = (fq_env && *fq_env) ? atoi(fq_env) : 1;
    if (frame_q < 1) frame_q = 1;
    if (frame_q > 3) frame_q = 3;
    /* Avoid unnecessary mid-frame render-pass splits on tile-based mobile GPUs (Adreno/Mali). */
    setenv("HP_DXVK_IMPLICIT_FLUSH", "0", 0);
    {
        char errp[1200];
        snprintf(errp, sizeof errp, "%s/stderr.log", w64_userdir);
        if (freopen(errp, "w", stderr)) setvbuf(stderr, NULL, _IOLBF, 0);
    }
    {
        static uint8_t altstack[1 << 16];
        stack_t ss = { .ss_sp = altstack, .ss_size = sizeof altstack };
        sigaltstack(&ss, NULL);
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = on_fault;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigaction(SIGSEGV, &sa, NULL);
        sigaction(SIGBUS, &sa, NULL);
        sigaction(SIGILL, &sa, NULL);
        sigaction(SIGFPE, &sa, NULL);
        sigaction(SIGABRT, &sa, NULL);
    }
    char logp[1200];
    snprintf(logp, sizeof logp, "%s/runtime.log", w64_userdir);
    archive_prev_log(w64_userdir, logp);
    unlink(logp);
    setenv("W64_LOGFILE", logp, 0);
    if (getenv("W64_TRACE")) w64_trace = atoi(getenv("W64_TRACE"));
    { extern int g_eh_trace; if (getenv("W64_EH_TRACE")) g_eh_trace = 1; }
    if (chdir(w64_gamedir)) {}

    /* Load selected Vulkan driver (Auto Adreno-6xx Turnip / System / Custom user .zip/.so) BEFORE DXVK init. */
    const char *vk_tmp = getenv("DMC5_VK_TEMP_DIR");
    dmc5LoadCustomVulkanDriver(vk_tmp ? vk_tmp : w64_userdir);

    /* Dynamically load selected DXVK backend (1.9.2 or 2.6.9-gplall) with automatic fallback. */
    /* Opt-in shader dump: only when <gamedir>/shader_dump exists. Used to port MaliBridge's
     * DMC5 flicker rewrite to DXVK 1.9.2 / 2.6.9. Delete the folder to turn it off. */
    char dump_dir[1100];
    snprintf(dump_dir, sizeof dump_dir, "%s/shader_dump", w64_gamedir);
    struct stat dump_st;
    if (!stat(dump_dir, &dump_st) && S_ISDIR(dump_st.st_mode)) {
        setenv("DXVK_SHADER_DUMP_PATH", dump_dir, 1);
        w64_log("[android] dumping DXVK shaders to %s", dump_dir);
    }
    const char *dxvk_req = getenv("DMC5_DXVK_BACKEND");
    if (hp_dxvk_load_backend(dxvk_req, w64_userdir, dmc5GetVulkanInstanceProcAddr()) != 0) {
        w64_log("[android] FATAL: failed to load any DXVK backend");
        return 1;
    }
    int is_dxvk_269 = (strstr(hp_dxvk_backend_name(), "2.6") != NULL);
    if (is_dxvk_269) {
        /* Isolate DXVK 2.6.9 state/pipeline cache so switching back and forth with 1.9.2 never thrashes caches. */
        char c269[1200];
        snprintf(c269, sizeof c269, "%s/dxvk269_cache", w64_userdir);
        mkdirs(c269);
        setenv("DXVK_STATE_CACHE_PATH", c269, 1);
    }
    /* Async shader / pipeline compilation mode:
     *   gpl_async (default) = GPL + Async (best stutter elimination on Vulkan 1.3 + GPL drivers)
     *   async               = Pure Async (GPL disabled; useful on drivers where GPL hitches)
     *   off                 = Synchronous (zero pop-in, relies on shader/pipeline cache) */
    extern const char *dmc5GetDetectedGpu(void);
    const char *gpu_name = dmc5GetDetectedGpu();
    int is_mali = gpu_name && (strstr(gpu_name, "Mali") || strstr(gpu_name, "Immortalis"));
    const char *async_mode = getenv("DMC5_DXVK_ASYNC");
    if (!async_mode || !*async_mode) async_mode = "auto";
    int async_on = 0, gpl_on = 0;
    if (strcmp(async_mode, "async") == 0) async_on = 1;
    else if (!is_mali && strcmp(async_mode, "off") != 0) { async_on = 1; gpl_on = 1; }
    setenv("DXVK_ASYNC", async_on ? "1" : "0", 1);
    setenv("DXVK_GPLASYNCCACHE", (async_on && gpl_on) ? "1" : "0", 1);
    const char *sh_env = getenv("HP_DXVK_ASYNC_THREADS");
    int compiler_threads = (sh_env && *sh_env) ? atoi(sh_env) : 2;
    if (compiler_threads < 1) compiler_threads = 1;
    if (compiler_threads > 6) compiler_threads = 6;

    if (!getenv("DXVK_CONFIG_FILE")) {
        char confp[1200];
        snprintf(confp, sizeof confp, "%s/dxvk.conf", w64_userdir);
        FILE *cf = fopen(confp, "w");
        if (cf) {
            fprintf(cf,
                "d3d11.disableMsaa = True\n"
                "d3d11.relaxedBarriers = %s\n"
                "d3d11.floatControls = False\n"
                "dxgi.maxFrameLatency = %d\n",
                tbdr_safe ? "False" : "True",
                frame_q);
            if (is_dxvk_269) {
                fprintf(cf,
                    "dxvk.enableGraphicsPipelineLibrary = %s\n"
                    "dxvk.enableAsync = %s\n"
                    "dxvk.gplAsyncCache = %s\n"
                    "dxvk.numCompilerThreads = %d\n"
                    "dxvk.minSwapchainLatency = %d\n",
                    gpl_on ? "Auto" : "False",
                    async_on ? "True" : "False",
                    (async_on && gpl_on) ? "True" : "False",
                    compiler_threads,
                    frame_q);
            }
            fclose(cf);
            setenv("DXVK_CONFIG_FILE", confp, 0);
        }
    }

    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) { w64_log("[android] SDL_Init: %s", SDL_GetError()); return 1; }
    g_win = SDL_CreateWindow("Devil May Cry 5", 0, 0, SDL_WINDOW_FULLSCREEN);
    if (!g_win) { w64_log("[android] SDL_CreateWindow: %s", SDL_GetError()); return 1; }
    int panel_w, panel_h;
    SDL_GetWindowSizeInPixels(g_win, &panel_w, &panel_h);
    int iw = panel_w, ih = panel_h;
    const char *rs = getenv("W64_RENDER_SIZE");
    if (rs) sscanf(rs, "%dx%d", &iw, &ih);
    if (iw < ih) { int t = iw; iw = ih; ih = t; }
       /* swapchain follows launcher; no fixed 1564x720 lock */
    g_sw = iw; g_sh = ih;
    w64_log("[diag] W64_RENDER_SIZE=%s internal=%dx%d swapchain=%dx%d panel=%dx%d",
            rs ? rs : "(null)", iw, ih, iw, ih, panel_w, panel_h);
    const char *fps_env = getenv("W64_FPS_CAP");
    int parsed_fps = (fps_env && *fps_env) ? atoi(fps_env) : 60;
    int fps_cap = (parsed_fps == 30 || parsed_fps == 48 || parsed_fps == 60) ? parsed_fps : 60;
    const char *preset = getenv("W64_GFX_PRESET");
    if (!preset || !*preset) preset = "balanced";
    w64_user32_set_screen(g_sw, g_sh);
    hp_wsi_set_screen((uint32_t)g_sw, (uint32_t)g_sh);
    /* Report 48 Hz to DXGI/User32 when 48 FPS cap is selected so RE Engine's internal
     * QPC frame scheduler does not snap 20.83 ms frames down to 30.0 fps on a 60 Hz grid. */
    int disp_hz = (fps_cap == 48) ? 48 : 60;
    w64_user32_set_hz(disp_hz);
    hp_wsi_set_hz((uint32_t)disp_hz);
    char scr[32];
    snprintf(scr, sizeof scr, "%dx%d", g_sw, g_sh);
    setenv("W64_SCREEN", scr, 1);
    seed_dmc5_config(w64_userdir, iw, ih, fps_cap, preset);

    /* Load initial rumble mode and mouse sensitivity from launcher env vars. */
    {
        const char *rm = getenv("DMC5_RUMBLE_MODE");
        if (rm && *rm) {
            int m = atoi(rm);
            if (m >= 0 && m <= 3) __atomic_store_n(&g_rumble_mode, m, __ATOMIC_RELAXED);
        }
        const char *ms = getenv("DMC5_MOUSE_SENS");
        if (ms && *ms) {
            float s = (float)atof(ms);
            if (s >= 0.2f && s <= 4.0f) g_mouse_sens = s;
        }
    }

    /* Self-describing startup diagnostic header (also persisted for 1-Tap Copy Log). */
    w64_log("[diag] GPU: %s | DXVK: %s | Async: %s | VRAM: %s | Rumble: %d",
            dmc5GetDetectedGpu(), hp_dxvk_backend_name(), async_mode,
            getenv("W64_VRAM_MB") && *getenv("W64_VRAM_MB") ? getenv("W64_VRAM_MB") : "auto",
            __atomic_load_n(&g_rumble_mode, __ATOMIC_RELAXED));
    w64_log("[diag] %s", dmc5GetVulkanDriverSummary());
    w64_log("[diag] Render: %dx%d | Preset: %s | FPS cap: %d | FrameQ: %d | TbdrSafe: %s | CPU: %s | Shaders: %s | Interlaced: %s | Telemetry: %s | GpuProf: %s | HUD: %s | Turbo: %s | JIT: dmc5jit-v4",
            g_sw, g_sh, preset, fps_cap, frame_q, tbdr_safe ? "on" : "off",
            getenv("W64_NCPU") && *getenv("W64_NCPU") ? getenv("W64_NCPU") : "auto",
            getenv("HP_DXVK_ASYNC_THREADS") && *getenv("HP_DXVK_ASYNC_THREADS") ? getenv("HP_DXVK_ASYNC_THREADS") : "2",
            (getenv("HP_DMC5_INTERLACED") && *getenv("HP_DMC5_INTERLACED")) ? (atoi(getenv("HP_DMC5_INTERLACED")) ? "on" : "off") : "auto",
            (getenv("W64_PROF") && atoi(getenv("W64_PROF")) != 0) ? "on" : "off",
            (getenv("HP_GPU_PROF") && atoi(getenv("HP_GPU_PROF")) != 0) ? "on" : "off",
            (getenv("DXVK_HUD") && *getenv("DXVK_HUD")) ? getenv("DXVK_HUD") : "off",
            (getenv("DMC5_ADRENO_TURBO") && atoi(getenv("DMC5_ADRENO_TURBO")) != 0) ? "on" : "off");
    w64_log("[diag] Game: %s | User: %s | Saves: %s", w64_gamedir, w64_userdir,
            getenv("W64_SAVEDIR") ? getenv("W64_SAVEDIR") : "(default)");
    {
        char diagp[1200];
        snprintf(diagp, sizeof diagp, "%s/last_diag.txt", w64_userdir);
        FILE *df = fopen(diagp, "w");
        if (df) {
            fprintf(df, "GPU: %s\n%s\nRender: %dx%d | Preset: %s | FPS: %d | JIT: dmc5jit-v4\n",
                    dmc5GetDetectedGpu(), dmc5GetVulkanDriverSummary(), g_sw, g_sh, preset, fps_cap);
            fclose(df);
        }
    }
    attach_surface();
    SDL_AddEventWatch(app_lifecycle_watch, NULL);
    pad_publish();

    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 64u << 20);
    pthread_t th;
    if (pthread_create(&th, &at, game_thread, NULL)) { w64_log("[android] pthread_create failed"); return 1; }

    for (;;) {
        SDL_Event e;
        if (!SDL_WaitEvent(&e)) break;
        int pad_dirty = 0;
        do {
            switch (e.type) {
            case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP:
                key(&e.key);
                break;
            case SDL_EVENT_GAMEPAD_ADDED: case SDL_EVENT_GAMEPAD_REMOVED: case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP: case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                if (gamepad_event_update(&e)) pad_dirty = 1;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (e.motion.which != SDL_TOUCH_MOUSEID) {
                    float s = g_mouse_sens;
                    float sx = e.motion.xrel * s, sy = e.motion.yrel * s;
                    int dx = (int)(sx + (sx >= 0 ? 0.5f : -0.5f));
                    int dy = (int)(sy + (sy >= 0 ? 0.5f : -0.5f));
                    if (dx || dy) w64_user32_mouse_delta(dx, dy);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP:
                if (e.button.which != SDL_TOUCH_MOUSEID) {
                    int b = (e.button.button == SDL_BUTTON_LEFT) ? 1 : (e.button.button == SDL_BUTTON_RIGHT) ? 2 :
                            (e.button.button == SDL_BUTTON_MIDDLE) ? 3 : (e.button.button == SDL_BUTTON_X1) ? 4 :
                            (e.button.button == SDL_BUTTON_X2) ? 5 : 0;
                    if (b) w64_user32_mouse_btn(b, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? 1 : 0);
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (e.wheel.which != SDL_TOUCH_MOUSEID && e.wheel.y != 0.0f)
                    w64_user32_mouse_wheel((int)(e.wheel.y * 120.0f));
                break;
            case SDL_EVENT_WINDOW_RESTORED:
            case SDL_EVENT_WINDOW_SHOWN:
            case SDL_EVENT_WINDOW_EXPOSED:
                if (!hp_wsi_has_window()) {
                    attach_surface();
                    if (hp_wsi_has_window()) {
                        hp_wsi_pause(0, 0);
                        w64_user32_post_input(WM_ACTIVATEAPP, 1, 0);
                    }
                }
                break;
            case SDL_EVENT_TERMINATING:
            case SDL_EVENT_QUIT:
                w64_shutdown(0);
                break;
            default:
                break;
            }
        } while (SDL_PollEvent(&e));
        if (pad_dirty) pad_publish();
        {
            static uint64_t s_last_trim_ms = 0;
            uint64_t now = mono_ms();
            if (s_last_trim_ms == 0) s_last_trim_ms = now;
            else if (now - s_last_trim_ms >= 300000ull) {
                s_last_trim_ms = now;
                heap_trim();
            }
        }
    }
    return 0;
}
