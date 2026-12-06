/* Keyboard, mouse, and SDL GameController input polling. */
#include "input.h"
#include "platform_miyoo.h"

#include <string.h>

/* Handheld firmwares can ship SDL as old as 2.0.14; the mouse is desktop-only anyway. */
#if !SDL_VERSION_ATLEAST(2, 0, 18)
static void SDL_RenderWindowToLogical(SDL_Renderer *ren, int wx, int wy, float *lx, float *ly) {
    (void)ren;
    *lx = (float)wx;
    *ly = (float)wy;
}
#endif

static SDL_GameController *g_pad = NULL;
static SDL_Joystick *g_joy = NULL;
static SDL_JoystickID g_joy_id = -1;
static bool g_joy_owned = false; /* false when g_joy belongs to g_pad */
static bool g_trig_l2 = false;
static bool g_trig_r2 = false;
static bool g_prev_down[BTN_COUNT];
static bool g_prev_mouse = false;
static int g_mouse_lx = 0;
static int g_mouse_ly = 0;
static int g_wheel_y = 0;
static bool g_event_latched[BTN_COUNT];
static bool g_text_mode = false;
static char g_typed[8];
static int g_typed_n = 0;
static bool g_key_backspace = false;
static bool g_key_return = false;
static bool g_key_escape = false;

void input_set_text_mode(bool on) {
    g_text_mode = on;
    g_typed_n = 0;
    g_typed[0] = '\0';
    g_key_backspace = false;
    g_key_return = false;
    g_key_escape = false;
}

bool input_text_mode(void) {
    return g_text_mode;
}

/* One owner per device. Opening the same stick as both a game controller
 * and a raw joystick drops button-up events, which leaves L2/R2 stuck down. */
static void open_first_device(void) {
    if (g_pad || g_joy) return;
    int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++) {
        if (!SDL_IsGameController(i)) continue;
        g_pad = SDL_GameControllerOpen(i);
        if (!g_pad) continue;
        g_joy = SDL_GameControllerGetJoystick(g_pad);
        g_joy_id = g_joy ? SDL_JoystickInstanceID(g_joy) : -1;
        g_joy_owned = false;
        return;
    }
    for (int i = 0; i < n; i++) {
        g_joy = SDL_JoystickOpen(i);
        if (!g_joy) continue;
        g_joy_id = SDL_JoystickInstanceID(g_joy);
        g_joy_owned = true;
        return;
    }
}

bool input_pad_connected(void) {
#ifdef JAMMR_MIYOO
    return true; /* the handheld's own buttons */
#else
    return g_pad != NULL;
#endif
}

void input_init(void) {
    g_pad = NULL;
    g_joy = NULL;
    g_joy_id = -1;
    g_joy_owned = false;
    g_trig_l2 = false;
    g_trig_r2 = false;
    g_wheel_y = 0;
    memset(g_prev_down, 0, sizeof(g_prev_down));
    memset(g_event_latched, 0, sizeof(g_event_latched));
    g_prev_mouse = false;
    input_set_text_mode(false);
#ifdef JAMMR_MIYOO
    miyoo_input_init();
#else
    open_first_device();
#endif
}

void input_shutdown(void) {
#ifdef JAMMR_MIYOO
    miyoo_input_shutdown();
#endif
    if (g_pad) {
        SDL_GameControllerClose(g_pad);
        g_pad = NULL;
        g_joy = NULL;
    } else if (g_joy_owned && g_joy) {
        SDL_JoystickClose(g_joy);
        g_joy = NULL;
    }
    g_joy_id = -1;
    g_joy_owned = false;
}

