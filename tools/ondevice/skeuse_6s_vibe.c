/* Skeuse - iOS 6.1.4 on iPhone 6s (N71AP).
 * Bridges mediaserverd's CMSessionMgrVibrateForSystemSoundWithDurationAndPattern /
 * CMSessionMgrVibratorStop to the iPhone 6s Taptic Engine (audio-actuator /
 * AppleEmbeddedAudioDevice CS35L19/CS35L21 over IOAudio2DeviceUserClient).
 *
 * Loaded only into mediaserverd via DYLD_INSERT_LIBRARIES. Completely inert
 * when audio-actuator is not present (e.g. iPhone SE) or when
 * /private/var/tmp/skeuse_no_vibe exists.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <pthread.h>
#include <math.h>
#include <CoreFoundation/CoreFoundation.h>

/* ---- IOKit minimal types & dynamically resolved entry points ---- */
typedef uint32_t mach_port_t, io_object_t, io_iterator_t, io_registry_entry_t, io_service_t, io_connect_t;
typedef int kern_return_t;
extern mach_port_t mach_task_self_;
extern const char *getprogname(void);

static io_registry_entry_t (*p_IORegistryGetRootEntry)(mach_port_t);
static kern_return_t (*p_IORegistryEntryGetChildIterator)(io_registry_entry_t, const char *, io_iterator_t *);
static io_object_t (*p_IOIteratorNext)(io_iterator_t);
static kern_return_t (*p_IOObjectRelease)(io_object_t);
static kern_return_t (*p_IORegistryEntryGetName)(io_registry_entry_t, char[128]);
static kern_return_t (*p_IOObjectGetClass)(io_object_t, char[128]);
static kern_return_t (*p_IOServiceOpen)(io_service_t, mach_port_t, uint32_t, io_connect_t *);
static kern_return_t (*p_IOServiceClose)(io_connect_t);
static kern_return_t (*p_IOConnectMapMemory)(io_connect_t, uint32_t, mach_port_t, uint32_t *, uint32_t *, uint32_t);
static kern_return_t (*p_IOConnectCallScalarMethod)(io_connect_t, uint32_t, const uint64_t *, uint32_t, uint64_t *, uint32_t *);

/* Originals imported from CoreMedia */
extern int CMSessionMgrVibrateForSystemSoundWithDurationAndPattern(uint32_t soundID, float duration, CFTypeRef pattern);
extern int CMSessionMgrVibratorStop(void);

#define DYLD_INTERPOSE(_replacement, _replacee) \
    __attribute__((used)) static struct { const void *replacement; const void *replacee; } \
    _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = { \
        (const void *)(unsigned long)&_replacement, \
        (const void *)(unsigned long)&_replacee \
    };

#define VIBE_OFF_FILE "/private/var/tmp/skeuse_no_vibe"
#define VIBE_LOG_FILE "/var/tmp/skeuse_vibe.log"
#define MAX_SEGS 32

typedef struct {
    int on;
    int ms;
} VibeSeg;

typedef struct {
    int active;
    uint32_t gen;
    float intensity;
    int nsegs;
    VibeSeg segs[MAX_SEGS];
} VibeJob;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_cv = PTHREAD_COND_INITIALIZER;
static uint32_t g_gen = 0;
static int g_has_job = 0;
static int g_worker_started = 0;
static VibeJob g_job;

static io_connect_t g_conn = 0;
static int16_t *g_pcm = NULL;
static uint32_t g_pcm_bytes = 0;
static uint32_t g_pcm_frames = 0;
static int g_act_probed = 0;
static int g_act_available = 0;

static void vlog(const char *fmt, ...) {
    if (access("/private/var/tmp/skeuse_vibe_debug", F_OK) != 0) return;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
    int fd = open(VIBE_LOG_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        (void)write(fd, buf, (size_t)n);
        close(fd);
    }
}

