/* Fonts, text, hit testing, and the frame. */
#include "viz_internal.h"

/* =========================================================================
 * Palette: warm stone chassis, graphite + bone keys, one signal orange.
 * ========================================================================= */

const SDL_Color C_CHASSIS    = {214, 210, 199, 255};
const SDL_Color C_CHASSIS_HI = {226, 223, 214, 255};
const SDL_Color C_CHASSIS_LO = {196, 191, 179, 255};
const SDL_Color C_SEAM       = {163, 158, 147, 255};
const SDL_Color C_INK        = { 38,  36,  33, 255};
const SDL_Color C_INK_DIM    = {118, 113, 103, 255};
const SDL_Color C_BEZEL      = { 42,  42,  39, 255};
const SDL_Color C_SCREEN     = { 16,  17,  15, 255};
const SDL_Color C_BONE       = {236, 230, 214, 255};
const SDL_Color C_LCD_DIM    = { 74,  70,  62, 255};
const SDL_Color C_LCD_FAINT  = { 36,  35,  31, 255};
const SDL_Color C_ORANGE     = {255,  92,  32, 255};
const SDL_Color C_GRAPHITE   = { 58,  57,  54, 255};
const SDL_Color C_GRAPHITE_HI= { 84,  82,  77, 255};
const SDL_Color C_OCHRE      = {214, 160,  58, 255};
const SDL_Color C_CHALK      = {244, 241, 233, 255};
const SDL_Color C_KEYCAP     = {240, 236, 226, 255};
const SDL_Color C_SHADOW     = {150, 145, 134, 255};
const SDL_Color C_LED_OFF    = {172, 167, 156, 255};

/* =========================================================================
 * Fonts & text cache
 * ========================================================================= */


static TTF_Font *g_fonts[F_COUNT];
static int g_font_ink_mid[F_COUNT];

#define TEXT_CACHE_SIZE 384
typedef struct {
    bool used;
    FontId fid;
    SDL_Color col;
    char text[64];
    SDL_Texture *tex;
    int w, h;
    uint32_t last_frame;
} TextCacheEntry;

static TextCacheEntry g_cache[TEXT_CACHE_SIZE];
static uint32_t g_frame = 1;
float g_t = 0.0f;

static const float COMPASS_ANGLE[8] = {
    90.0f, 135.0f, 180.0f, 225.0f, 270.0f, 315.0f, 0.0f, 45.0f
};


SDL_Color mix(SDL_Color a, SDL_Color b, float t) {
    t = clampf(t, 0.0f, 1.0f);
    SDL_Color o = {
        (Uint8)(a.r + (b.r - a.r) * t),
        (Uint8)(a.g + (b.g - a.g) * t),
        (Uint8)(a.b + (b.b - a.b) * t),
        255
    };
    return o;
}

void set_col(SDL_Renderer *r, SDL_Color c, Uint8 a) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, a);
    /* Opaque draws need no blending; on the software renderer (Miyoo) a
     * blended fill costs a read-modify-write per pixel. Same pixels either way. */
    SDL_SetRenderDrawBlendMode(r, a == 255 ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
}

void rect(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color c, Uint8 a) {
    if (w <= 0 || h <= 0) return;
    set_col(r, c, a);
    SDL_Rect rc = {x, y, w, h};
    SDL_RenderFillRect(r, &rc);
}

void frame(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color c, Uint8 a) {
    set_col(r, c, a);
    SDL_Rect rc = {x, y, w, h};
    SDL_RenderDrawRect(r, &rc);
}

void hline(SDL_Renderer *r, int x0, int x1, int y, SDL_Color c, Uint8 a) {
    set_col(r, c, a);
    SDL_RenderDrawLine(r, x0, y, x1, y);
}

/* Small-radius rounded rect: chamfered corners read as machined edges. */
void cap(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color c) {
    if (w < 4 || h < 4) { rect(r, x, y, w, h, c, 255); return; }
    rect(r, x + 2, y, w - 4, h, c, 255);
    rect(r, x, y + 2, w, h - 4, c, 255);
    rect(r, x + 1, y + 1, 1, 1, c, 255);
    rect(r, x + w - 2, y + 1, 1, 1, c, 255);
    rect(r, x + 1, y + h - 2, 1, 1, c, 255);
    rect(r, x + w - 2, y + h - 2, 1, 1, c, 255);
}