static BtnId map_key_sym(SDL_Keycode sym) {
    switch (sym) {
    case SDLK_UP:    case SDLK_w: return BTN_UP;
    case SDLK_DOWN:  case SDLK_s: return BTN_DOWN;
    case SDLK_LEFT:  case SDLK_a: return BTN_LEFT;
    case SDLK_RIGHT: case SDLK_d: return BTN_RIGHT;

    /* Physical diamond: X=Top(Hat), Y=Left(Snare), B=Bottom(Kick), A=Right(Clap) */
    case SDLK_i: case SDLK_c: return BTN_X;
    case SDLK_j: case SDLK_x: return BTN_Y;
    case SDLK_k: case SDLK_z: case SDLK_SPACE: return BTN_B;
    case SDLK_l: case SDLK_v: return BTN_A;

    /* Shoulder performance FX */
    case SDLK_q: case SDLK_LEFTBRACKET:  return BTN_L1;
    case SDLK_e: case SDLK_RIGHTBRACKET: return BTN_R1;
    case SDLK_1: case SDLK_u: case SDLK_LSHIFT: return BTN_L2;
    case SDLK_3: case SDLK_o: case SDLK_RSHIFT: return BTN_R2;

    /* System / scene buttons */
    case SDLK_TAB:       return BTN_SELECT;
    case SDLK_RETURN:    return BTN_START;
    case SDLK_m: case SDLK_BACKSPACE: return BTN_MENU;
    default: return BTN_COUNT;
    }
}

void input_handle_event(const SDL_Event *e, SDL_Renderer *ren) {
    if (e->type == SDL_CONTROLLERDEVICEADDED || e->type == SDL_JOYDEVICEADDED) {
        open_first_device();
    } else if (e->type == SDL_CONTROLLERDEVICEREMOVED) {
        if (g_pad && e->cdevice.which == g_joy_id) {
            SDL_GameControllerClose(g_pad);
            g_pad = NULL;
            if (!g_joy_owned) g_joy = NULL;
            g_joy_id = -1;
            g_trig_l2 = false;
            g_trig_r2 = false;
            open_first_device();
        }
    } else if (e->type == SDL_JOYDEVICEREMOVED) {
        if (g_joy_owned && g_joy && e->jdevice.which == g_joy_id) {
            SDL_JoystickClose(g_joy);
            g_joy = NULL;
            g_joy_id = -1;
            g_joy_owned = false;
            open_first_device();
        }
    } else if (e->type == SDL_MOUSEWHEEL) {
        int wy = e->wheel.y;
#ifdef SDL_MOUSEWHEEL_FLIPPED
        if (e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) wy = -wy;
#endif
        g_wheel_y += wy;
    } else if (e->type == SDL_KEYDOWN && !e->key.repeat) {
        SDL_Keycode sym = e->key.keysym.sym;
        if (g_text_mode && !g_pad) {
            if (sym == SDLK_BACKSPACE || sym == SDLK_DELETE) {
                g_key_backspace = true;
            } else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                g_key_return = true;
            } else if (sym == SDLK_ESCAPE) {
                g_key_escape = true;
            } else if (sym == SDLK_UP || sym == SDLK_DOWN || sym == SDLK_LEFT || sym == SDLK_RIGHT) {
                BtnId id = map_key_sym(sym);
                if (id < BTN_COUNT) g_event_latched[id] = true;
            } else {
                char ch = 0;
                if (sym >= SDLK_a && sym <= SDLK_z) ch = (char)('A' + (sym - SDLK_a));
                else if (sym >= SDLK_0 && sym <= SDLK_9) ch = (char)('0' + (sym - SDLK_0));
                else if (sym == SDLK_SPACE) ch = ' ';
                else if (sym == SDLK_MINUS || sym == SDLK_KP_MINUS) ch = '-';
                if (ch && g_typed_n < (int)sizeof(g_typed) - 1) {
                    g_typed[g_typed_n++] = ch;
                    g_typed[g_typed_n] = '\0';
                }
            }
        } else {
            /* Desktop Esc asks the app to confirm. A pad's gptokeyb Esc must not. */
            if (sym == SDLK_ESCAPE && !g_pad) g_key_escape = true;
            /* Latch ultra-fast sub-frame key taps so they are never missed between frames */
            BtnId id = map_key_sym(sym);
            if (id < BTN_COUNT) g_event_latched[id] = true;
        }
    } else if (e->type == SDL_MOUSEMOTION && ren) {
        float lx = (float)e->motion.x, ly = (float)e->motion.y;
        SDL_RenderWindowToLogical(ren, e->motion.x, e->motion.y, &lx, &ly);
        g_mouse_lx = (int)lx;
        g_mouse_ly = (int)ly;
    } else if ((e->type == SDL_MOUSEBUTTONDOWN || e->type == SDL_MOUSEBUTTONUP) && ren) {
        float lx = (float)e->button.x, ly = (float)e->button.y;
        SDL_RenderWindowToLogical(ren, e->button.x, e->button.y, &lx, &ly);
        g_mouse_lx = (int)lx;
        g_mouse_ly = (int)ly;
    }
}