static io_object_t find_actuator(io_registry_entry_t e, int in_act) {
    io_iterator_t it = 0;
    if (p_IORegistryEntryGetChildIterator(e, "IOService", &it) != 0 || !it) return 0;
    io_object_t o, found = 0;
    while ((o = p_IOIteratorNext(it))) {
        char name[128] = {0}, cls[128] = {0};
        p_IORegistryEntryGetName(o, name);
        p_IOObjectGetClass(o, cls);
        int act = in_act || strcmp(name, "audio-actuator") == 0;
        if (act && strcmp(cls, "AppleEmbeddedAudioDevice") == 0) {
            found = o;
            break;
        }
        found = find_actuator(o, act);
        p_IOObjectRelease(o);
        if (found) break;
    }
    p_IOObjectRelease(it);
    return found;
}

static int ensure_iokit(void) {
    if (p_IORegistryGetRootEntry) return 1;
    void *hIO = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_NOW);
    if (!hIO) return 0;
    p_IORegistryGetRootEntry = dlsym(hIO, "IORegistryGetRootEntry");
    p_IORegistryEntryGetChildIterator = dlsym(hIO, "IORegistryEntryGetChildIterator");
    p_IOIteratorNext = dlsym(hIO, "IOIteratorNext");
    p_IOObjectRelease = dlsym(hIO, "IOObjectRelease");
    p_IORegistryEntryGetName = dlsym(hIO, "IORegistryEntryGetName");
    p_IOObjectGetClass = dlsym(hIO, "IOObjectGetClass");
    p_IOServiceOpen = dlsym(hIO, "IOServiceOpen");
    p_IOServiceClose = dlsym(hIO, "IOServiceClose");
    p_IOConnectMapMemory = dlsym(hIO, "IOConnectMapMemory");
    p_IOConnectCallScalarMethod = dlsym(hIO, "IOConnectCallScalarMethod");
    return p_IORegistryGetRootEntry && p_IORegistryEntryGetChildIterator &&
           p_IOIteratorNext && p_IOObjectRelease && p_IORegistryEntryGetName &&
           p_IOObjectGetClass && p_IOServiceOpen && p_IOServiceClose &&
           p_IOConnectMapMemory && p_IOConnectCallScalarMethod;
}

static int ensure_actuator_open(void) {
    if (g_conn && g_pcm && g_pcm_frames > 0) return 1;
    if (g_act_probed && !g_act_available) return 0;
    if (!ensure_iokit()) return 0;

    g_act_probed = 1;
    io_registry_entry_t root = p_IORegistryGetRootEntry(0);
    if (!root) return 0;
    io_object_t act = find_actuator(root, 0);
    p_IOObjectRelease(root);
    if (!act) {
        g_act_available = 0;
        vlog("[vibe] no audio-actuator found\n");
        return 0;
    }

    io_connect_t conn = 0;
    kern_return_t kr = p_IOServiceOpen(act, mach_task_self_, 0, &conn);
    p_IOObjectRelease(act);
    if (kr != 0 || !conn) {
        vlog("[vibe] IOServiceOpen failed kr=0x%08x\n", kr);
        return 0;
    }

    uint32_t addr = 0, sz = 0;
    kr = p_IOConnectMapMemory(conn, 0x100000c8, mach_task_self_, &addr, &sz, 1);
    if (kr != 0 || !addr || sz < 512) {
        vlog("[vibe] MapMemory out200 failed kr=0x%08x sz=%u\n", kr, sz);
        p_IOServiceClose(conn);
        return 0;
    }

    g_conn = conn;
    g_pcm = (int16_t *)(uintptr_t)addr;
    g_pcm_bytes = sz;
    g_pcm_frames = sz / 2;
    g_act_available = 1;
    vlog("[vibe] opened actuator conn=0x%x pcm=%p frames=%u\n", g_conn, g_pcm, g_pcm_frames);
    return 1;
}

static void set_ctrl(uint64_t cid, uint64_t val) {
    uint64_t in[2] = { cid, val }, out = 0;
    uint32_t outc = 1;
    (void)p_IOConnectCallScalarMethod(g_conn, 2, in, 2, &out, &outc);
}

