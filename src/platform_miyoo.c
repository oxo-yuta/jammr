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

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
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
    int f = fps ? atoi(fps) : 30;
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

extern volatile Uint64 g_miyoo_audio_busy;
extern volatile Uint64 g_miyoo_audio_frames;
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
    fprintf(stderr, "miyoo: %.1f fps, draw+blit %.1f ms/frame, audio render %.0f%% of realtime\n",
            g_stat_frames / secs, ((double)g_work_acc / pf) * 1000.0 / g_stat_frames, audio_load);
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
                if (b < 0) continue;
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

#endif /* JAMMR_MIYOO */