static inline bool sc_down(const Uint8 *ks, SDL_Scancode sc) {
    return ks && ks[sc] != 0;
}

/* Digital triggers are 0 or 32767, so this is still instant. A resting
 * analog value in the middle falls through and the button lets go. */
static bool trigger_held(Sint16 v, bool *held) {
    if (*held) {
        if (v < 12000) *held = false;
    } else if (v > 22000) {
        *held = true;
    }
    return *held;
}

void input_update(InputState *in, SDL_Renderer *ren) {
    bool now[BTN_COUNT];
    for (int i = 0; i < BTN_COUNT; i++) {
        /* A latched key is a desktop tap. On device gptokeyb injects the same
         * keys the pad already reports, and a missed keyup pins the button. */
        now[i] = !g_pad && g_event_latched[i];
        g_event_latched[i] = false;
    }

    const Uint8 *ks = SDL_GetKeyboardState(NULL);

    /* Keyboard is desktop-only once a pad is open. PortMaster's gptokeyb
     * mirrors every shoulder and face button into keys; OR-ing that with the
     * controller leaves L2 down when one of the two releases is lost. */
    if (!g_pad && ks) {
        if (g_text_mode) {
            now[BTN_UP]    |= sc_down(ks, SDL_SCANCODE_UP);
            now[BTN_DOWN]  |= sc_down(ks, SDL_SCANCODE_DOWN);
            now[BTN_LEFT]  |= sc_down(ks, SDL_SCANCODE_LEFT);
            now[BTN_RIGHT] |= sc_down(ks, SDL_SCANCODE_RIGHT);
        } else {
            now[BTN_UP]    |= sc_down(ks, SDL_SCANCODE_UP)    || sc_down(ks, SDL_SCANCODE_W);
            now[BTN_DOWN]  |= sc_down(ks, SDL_SCANCODE_DOWN)  || sc_down(ks, SDL_SCANCODE_S);
            now[BTN_LEFT]  |= sc_down(ks, SDL_SCANCODE_LEFT)  || sc_down(ks, SDL_SCANCODE_A);
            now[BTN_RIGHT] |= sc_down(ks, SDL_SCANCODE_RIGHT) || sc_down(ks, SDL_SCANCODE_D);

            now[BTN_X] |= sc_down(ks, SDL_SCANCODE_I) || sc_down(ks, SDL_SCANCODE_C);
            now[BTN_Y] |= sc_down(ks, SDL_SCANCODE_J) || sc_down(ks, SDL_SCANCODE_X);
            now[BTN_B] |= sc_down(ks, SDL_SCANCODE_K) || sc_down(ks, SDL_SCANCODE_Z) || sc_down(ks, SDL_SCANCODE_SPACE);
            now[BTN_A] |= sc_down(ks, SDL_SCANCODE_L) || sc_down(ks, SDL_SCANCODE_V);

            now[BTN_L1] |= sc_down(ks, SDL_SCANCODE_Q) || sc_down(ks, SDL_SCANCODE_LEFTBRACKET);
            now[BTN_R1] |= sc_down(ks, SDL_SCANCODE_E) || sc_down(ks, SDL_SCANCODE_RIGHTBRACKET);
            now[BTN_L2] |= sc_down(ks, SDL_SCANCODE_1) || sc_down(ks, SDL_SCANCODE_U) || sc_down(ks, SDL_SCANCODE_LSHIFT);
            now[BTN_R2] |= sc_down(ks, SDL_SCANCODE_3) || sc_down(ks, SDL_SCANCODE_O) || sc_down(ks, SDL_SCANCODE_RSHIFT);

            now[BTN_SELECT] |= sc_down(ks, SDL_SCANCODE_TAB);
            now[BTN_START]  |= sc_down(ks, SDL_SCANCODE_RETURN);
            now[BTN_MENU]   |= sc_down(ks, SDL_SCANCODE_M) || sc_down(ks, SDL_SCANCODE_BACKSPACE);
        }
    }

    /* SDL GameController (PortMaster / RG35XX+ / RG35XX-2024) */
    if (g_pad) {
        now[BTN_A] |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_A) != 0;
        now[BTN_B] |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_B) != 0;
        now[BTN_X] |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_X) != 0;
        now[BTN_Y] |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_Y) != 0;

        now[BTN_UP]    |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_DPAD_UP) != 0;
        now[BTN_DOWN]  |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN) != 0;
        now[BTN_LEFT]  |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT) != 0;
        now[BTN_RIGHT] |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) != 0;

        /* Analog stick -> D-pad fallback (for RG35XX H or mapped controllers) */
        Sint16 ax = SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_LEFTX);
        Sint16 ay = SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_LEFTY);
        if (ax < -12000) now[BTN_LEFT] = true;
        if (ax >  12000) now[BTN_RIGHT] = true;
        if (ay < -12000) now[BTN_UP] = true;
        if (ay >  12000) now[BTN_DOWN] = true;

        now[BTN_L1] |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_LEFTSHOULDER) != 0;
        now[BTN_R1] |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) != 0;
        now[BTN_SELECT] |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_BACK) != 0;
        now[BTN_START]  |= SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_START) != 0;
        /* Replace (don't OR) so a latched keyboard M from gptokeyb can't double-fire */
        now[BTN_MENU] = SDL_GameControllerGetButton(g_pad, SDL_CONTROLLER_BUTTON_GUIDE) != 0;

        /* Press high, release low. A trigger that rests above a single
         * threshold (common on these handhelds) otherwise holds Build forever. */
        now[BTN_L2] |= trigger_held(SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT), &g_trig_l2);
        now[BTN_R2] |= trigger_held(SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT), &g_trig_r2);
    }

    /* Raw joystick only when it isn't already open as a game controller.
     * Reading both was a second copy of the same buttons and could pin one. */
    if (g_joy && !g_pad) {
        if (SDL_JoystickNumHats(g_joy) > 0) {
            Uint8 hat = SDL_JoystickGetHat(g_joy, 0);
            now[BTN_UP]    |= (hat & SDL_HAT_UP) != 0;
            now[BTN_DOWN]  |= (hat & SDL_HAT_DOWN) != 0;
            now[BTN_LEFT]  |= (hat & SDL_HAT_LEFT) != 0;
            now[BTN_RIGHT] |= (hat & SDL_HAT_RIGHT) != 0;
        }
        int nb = SDL_JoystickNumButtons(g_joy);
        if (nb > 0) now[BTN_B] |= SDL_JoystickGetButton(g_joy, 0) != 0;
        if (nb > 1) now[BTN_A] |= SDL_JoystickGetButton(g_joy, 1) != 0;
        if (nb > 2) now[BTN_Y] |= SDL_JoystickGetButton(g_joy, 2) != 0;
        if (nb > 3) now[BTN_X] |= SDL_JoystickGetButton(g_joy, 3) != 0;
        if (nb > 4) now[BTN_L1] |= SDL_JoystickGetButton(g_joy, 4) != 0;
        if (nb > 5) now[BTN_R1] |= SDL_JoystickGetButton(g_joy, 5) != 0;
        if (nb > 6) now[BTN_L2] |= SDL_JoystickGetButton(g_joy, 6) != 0;
        if (nb > 7) now[BTN_R2] |= SDL_JoystickGetButton(g_joy, 7) != 0;
        if (nb > 8) now[BTN_SELECT] |= SDL_JoystickGetButton(g_joy, 8) != 0;
        if (nb > 9) now[BTN_START]  |= SDL_JoystickGetButton(g_joy, 9) != 0;
        if (nb > 10) now[BTN_MENU]  |= SDL_JoystickGetButton(g_joy, 10) != 0;
    }

