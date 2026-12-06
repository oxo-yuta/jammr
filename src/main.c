/* SDL bootstrap and the frame loop. App logic lives in app_*.c. */
#include <SDL.h>
#include <stdio.h>
#include <string.h>

#include "app_bootstrap.h"
#include "audio.h"
#include "input.h"
#include "viz.h"
#include "verify.h"
#include "platform_miyoo.h"

static void print_usage(const char *prog) {
    printf("Jammr - Pocket Jam Station (%s)\n"
           "Usage: %s [options]\n\n"
           "Options:\n"
           "  --verify <dir>   Run headless audio + UI self-test and write BMPs to <dir>\n"
           "  -v, --version    Print version and exit\n"
           "  -h, --help       Show this help message and exit\n",
           JAMMR_VERSION, prog ? prog : "jammr");
}

int main(int argc, char **argv) {
    const char *verify_dir = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        }
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
            printf("jammr %s\n", JAMMR_VERSION);
            return 0;
        }
        if (strcmp(argv[i], "--verify") == 0) {
            if (i + 1 >= argc || argv[i + 1][0] == '\0') {
                fprintf(stderr, "Error: --verify requires an output directory\n");
                return 2;
            }
            verify_dir = argv[++i];
            continue;
        }
        if (strncmp(argv[i], "-psn_", 5) == 0) continue; /* macOS AppBundle launch arg */
        fprintf(stderr, "Unknown option: %s (try --help)\n", argv[i]);
        return 2;
    }

    if (verify_dir) {
        SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
        SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
        SDL_setenv("JAMMR_OFFLINE", "1", 1);
    }

#ifdef JAMMR_MIYOO
    /* No SDL video or joystick: frames go to /dev/fb0, buttons come from evdev. */
    const Uint32 init_flags = verify_dir ? (SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER)
                                         : (SDL_INIT_AUDIO | SDL_INIT_TIMER | SDL_INIT_EVENTS);
#else
    const Uint32 init_flags = SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK | SDL_INIT_TIMER;
#endif
    if (SDL_Init(init_flags) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    app_locate_assets();
    SDL_GameControllerEventState(SDL_ENABLE);
    SDL_JoystickEventState(SDL_ENABLE);

    SDL_Window *win = NULL;
    SDL_Renderer *ren = NULL;
#ifdef JAMMR_MIYOO
    if (!verify_dir) {
        ren = miyoo_video_init();
        if (!ren) {
            SDL_Quit();
            return 1;
        }
    } else
#endif
    {
    Uint32 win_flags = verify_dir ? SDL_WINDOW_HIDDEN : (SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE);
    win = SDL_CreateWindow("Jammr - Pocket Jam Station", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       SCREEN_W, SCREEN_H, win_flags);
    if (!win) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    Uint32 ren_flags = verify_dir ? SDL_RENDERER_SOFTWARE : (SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    ren = SDL_CreateRenderer(win, -1, ren_flags);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        if (win) SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    }
    SDL_RenderSetLogicalSize(ren, SCREEN_W, SCREEN_H);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");

    AppState app;
    memset(&app, 0, sizeof(app));
    app.key = KEY_F;
    app.backing = BACKING_FULL;
    app.master_vol = 1.0f;
    app.loop_bars = 4;
    app.latched_deg = -1;
    app.cart_id = 0;
    app.synth_engine = audio_cart_default_synth(0);
    app.bpm = audio_cart_bpm(0);
    app.swing_pct = audio_cart_swing(0);

    if (audio_init(&app) != 0) {
        SDL_DestroyRenderer(ren);
        if (win) SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    audio_set_cart(app.cart_id);
    input_init();
    if (viz_init(ren, app_asset_dir()) != 0) {
        fprintf(stderr, "Failed to load fonts from '%s'\n", app_asset_dir());
        input_shutdown();
        audio_shutdown();
        SDL_DestroyRenderer(ren);
        if (win) SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    if (verify_dir) {
        int rc = run_verification(ren, &app, verify_dir);
        viz_shutdown();
        input_shutdown();
        audio_shutdown();
        SDL_DestroyRenderer(ren);
        if (win) SDL_DestroyWindow(win);
        SDL_Quit();
        return rc;
    }

    InputState input;
    memset(&input, 0, sizeof(input));
    bool running = true;
    Uint64 prev = SDL_GetPerformanceCounter();
    const Uint64 freq = SDL_GetPerformanceFrequency();

    while (running) {
        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)(now - prev) / (float)freq;
        if (dt > 0.05f) dt = 0.05f;
        prev = now;

        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = false;
            if (e.type == SDL_KEYDOWN) {
                if (e.key.keysym.sym == SDLK_F11 && win) {
                    Uint32 fl = SDL_GetWindowFlags(win);
                    SDL_SetWindowFullscreen(win, (fl & SDL_WINDOW_FULLSCREEN_DESKTOP) ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
                }
            }
            input_handle_event(&e, ren);
        }
        input_update(&input, ren);

        if (app_quit_requested(&app)) break;
        if (input.down[BTN_MENU] && input.down[BTN_SELECT]) break;

        app_frame_update(&app, &input, dt);
        viz_update(dt, &app);
        viz_draw(ren, &app, &input);
#ifdef JAMMR_MIYOO
        miyoo_present(ren);
#else
        SDL_RenderPresent(ren);
#endif
    }

    viz_shutdown();
    input_shutdown();
    audio_shutdown();
    SDL_DestroyRenderer(ren);
    if (win) SDL_DestroyWindow(win);
#ifdef JAMMR_MIYOO
    miyoo_video_shutdown();
#endif
    SDL_Quit();
    return 0;
}