static int sleep_interruptible(uint32_t gen, int ms) {
    int remain = ms;
    while (remain > 0) {
        int step = remain > 10 ? 10 : remain;
        usleep((useconds_t)(step * 1000));
        remain -= step;
        pthread_mutex_lock(&g_mu);
        int cancelled = (g_gen != gen);
        pthread_mutex_unlock(&g_mu);
        if (cancelled) return 1;
    }
    return 0;
}

static void play_tone_segment(uint32_t gen, int ms, float intensity) {
    if (ms <= 0 || !g_conn || !g_pcm) return;
    if (intensity < 0.1f) intensity = 0.1f;
    if (intensity > 1.0f) intensity = 1.0f;

    /* 56 cycles per 16384 frames @ 48 kHz = 164.0625 Hz (seamless ring wrap). */
    const double cycles = 56.0;
    const double two_pi = 6.28318530717958647692;
    const double amp = 24000.0 * (double)intensity;

    set_ctrl(303, 0);    /* unmute */
    set_ctrl(304, 0);
    set_ctrl(305, 204);  /* 0 dB (max 228) */

    uint64_t en[2] = { 200, 1 };
    kern_return_t kr_en = p_IOConnectCallScalarMethod(g_conn, 6, en, 2, NULL, NULL);
    kern_return_t kr_st = p_IOConnectCallScalarMethod(g_conn, 0, NULL, 0, NULL, NULL);
    if (kr_en == 0 && kr_st == 0) {
        /* StartIO zeroes the output buffer; write waveform strictly AFTER StartIO. */
        uint32_t nf = g_pcm_frames;
        for (uint32_t i = 0; i < nf; i++) {
            double env = 1.0;
            if (i < 160) env = (double)i / 160.0;
            g_pcm[i] = (int16_t)(amp * env * sin(two_pi * cycles * (double)i / (double)nf));
        }
        (void)sleep_interruptible(gen, ms);
        memset(g_pcm, 0, g_pcm_bytes);
        usleep(20000);
    } else {
        vlog("[vibe] start failed en=0x%08x st=0x%08x\n", kr_en, kr_st);
    }

    (void)p_IOConnectCallScalarMethod(g_conn, 1, NULL, 0, NULL, NULL); /* StopIO */
    en[1] = 0;
    (void)p_IOConnectCallScalarMethod(g_conn, 6, en, 2, NULL, NULL);    /* DisableStream */
    set_ctrl(303, 1);    /* mute */
    set_ctrl(305, 0);
}

static void *vibe_worker(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_mu);
        while (!g_has_job) {
            pthread_cond_wait(&g_cv, &g_mu);
        }
        VibeJob job = g_job;
        g_has_job = 0;
        pthread_mutex_unlock(&g_mu);

        if (!job.active) continue;
        if (!ensure_actuator_open()) continue;

        for (int i = 0; i < job.nsegs; i++) {
            pthread_mutex_lock(&g_mu);
            int cancelled = (g_gen != job.gen);
            pthread_mutex_unlock(&g_mu);
            if (cancelled) break;

            if (job.segs[i].on) {
                play_tone_segment(job.gen, job.segs[i].ms, job.intensity);
            } else {
                if (sleep_interruptible(job.gen, job.segs[i].ms)) break;
            }
        }
    }
    return NULL;
}

static void ensure_worker_locked(void) {
    if (g_worker_started) return;
    pthread_t th;
    if (pthread_create(&th, NULL, vibe_worker, NULL) == 0) {
        pthread_detach(th);
        g_worker_started = 1;
    }
}

