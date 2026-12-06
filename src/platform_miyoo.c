/* Miyoo Mini / Mini Plus (OnionOS) backend.
 *
 * The stock Miyoo SDL2 build has its own video driver, but its renderer only
 * covers textures. Jammr draws with lines, rects and geometry, so we render
 * with SDL's software renderer into a plain surface and copy each finished
 * frame to /dev/fb0 ourselves. The panel is mounted upside down, so the copy
 * rotates by 180 degrees (the same thing OnionOS does in display_writeBuffer).
 *
 * Buttons are read straight from /dev/input/event0 (keycodes from OnionOS
 * keymap_hw.h), so no SDL video or joystick driver is needed. */
#ifdef JAMMR_MIYOO

#include "platform_miyoo.h"

/* <linux/input.h> comes after common.h on purpose: its KEY_* codes (used by
 * map_code) replace Jammr's musical-key names, which this file never uses.
 * Its BTN_LEFT, BTN_A, BTN_SELECT ... (kernel codes 272, 304, 314 ...) would
 * also replace Jammr's BtnId names, so drop those again. */
#include <linux/input.h>
#undef BTN_A
#undef BTN_B
#undef BTN_X
#undef BTN_Y
#undef BTN_LEFT
#undef BTN_RIGHT
#undef BTN_SELECT
#undef BTN_START

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

/* ---------------------------------------------------------------- video */

static int g_fb = -1;
static uint32_t *g_fb_mem = NULL;
static size_t g_fb_len = 0;
static struct fb_var_screeninfo g_vinfo;
static int g_fb_stride_px = 0; /* pixels per framebuffer line */
static int g_nbuf = 1;
static int g_cur = 0;
static SDL_Surface *g_frame = NULL;
static Uint32 g_frame_ms = 33;
static Uint32 g_next_tick = 0;

SDL_Renderer *miyoo_video_init(void) {
    g_frame = SDL_CreateRGBSurfaceWithFormat(0, SCREEN_W, SCREEN_H, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!g_frame) {
        fprintf(stderr, "miyoo: surface failed: %s\n", SDL_GetError());
        return NULL;
    }

    g_fb = open("/dev/fb0", O_RDWR);
    if (g_fb < 0) {
        fprintf(stderr, "miyoo: open /dev/fb0 failed: %s\n", strerror(errno));
    } else {
        struct fb_fix_screeninfo finfo;
        ioctl(g_fb, FBIOGET_FSCREENINFO, &finfo);
        ioctl(g_fb, FBIOGET_VSCREENINFO, &g_vinfo);
        g_fb_len = finfo.smem_len;
        g_fb_stride_px = (int)(finfo.line_length / 4);
        if (g_fb_stride_px <= 0) g_fb_stride_px = (int)g_vinfo.xres_virtual;
        g_nbuf = g_vinfo.yres ? (int)(g_vinfo.yres_virtual / g_vinfo.yres) : 1;
        if (g_nbuf < 1) g_nbuf = 1;
        if (g_nbuf > 2) g_nbuf = 2;
        g_cur = g_vinfo.yres ? (int)(g_vinfo.yoffset / g_vinfo.yres) : 0;
        void *m = mmap(NULL, g_fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, g_fb, 0);
        if (m == MAP_FAILED) {
            fprintf(stderr, "miyoo: mmap fb failed: %s\n", strerror(errno));
            g_fb_mem = NULL;
        } else {
            g_fb_mem = (uint32_t *)m;
        }
        fprintf(stderr, "miyoo: fb %ux%u virt %ux%u bpp %u stride %d buffers %d\n",
                g_vinfo.xres, g_vinfo.yres, g_vinfo.xres_virtual, g_vinfo.yres_virtual,
                g_vinfo.bits_per_pixel, g_fb_stride_px, g_nbuf);
    }

    const char *fps = SDL_getenv("JAMMR_FPS");
    int f = fps ? atoi(fps) : 60;
    if (f < 10) f = 10;
    if (f > 60) f = 60;
    g_frame_ms = (Uint32)(1000 / f);
    g_next_tick = SDL_GetTicks();

    SDL_Renderer *ren = SDL_CreateSoftwareRenderer(g_frame);
    if (!ren) fprintf(stderr, "miyoo: software renderer failed: %s\n", SDL_GetError());
    return ren;
}