#ifdef JAMMR_MIYOO
    miyoo_input_poll(now);
#endif

    /* Mouse state (logical 640x480 coords) */
    int wx = 0, wy = 0;
    Uint32 mb = SDL_GetMouseState(&wx, &wy);
    bool mdown = (mb & SDL_BUTTON(SDL_BUTTON_LEFT)) != 0;
    if (ren && (g_mouse_lx == 0 && g_mouse_ly == 0)) {
        float lx = (float)wx, ly = (float)wy;
        SDL_RenderWindowToLogical(ren, wx, wy, &lx, &ly);
        g_mouse_lx = (int)lx;
        g_mouse_ly = (int)ly;
    }
    in->mouse_down = mdown;
    in->mouse_pressed = mdown && !g_prev_mouse;
    in->mouse_released = !mdown && g_prev_mouse;
    in->mouse_x = g_mouse_lx;
    in->mouse_y = g_mouse_ly;
    in->wheel_y = g_wheel_y;
    g_wheel_y = 0;
    g_prev_mouse = mdown;

    memcpy(in->typed, g_typed, sizeof(in->typed));
    in->typed[sizeof(in->typed) - 1] = '\0';
    g_typed_n = 0;
    g_typed[0] = '\0';
    in->key_backspace = g_key_backspace;
    in->key_return = g_key_return;
    in->key_escape = g_key_escape;
    g_key_backspace = false;
    g_key_return = false;
    g_key_escape = false;

    for (int i = 0; i < BTN_COUNT; i++) {
        in->pressed[i]  = now[i] && !g_prev_down[i];
        in->released[i] = !now[i] && g_prev_down[i];
        in->down[i]     = now[i];
        g_prev_down[i]  = now[i];
    }
}

int input_dpad_degree(const InputState *in) {
    bool u = in->down[BTN_UP];
    bool d = in->down[BTN_DOWN];
    bool l = in->down[BTN_LEFT];
    bool r = in->down[BTN_RIGHT];

    /* Cancel opposing axes cleanly */
    if (u && d) { u = false; d = false; }
    if (l && r) { l = false; r = false; }

    if (d && l) return 1; /* DOWN-LEFT:  2nd */
    if (u && l) return 3; /* UP-LEFT:    4th */
    if (u && r) return 5; /* UP-RIGHT:   7th */
    if (d && r) return 7; /* DOWN-RIGHT: 6th */
    if (d)      return 0; /* DOWN:       Root */
    if (l)      return 2; /* LEFT:       3rd */
    if (u)      return 4; /* UP:         Octave */
    if (r)      return 6; /* RIGHT:      5th */
    return -1;
}

void input_rumble(uint16_t low_freq, uint16_t high_freq, uint32_t ms) {
    if (g_pad) {
        SDL_GameControllerRumble(g_pad, low_freq, high_freq, ms);
    } else if (g_joy) {
        SDL_JoystickRumble(g_joy, low_freq, high_freq, ms);
    }
}