void dot(SDL_Renderer *r, int cx, int cy, int rad, SDL_Color c) {
    set_col(r, c, 255);
    float rf = (float)rad + 0.42f;
    float r2 = rf * rf;
    for (int dy = -rad; dy <= rad; dy++) {
        float d2 = (float)(dy * dy);
        int span = d2 < r2 ? (int)floorf(sqrtf(r2 - d2)) : 0;
        SDL_RenderDrawLine(r, cx - span, cy + dy, cx + span, cy + dy);
    }
}

static TextCacheEntry *text_tex(SDL_Renderer *r, FontId fid, const char *txt, SDL_Color col) {
    if (!txt || !txt[0] || !g_fonts[fid]) return NULL;
    int lru = 0;
    uint32_t oldest = UINT32_MAX;
    for (int i = 0; i < TEXT_CACHE_SIZE; i++) {
        TextCacheEntry *e = &g_cache[i];
        if (e->used) {
            if (e->fid == fid && e->col.r == col.r && e->col.g == col.g && e->col.b == col.b &&
                strncmp(e->text, txt, sizeof(e->text) - 1) == 0) {
                e->last_frame = g_frame;
                return e;
            }
            if (e->last_frame < oldest) { oldest = e->last_frame; lru = i; }
        } else {
            lru = i;
            oldest = 0;
        }
    }
    TextCacheEntry *slot = &g_cache[lru];
    if (slot->used && slot->tex) SDL_DestroyTexture(slot->tex);
    slot->tex = NULL;
    slot->used = false;

    SDL_Color solid = {col.r, col.g, col.b, 255};
    SDL_Surface *surf = TTF_RenderUTF8_Blended(g_fonts[fid], txt, solid);
    if (!surf) return NULL;
    SDL_Texture *tex = SDL_CreateTextureFromSurface(r, surf);
    if (!tex) { SDL_FreeSurface(surf); return NULL; }
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    slot->used = true;
    slot->fid = fid;
    slot->col = solid;
    snprintf(slot->text, sizeof(slot->text), "%s", txt);
    slot->tex = tex;
    slot->w = surf->w;
    slot->h = surf->h;
    slot->last_frame = g_frame;
    SDL_FreeSurface(surf);
    return slot;
}

/* align: 0 left, 1 center, 2 right. y is the top edge, or the vertical center when align == 1. */
int text(SDL_Renderer *r, FontId f, const char *s, int x, int y, SDL_Color c, int align) {
    TextCacheEntry *e = text_tex(r, f, s, c);
    if (!e) return 0;
    SDL_SetTextureAlphaMod(e->tex, 255);
    SDL_Rect d = {x, y, e->w, e->h};
    if (align == 1) { d.x = x - e->w / 2; d.y = y - g_font_ink_mid[f]; }
    if (align == 2) d.x = x - e->w;
    SDL_RenderCopy(r, e->tex, NULL, &d);
    return e->w;
}

/* Always vertically centers the rendered glyph ink at cy; halign: 0 left, 1 center, 2 right. */
int text_vcenter(SDL_Renderer *r, FontId f, const char *s, int x, int cy, SDL_Color c, int halign) {
    TextCacheEntry *e = text_tex(r, f, s, c);
    if (!e) return 0;
    SDL_SetTextureAlphaMod(e->tex, 255);
    SDL_Rect d = {x, cy - g_font_ink_mid[f], e->w, e->h};
    if (halign == 1) d.x = x - e->w / 2;
    else if (halign == 2) d.x = x - e->w;
    SDL_RenderCopy(r, e->tex, NULL, &d);
    return e->w;
}

int text_measure_w(SDL_Renderer *r, FontId f, const char *s) {
    TextCacheEntry *e = text_tex(r, f, s, C_BONE);
    return e ? e->w : 0;
}