/* 180-degree copy: the last source pixel goes to the first destination pixel. */
static void blit_rotated(uint32_t *dst_base) {
    const int fw = (int)g_vinfo.xres, fh = (int)g_vinfo.yres;
    const int w = SCREEN_W < fw ? SCREEN_W : fw;
    const int h = SCREEN_H < fh ? SCREEN_H : fh;
    /* center on panels larger than 640x480 (e.g. the 752x560 Mini v4) */
    const int ox = (fw - w) / 2, oy = (fh - h) / 2;
    const uint8_t *src_rows = (const uint8_t *)g_frame->pixels;
    for (int y = 0; y < h; y++) {
        const uint32_t *s = (const uint32_t *)(src_rows + (size_t)y * (size_t)g_frame->pitch);
        /* source (x, y) -> panel (fw-1-ox-x, fh-1-oy-y) */
        uint32_t *d = dst_base + (size_t)(fh - 1 - oy - y) * (size_t)g_fb_stride_px + (fw - 1 - ox);
        for (int x = 0; x < w; x++) *d-- = s[x] | 0xFF000000u;
    }
}

volatile Uint64 g_miyoo_audio_busy = 0;
volatile Uint64 g_miyoo_audio_frames = 0;
static unsigned ao_take_retries(int *err);
static Uint64 g_work_acc = 0;
static int g_stat_frames = 0;
static Uint32 g_stat_start = 0;

static void log_stats(Uint64 work) {
    if (!g_stat_start) g_stat_start = SDL_GetTicks();
    g_work_acc += work;
    g_stat_frames++;
    Uint32 now = SDL_GetTicks();
    if (now - g_stat_start < 5000) return;
    double pf = (double)SDL_GetPerformanceFrequency();
    double secs = (now - g_stat_start) / 1000.0;
    Uint64 ab = g_miyoo_audio_busy, af = g_miyoo_audio_frames;
    g_miyoo_audio_busy = 0;
    g_miyoo_audio_frames = 0;
    double audio_load = af ? ((double)ab / pf) / ((double)af / SAMPLE_RATE) * 100.0 : 0.0;
    int ao_err = 0;
    unsigned retries = ao_take_retries(&ao_err);
    fprintf(stderr, "miyoo: %.1f fps, draw+blit %.1f ms/frame, audio render %.0f%% of realtime, ao retries %u (err 0x%x)\n",
            g_stat_frames / secs, ((double)g_work_acc / pf) * 1000.0 / g_stat_frames, audio_load, retries, ao_err);
    g_work_acc = 0;
    g_stat_frames = 0;
    g_stat_start = now;
}

static Uint64 g_frame_t0 = 0;

void miyoo_present(SDL_Renderer *ren) {
    SDL_RenderPresent(ren);
    if (g_fb_mem) {
        int target = (g_nbuf > 1) ? (g_cur ^ 1) : 0;
        uint32_t *base = g_fb_mem + (size_t)target * g_vinfo.yres * (size_t)g_fb_stride_px;
        if (SDL_MUSTLOCK(g_frame)) SDL_LockSurface(g_frame);
        blit_rotated(base);
        if (SDL_MUSTLOCK(g_frame)) SDL_UnlockSurface(g_frame);
        if (g_nbuf > 1) {
            g_vinfo.yoffset = (uint32_t)target * g_vinfo.yres;
            ioctl(g_fb, FBIOPAN_DISPLAY, &g_vinfo);
            g_cur = target;
        }
    }

    Uint64 t_end = SDL_GetPerformanceCounter();
    if (g_frame_t0) log_stats(t_end - g_frame_t0);

    /* Fixed frame budget: leaves the second core free for the synth thread. */
    Uint32 now = SDL_GetTicks();
    g_next_tick += g_frame_ms;
    if ((Sint32)(g_next_tick - now) > 0) {
        SDL_Delay(g_next_tick - now);
    } else if ((Sint32)(now - g_next_tick) > (Sint32)(g_frame_ms * 4)) {
        g_next_tick = now; /* fell far behind: resync instead of bursting */
    }
    g_frame_t0 = SDL_GetPerformanceCounter();
}