static int parse_pattern(CFTypeRef pattern, float duration, VibeJob *job) {
    job->intensity = 1.0f;
    job->nsegs = 0;

    if (pattern && CFGetTypeID(pattern) == CFDictionaryGetTypeID()) {
        CFDictionaryRef dict = (CFDictionaryRef)pattern;
        CFTypeRef inten = CFDictionaryGetValue(dict, CFSTR("Intensity"));
        if (inten && CFGetTypeID(inten) == CFNumberGetTypeID()) {
            float f = 1.0f;
            if (CFNumberGetValue((CFNumberRef)inten, kCFNumberFloatType, &f))
                job->intensity = f;
        }
        CFTypeRef arr = CFDictionaryGetValue(dict, CFSTR("VibePattern"));
        if (arr && CFGetTypeID(arr) == CFArrayGetTypeID()) {
            CFIndex cnt = CFArrayGetCount((CFArrayRef)arr);
            for (CFIndex i = 0; i + 1 < cnt && job->nsegs < MAX_SEGS; i += 2) {
                CFTypeRef onObj = CFArrayGetValueAtIndex((CFArrayRef)arr, i);
                CFTypeRef msObj = CFArrayGetValueAtIndex((CFArrayRef)arr, i + 1);
                int on = 0, ms = 0;
                if (onObj && CFGetTypeID(onObj) == CFBooleanGetTypeID())
                    on = CFBooleanGetValue((CFBooleanRef)onObj) ? 1 : 0;
                else if (onObj && CFGetTypeID(onObj) == CFNumberGetTypeID())
                    CFNumberGetValue((CFNumberRef)onObj, kCFNumberIntType, &on);
                if (msObj && CFGetTypeID(msObj) == CFNumberGetTypeID())
                    CFNumberGetValue((CFNumberRef)msObj, kCFNumberIntType, &ms);
                if (ms > 0) {
                    if (ms > 5000) ms = 5000;
                    job->segs[job->nsegs].on = on ? 1 : 0;
                    job->segs[job->nsegs].ms = ms;
                    job->nsegs++;
                }
            }
        }
    }

    if (job->nsegs == 0) {
        int ms = (duration > 0.0f) ? (int)(duration * 1000.0f) : 320;
        if (ms < 30) ms = 30;
        if (ms > 5000) ms = 5000;
        job->segs[0].on = 1;
        job->segs[0].ms = ms;
        job->nsegs = 1;
    }
    return 1;
}

static int is_enabled(void) {
    const char *prog = getprogname();
    if (!prog || strcmp(prog, "mediaserverd") != 0) return 0;
    if (access(VIBE_OFF_FILE, F_OK) == 0) return 0;
    return 1;
}

static int my_CMSessionMgrVibrate(uint32_t soundID, float duration, CFTypeRef pattern) {
    if (!is_enabled()) {
        return CMSessionMgrVibrateForSystemSoundWithDurationAndPattern(soundID, duration, pattern);
    }

    VibeJob job;
    memset(&job, 0, sizeof(job));
    parse_pattern(pattern, duration, &job);
    job.active = 1;

    vlog("[vibe] vibrate sid=%u dur=%.3f segs=%d inten=%.2f first=(%d,%dms)\n",
         soundID, (double)duration, job.nsegs, (double)job.intensity,
         job.segs[0].on, job.segs[0].ms);

    pthread_mutex_lock(&g_mu);
    ensure_worker_locked();
    job.gen = ++g_gen;
    g_job = job;
    g_has_job = 1;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mu);
    return 0;
}

static int my_CMSessionMgrVibratorStop(void) {
    if (!is_enabled()) {
        return CMSessionMgrVibratorStop();
    }
    vlog("[vibe] stop\n");
    pthread_mutex_lock(&g_mu);
    g_gen++;
    g_has_job = 0;
    pthread_mutex_unlock(&g_mu);
    return 0;
}

DYLD_INTERPOSE(my_CMSessionMgrVibrate, CMSessionMgrVibrateForSystemSoundWithDurationAndPattern)
DYLD_INTERPOSE(my_CMSessionMgrVibratorStop, CMSessionMgrVibratorStop)

__attribute__((constructor)) static void skeuse_vibe_init(void) {
    if (!is_enabled()) return;
    vlog("[vibe] loaded in mediaserverd pid=%d\n", getpid());
}