static TTF_Font *open_font(const char *dir, const char *file, int pt) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, file);
    TTF_Font *f = TTF_OpenFont(path, pt);
    if (!f) SDL_Log("TTF_OpenFont failed for %s: %s", path, TTF_GetError());
    return f;
}

int viz_init(SDL_Renderer *r, const char *asset_dir) {
    (void)r;
    memset(g_cache, 0, sizeof(g_cache));
    if (TTF_Init() != 0) {
        SDL_Log("TTF_Init: %s", TTF_GetError());
        return -1;
    }
    g_fonts[F_HERO]  = open_font(asset_dir, "Display.ttf", 44);
    g_fonts[F_BRAND] = open_font(asset_dir, "Display.ttf", 20);
    g_fonts[F_VALUE] = open_font(asset_dir, "Display.ttf", 28);
    g_fonts[F_LCD_L] = open_font(asset_dir, "Display.ttf", 15);
    g_fonts[F_LCD]   = open_font(asset_dir, "Body.ttf", 12);
    g_fonts[F_LCD_S] = open_font(asset_dir, "Body.ttf", 10);
    g_fonts[F_KEY]   = open_font(asset_dir, "Display.ttf", 13);
    g_fonts[F_KEY_S] = open_font(asset_dir, "Display.ttf", 11);
    g_fonts[F_SILK]  = open_font(asset_dir, "Display.ttf", 9);
    g_fonts[F_PAD]   = open_font(asset_dir, "Display.ttf", 12);
    for (int i = 0; i < F_COUNT; i++) {
        if (!g_fonts[i]) return -1;
        SDL_Color solid = {255, 255, 255, 255};
        SDL_Surface *sf = TTF_RenderUTF8_Blended(g_fonts[i], "CART08", solid);
        if (sf) {
            int top = sf->h, bot = -1;
            for (int y = 0; y < sf->h; y++) {
                const Uint32 *row = (const Uint32 *)((const Uint8 *)sf->pixels + y * sf->pitch);
                for (int x = 0; x < sf->w; x++) {
                    if ((row[x] >> 24) > 24) {
                        if (y < top) top = y;
                        if (y > bot) bot = y;
                    }
                }
            }
            g_font_ink_mid[i] = (bot >= top) ? (top + bot + 1) / 2 : sf->h / 2;
            SDL_FreeSurface(sf);
        } else {
            g_font_ink_mid[i] = TTF_FontHeight(g_fonts[i]) / 2;
        }
    }
    return 0;
}

void viz_shutdown(void) {
    for (int i = 0; i < TEXT_CACHE_SIZE; i++) {
        if (g_cache[i].used && g_cache[i].tex) SDL_DestroyTexture(g_cache[i].tex);
    }
    memset(g_cache, 0, sizeof(g_cache));
    for (int i = 0; i < F_COUNT; i++) {
        if (g_fonts[i]) TTF_CloseFont(g_fonts[i]);
        g_fonts[i] = NULL;
    }
    TTF_Quit();
}

void viz_update(float dt, const AppState *app) {
    (void)app;
    g_t += dt;
}

/* =========================================================================
 * Geometry & hit-testing
 * ========================================================================= */

void key_rect(int deg, SDL_Rect *out) {
    int d = deg & 7;
    float a = COMPASS_ANGLE[d] * (PI_F / 180.0f);
    bool cardinal = (d % 2) == 0;
    float rad = (float)RING_R;
    int cx = RING_CX + (int)roundf(cosf(a) * rad);
    int cy = RING_CY + (int)roundf(sinf(a) * rad);
    int w = 36;
    int h = cardinal ? 24 : 22;
    out->x = cx - w / 2;
    out->y = cy - h / 2;
    out->w = w;
    out->h = h;
}