void miyoo_video_shutdown(void) {
    if (g_fb_mem) {
        /* leave a black screen behind for the menu that starts next */
        memset(g_fb_mem, 0, g_fb_len);
        munmap(g_fb_mem, g_fb_len);
        g_fb_mem = NULL;
    }
    if (g_fb >= 0) {
        g_vinfo.yoffset = 0;
        ioctl(g_fb, FBIOPAN_DISPLAY, &g_vinfo);
        close(g_fb);
        g_fb = -1;
    }
    if (g_frame) {
        SDL_FreeSurface(g_frame);
        g_frame = NULL;
    }
}

/* ---------------------------------------------------------------- input */

static int g_ev = -1;
static bool g_held[BTN_COUNT];
/* A press that is released again before the next frame must still count once. */
static bool g_tapped[BTN_COUNT];

static int map_code(int code) {
    switch (code) {
    case KEY_UP:        return BTN_UP;
    case KEY_DOWN:      return BTN_DOWN;
    case KEY_LEFT:      return BTN_LEFT;
    case KEY_RIGHT:     return BTN_RIGHT;
    case KEY_SPACE:     return BTN_A;
    case KEY_LEFTCTRL:  return BTN_B;
    case KEY_LEFTSHIFT: return BTN_X;
    case KEY_LEFTALT:   return BTN_Y;
    case KEY_E:         return BTN_L1;
    case KEY_T:         return BTN_R1;
    case KEY_TAB:       return BTN_L2;
    case KEY_BACKSPACE: return BTN_R2;
    case KEY_RIGHTCTRL: return BTN_SELECT;
    case KEY_ENTER:     return BTN_START;
    case KEY_ESC:       return BTN_MENU;
    default:            return -1;
    }
}

static bool g_debug_input = false;

void miyoo_input_init(void) {
    g_debug_input = SDL_getenv("JAMMR_DEBUG_INPUT") != NULL;
    memset(g_held, 0, sizeof(g_held));
    memset(g_tapped, 0, sizeof(g_tapped));
    g_ev = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
    if (g_ev < 0) fprintf(stderr, "miyoo: open /dev/input/event0 failed: %s\n", strerror(errno));
}

void miyoo_input_poll(bool now[BTN_COUNT]) {
    if (g_ev >= 0) {
        struct input_event ev[32];
        for (;;) {
            ssize_t n = read(g_ev, ev, sizeof(ev));
            if (n <= 0) break;
            int cnt = (int)(n / (ssize_t)sizeof(ev[0]));
            for (int i = 0; i < cnt; i++) {
                if (ev[i].type != EV_KEY) continue;
                int b = map_code(ev[i].code);
                if (g_debug_input)
                    fprintf(stderr, "miyoo: key code %d value %d -> btn %d\n", ev[i].code, ev[i].value, b);
                if (b < 0 || b >= BTN_COUNT) continue;
                if (ev[i].value) {
                    if (!g_held[b]) g_tapped[b] = true;
                    g_held[b] = true;
                } else {
                    g_held[b] = false;
                }
            }
        }
    }
    for (int i = 0; i < BTN_COUNT; i++) {
        now[i] = now[i] || g_held[i] || g_tapped[i];
        g_tapped[i] = false;
    }
}

void miyoo_input_shutdown(void) {
    if (g_ev >= 0) {
        close(g_ev);
        g_ev = -1;
    }
}


/* ---------------------------------------------------------------- audio
 *
 * Talks to the SigmaStar audio-out block (libmi_ao.so, part of the Miyoo
 * firmware) directly from a dedicated real-time thread. MI_AO_SendFrame with
 * a negative timeout blocks until the hardware queue has room, so the
 * hardware clock paces the synth. The Miyoo SDL2 driver instead sleeps with
 * usleep() guesses, which drifts and drops buffers.
 *
 * Only the handful of declarations needed are written out here; the library
 * is opened with dlopen so nothing extra is needed at link time. */

typedef struct {
    int eSamplerate;  /* Hz */
    int eBitwidth;    /* 0 = 16 bit */
    int eWorkmode;    /* 0 = I2S master */
    int eSoundmode;   /* 1 = stereo */
    uint32_t u32FrmNum;
    uint32_t u32PtNumPerFrm;
    uint32_t u32CodecChnCnt;
    uint32_t u32ChnCnt;
    uint32_t workmode_setting[3];
} MiAoAttr;

typedef struct {
    int eBitwidth;
    int eSoundmode;
    void *apVirAddr[16];
    uint64_t u64TimeStamp;
    uint32_t u32Seq;
    uint32_t u32Len;
    uint32_t au32PoolId[2];
    void *apSrcPcmVirAddr[16];
    uint32_t u32SrcPcmLen;
} MiAoFrame;

typedef int (*mi_attr_fn)(int, MiAoAttr *);
typedef int (*mi_dev_fn)(int);
typedef int (*mi_chn_fn)(int, int);
typedef int (*mi_send_fn)(int, int, MiAoFrame *, int);
typedef struct {
    uint32_t u32ChnTotalNum;
    uint32_t u32ChnFreeNum;
    uint32_t u32ChnBusyNum;
} MiAoChnState;
typedef int (*mi_stat_fn)(int, int, MiAoChnState *);

static void *g_ao_lib = NULL;
static mi_attr_fn p_SetPubAttr, p_GetPubAttr;
static mi_dev_fn p_Enable, p_Disable;
static mi_chn_fn p_EnableChn, p_DisableChn, p_ClearChnBuf;
static mi_send_fn p_SendFrame;
static mi_stat_fn p_QueryChnStat;
static volatile uint32_t g_ao_busy_max = 0, g_ao_total = 0;
static uint32_t g_ao_target = 0;            /* bytes kept queued in the AO buffer */
static volatile unsigned g_ao_underruns = 0;

static pthread_t g_ao_thread;
static volatile int g_ao_run = 0;
static SDL_mutex *g_ao_mutex = NULL;
static miyoo_render_fn g_ao_render = NULL;
static int g_ao_frame = 256;
static volatile int g_ao_err = 0;
static volatile unsigned g_ao_retries = 0;