/* True RG35XX face diamond: X top, Y left, A right, B bottom */
void pad_rect(PadId id, SDL_Rect *out) {
    int cx = PAD_CX, cy = PAD_CY;
    switch (id) {
    case PAD_ROLL:  cy -= PAD_DY; break; /* X: North */
    case PAD_BREAK: cx -= PAD_DX; break; /* Y: West */
    case PAD_BOOM:  cy += PAD_DY; break; /* B: South */
    case PAD_STAB:
    default:        cx += PAD_DX; break; /* A: East */
    }
    out->x = cx - PAD_W / 2;
    out->y = cy - PAD_H / 2;
    out->w = PAD_W;
    out->h = PAD_H;
}

/* Shoulder 2x2: L1 R1 / L2 R2 */
void fkey_rect(int idx, SDL_Rect *out) {
    int col = (idx == 0 || idx == 1) ? 0 : 1; /* L left, R right */
    int row = (idx == 0 || idx == 2) ? 0 : 1; /* *1 top, *2 bottom */
    out->x = FKEY_X + col * (FKEY_W + FKEY_GAP);
    out->y = FKEY_Y + row * (FKEY_H + FKEY_GAP);
    out->w = FKEY_W;
    out->h = FKEY_H;
}

static bool in_rect(const SDL_Rect *rc, int x, int y) {
    return x >= rc->x && y >= rc->y && x < rc->x + rc->w && y < rc->y + rc->h;
}

int viz_hit_test_wheel(int mx, int my) {
    for (int d = 0; d < 8; d++) {
        SDL_Rect rc;
        key_rect(d, &rc);
        if (in_rect(&rc, mx, my)) return d;
    }
    return -1;
}

int viz_hit_test_drum(int mx, int my) {
    for (int i = 0; i < PAD_COUNT; i++) {
        SDL_Rect rc;
        pad_rect((PadId)i, &rc);
        if (in_rect(&rc, mx, my)) return i;
    }
    return -1;
}

/* fkey grid order on screen: L1, L2, R1, R2 */
int viz_hit_test_fx(int mx, int my) {
    for (int i = 0; i < 4; i++) {
        SDL_Rect rc;
        fkey_rect(i, &rc);
        if (in_rect(&rc, mx, my)) return i;
    }
    return -1;
}

int viz_hit_test_header(const AppState *app, int mx, int my) {
    if (mx < DISP_X || mx >= DISP_X + DISP_W) return -1;
    /* Row 1: cartridge on the left, BPM readout/control on the right. */
    if (my >= PLAY_R1_Y0 && my < PLAY_R1_Y1) return mx < PLAY_CART_X1 ? 0 : 5;
    if (my >= PLAY_R2_Y0 && my < PLAY_R2_Y1) {
        if (mx >= PLAY_BAND_X0) return 2;
        if (mx >= PLAY_KEY_X0 && mx < PLAY_KEY_X1) return 1;
        if (mx < PLAY_SYNTH_X1) return 3;
        return -1;
    }
    /* Compact loop strip opens the looper. The expanded roll is not a button. */
    bool roll = app && (app->loop_ui || app->loop_rec || app->loop_rec_armed);
    if (!roll && my >= PLAY_LOOP_Y0 && my < PLAY_LOOP_Y1) return 4;
    return -1;
}

void viz_draw(SDL_Renderer *r, const AppState *app, const InputState *in) {
    g_frame++;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    if (app->playing && app->cart_edit_open) {
        draw_cart_studio(r, app, in);
        return;
    }
    if (app->playing && app->cart_menu_open) {
        draw_cart_deck(r, app, in);
        return;
    }

    draw_chassis(r, app);

    if (!app->playing) {
        InputState none;
        memset(&none, 0, sizeof(none));
        draw_attract_display(r, app);
        draw_note_ring(r, app, &none, -1);
        draw_fkeys(r, app, &none);
        draw_pads(r, app, &none);
        draw_footer(r, app);
        return;
    }

    if (app->clear_menu_open) draw_clear_menu_display(r, app);
    else if (app->menu_open) draw_menu_display(r, app);
    else draw_display(r, app);
    int held = app->viz.active_note;
    draw_note_ring(r, app, in, held);
    draw_fkeys(r, app, in);
    draw_pads(r, app, in);
    draw_footer(r, app);
}