static void *ao_main(void *arg) {
    (void)arg;
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = 50;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0)
        fprintf(stderr, "miyoo: audio thread stays at normal priority\n");

    const int n = g_ao_frame;
    float *fbuf = (float *)malloc(sizeof(float) * 2 * (size_t)n);
    int16_t *pcm = (int16_t *)malloc(sizeof(int16_t) * 2 * (size_t)n);
    if (!fbuf || !pcm) {
        free(fbuf);
        free(pcm);
        return NULL;
    }
    const uint32_t frame_bytes = (uint32_t)n * 4u;
    const double bytes_per_us = 4.0 * SAMPLE_RATE / 1e6;
    bool started = false;
    while (g_ao_run) {
        /* The AO channel buffer is 64 KB (~370 ms) and a blocking send fills
         * all of it, which is what made every button feel late. Keep only
         * g_ao_target bytes queued: wait until there is room, then render,
         * so each frame reflects the newest input. */
        if (p_QueryChnStat) {
            for (;;) {
                MiAoChnState st;
                if (p_QueryChnStat(0, 0, &st) != 0) break;
                if (st.u32ChnBusyNum > g_ao_busy_max) g_ao_busy_max = st.u32ChnBusyNum;
                g_ao_total = st.u32ChnTotalNum;
                if (started && st.u32ChnBusyNum == 0) g_ao_underruns++;
                if (st.u32ChnBusyNum + frame_bytes <= g_ao_target) break;
                double wait_us = (double)(st.u32ChnBusyNum + frame_bytes - g_ao_target) / bytes_per_us;
                if (wait_us < 500.0) wait_us = 500.0;
                usleep((useconds_t)wait_us);
                if (!g_ao_run) break;
            }
        }
        started = true;
        Uint64 t0 = SDL_GetPerformanceCounter();
        SDL_LockMutex(g_ao_mutex);
        g_ao_render(fbuf, n);
        SDL_UnlockMutex(g_ao_mutex);
        for (int k = 0; k < n * 2; k++) {
            float v = fbuf[k];
            if (v > 1.0f) v = 1.0f;
            if (v < -1.0f) v = -1.0f;
            pcm[k] = (int16_t)(v * 32767.0f);
        }
        g_miyoo_audio_busy += SDL_GetPerformanceCounter() - t0;
        g_miyoo_audio_frames += (Uint64)n;

        MiAoFrame fr;
        memset(&fr, 0, sizeof(fr));
        fr.eBitwidth = 0;
        fr.eSoundmode = 1;
        fr.apVirAddr[0] = pcm;
        fr.u32Len = (uint32_t)(n * 2 * (int)sizeof(int16_t));
        /* -1 blocks until the hardware queue has room. If this firmware answers
         * "no buffer" instead of blocking, wait a little and try again. */
        int r;
        while ((r = p_SendFrame(0, 0, &fr, -1)) != 0 && g_ao_run) {
            if (!g_ao_err) g_ao_err = r;
            g_ao_retries++;
            usleep(1000);
        }

    }
    free(fbuf);
    free(pcm);
    return NULL;
}

int miyoo_audio_start(miyoo_render_fn render) {
    g_ao_lib = dlopen("libmi_ao.so", RTLD_NOW | RTLD_GLOBAL);
    if (!g_ao_lib) {
        fprintf(stderr, "miyoo: dlopen libmi_ao.so failed: %s\n", dlerror());
        return -1;
    }
    p_SetPubAttr = (mi_attr_fn)dlsym(g_ao_lib, "MI_AO_SetPubAttr");
    p_GetPubAttr = (mi_attr_fn)dlsym(g_ao_lib, "MI_AO_GetPubAttr");
    p_Enable = (mi_dev_fn)dlsym(g_ao_lib, "MI_AO_Enable");
    p_Disable = (mi_dev_fn)dlsym(g_ao_lib, "MI_AO_Disable");
    p_EnableChn = (mi_chn_fn)dlsym(g_ao_lib, "MI_AO_EnableChn");
    p_DisableChn = (mi_chn_fn)dlsym(g_ao_lib, "MI_AO_DisableChn");
    p_ClearChnBuf = (mi_chn_fn)dlsym(g_ao_lib, "MI_AO_ClearChnBuf");
    p_SendFrame = (mi_send_fn)dlsym(g_ao_lib, "MI_AO_SendFrame");
    p_QueryChnStat = (mi_stat_fn)dlsym(g_ao_lib, "MI_AO_QueryChnStat");
    if (!p_SetPubAttr || !p_Enable || !p_EnableChn || !p_SendFrame || !p_Disable || !p_DisableChn) {
        fprintf(stderr, "miyoo: libmi_ao.so is missing symbols\n");
        return -1;
    }

    const char *fs = SDL_getenv("JAMMR_AO_FRAME");
    const char *qs = SDL_getenv("JAMMR_AO_QUEUE");
    g_ao_frame = fs ? SDL_atoi(fs) : 256;
    if (g_ao_frame < 128) g_ao_frame = 128;
    if (g_ao_frame > 2048) g_ao_frame = 2048;
    int queue = qs ? SDL_atoi(qs) : 4;
    if (queue < 2) queue = 2;
    if (queue > 16) queue = 16;

    const char *ts = SDL_getenv("JAMMR_AO_TARGET_MS");
    int target_ms = ts ? SDL_atoi(ts) : 30;
    if (target_ms < 10) target_ms = 10;
    if (target_ms > 300) target_ms = 300;
    g_ao_target = (uint32_t)(target_ms * 4 * SAMPLE_RATE / 1000);
    if (g_ao_target < (uint32_t)g_ao_frame * 8u) g_ao_target = (uint32_t)g_ao_frame * 8u; /* at least 2 frames */

    MiAoAttr at;
    memset(&at, 0, sizeof(at));
    at.eSamplerate = SAMPLE_RATE;
    at.eBitwidth = 0;
    at.eWorkmode = 0;
    at.eSoundmode = 1;
    at.u32FrmNum = (uint32_t)queue;
    at.u32PtNumPerFrm = (uint32_t)g_ao_frame;
    at.u32ChnCnt = 2;
    int r = p_SetPubAttr(0, &at);
    if (r != 0) {
        fprintf(stderr, "miyoo: MI_AO_SetPubAttr failed 0x%x\n", r);
        return -1;
    }
    if ((r = p_Enable(0)) != 0) {
        fprintf(stderr, "miyoo: MI_AO_Enable failed 0x%x\n", r);
        return -1;
    }
    if ((r = p_EnableChn(0, 0)) != 0) {
        fprintf(stderr, "miyoo: MI_AO_EnableChn failed 0x%x\n", r);
        p_Disable(0);
        return -1;
    }

    g_ao_mutex = SDL_CreateMutex();
    g_ao_render = render;
    g_ao_run = 1;
    if (pthread_create(&g_ao_thread, NULL, ao_main, NULL) != 0) {
        g_ao_run = 0;
        p_DisableChn(0, 0);
        p_Disable(0);
        return -1;
    }
    fprintf(stderr, "miyoo: mi_ao %d Hz, frame %d, keep %u bytes queued (%.0f ms)%s\n", SAMPLE_RATE, g_ao_frame,
            g_ao_target, 1000.0 * g_ao_target / (4.0 * SAMPLE_RATE),
            p_QueryChnStat ? "" : " - no MI_AO_QueryChnStat, buffer not limited");
    return 0;
}

static unsigned ao_take_retries(int *err) {
    unsigned r = g_ao_retries;
    g_ao_retries = 0;
    *err = g_ao_err;
    if (g_ao_run && p_QueryChnStat) {
        /* bytes of 16-bit stereo still queued in the AO block, worst case since the last line */
        fprintf(stderr, "miyoo: ao queued max %u bytes (%.0f ms), total %u, underruns %u\n", g_ao_busy_max,
                1000.0 * g_ao_busy_max / (4.0 * SAMPLE_RATE), g_ao_total, g_ao_underruns);
        g_ao_busy_max = 0;
        g_ao_underruns = 0;
    }
    return r;
}

void miyoo_audio_lock(void) {
    if (g_ao_mutex) SDL_LockMutex(g_ao_mutex);
}

void miyoo_audio_unlock(void) {
    if (g_ao_mutex) SDL_UnlockMutex(g_ao_mutex);
}

bool miyoo_audio_active(void) {
    return g_ao_run != 0;
}

void miyoo_audio_stop(void) {
    if (!g_ao_run) return;
    g_ao_run = 0;
    pthread_join(g_ao_thread, NULL);
    if (p_ClearChnBuf) p_ClearChnBuf(0, 0);
    p_DisableChn(0, 0);
    p_Disable(0);
    SDL_DestroyMutex(g_ao_mutex);
    g_ao_mutex = NULL;
}

#endif /* JAMMR_MIYOO */
