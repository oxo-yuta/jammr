/* Audio device, Engine g, and viz sampling. Mix lives in audio_mix.c; control in audio_control.c. */
#include "audio_internal.h"
#include <stdio.h>

Engine g;

#ifdef JAMMR_MIYOO
#include "platform_miyoo.h"
void lock_audio(void) {
    if (miyoo_audio_active()) miyoo_audio_lock();
    else if (g.dev) SDL_LockAudioDevice(g.dev);
}
void unlock_audio(void) {
    if (miyoo_audio_active()) miyoo_audio_unlock();
    else if (g.dev) SDL_UnlockAudioDevice(g.dev);
}
static void miyoo_render(float *out, int frames) {
    sdl_audio_cb(NULL, (Uint8 *)out, frames * (int)(sizeof(float) * 2));
}
#else
void lock_audio(void) { if (g.dev) SDL_LockAudioDevice(g.dev); }
void unlock_audio(void) { if (g.dev) SDL_UnlockAudioDevice(g.dev); }
#endif

#ifdef JAMMR_MIYOO
/* The Miyoo SDL2 audio driver always plays 16-bit PCM and never reports a
 * different format back, so a float stream is played as noise (and overruns
 * its mix buffer). Open the device as S16 and convert here. */
#define MIYOO_CHUNK 1024
static float g_miyoo_fbuf[MIYOO_CHUNK * 2];
static void miyoo_s16_cb(void *userdata, Uint8 *stream, int len) {
    Uint64 t0 = SDL_GetPerformanceCounter();
    Sint16 *out = (Sint16 *)stream;
    int frames = len / (int)(sizeof(Sint16) * 2);
    while (frames > 0) {
        int n = frames > MIYOO_CHUNK ? MIYOO_CHUNK : frames;
        sdl_audio_cb(userdata, (Uint8 *)g_miyoo_fbuf, n * (int)(sizeof(float) * 2));
        for (int k = 0; k < n * 2; k++) {
            float v = g_miyoo_fbuf[k];
            if (v > 1.0f) v = 1.0f;
            if (v < -1.0f) v = -1.0f;
            out[k] = (Sint16)(v * 32767.0f);
        }
        out += n * 2;
        frames -= n;
    }
    g_miyoo_audio_busy += SDL_GetPerformanceCounter() - t0;
    g_miyoo_audio_frames += (Uint64)(len / (int)(sizeof(Sint16) * 2));
}
#endif

int audio_init(AppState *app) {
    memset(&g, 0, sizeof(g));
    g.app = app;
    g.rng = 0xCAFEBABEu;
    cart_store_init();
    g.cart_id = app ? app->cart_id : 0;
    if (!audio_cart_valid(g.cart_id)) g.cart_id = 0;
    g.engine = app ? app->synth_engine : SYNTH_JUNO;
    g.key = app ? app->key : KEY_F;
    g.backing = app ? app->backing : BACKING_FULL;
    g.bpm = audio_cart_bpm(g.cart_id);
    g.swing = audio_cart_swing(g.cart_id);
    if (app && !app->master_muted && app->master_vol <= 0.0f) app->master_vol = 1.0f;
    if (app && app->loop_bars != 2 && app->loop_bars != 4 && app->loop_bars != 8) app->loop_bars = 4;
    g.master_vol = app ? (app->master_muted ? 0.0f : clampf(app->master_vol, 0.0f, 1.0f)) : 1.0f;
    g.metronome = app ? app->metronome : METRO_OFF;
    g.loop_steps = app ? (app->loop_bars * 16) : LOOP_STEPS;
    g.dpad_degree = -1;
    g.last_step = -1;
    g.smooth_filter = 0.15f;
    g.tape_speed = 1.0f;
    g.tape_fade = 1.0f;
    g.pitch_mul = 1.0f;
    g.gate_env = 1.0f;
    g.lead.echo_amt = g.harm.echo_amt = -1.0f;
    g.pbass.echo_amt = -1.0f;
    g.pbass.wob_override = -1.0f;
    g.bass.wob_override = -1.0f;
    g.seq_chord_root = -99;
    g.rand_fill_bar = -1;
    g.rand_fill_pick = FILL_CLUB_ROLL;
    g.stab.echo_amt = 0.0f;
    g.player_bass_active = false;
    g.since_player_bass = 100.0f;
    g.since_player_chord = 100.0f;
    g.player_root = -1;
    g.pbass_style = -1;
    g.chord_style = CHORD_STAB;
    g.rec_track = -1;
    g.rec_pad = -1;
    for (int t = 0; t < LOOPTRK_COUNT; t++) {
        for (int s = 0; s < LOOP_STEPS_MAX; s++) g.trk[t][s].idx = -1;
    }

    if (SDL_getenv("JAMMR_OFFLINE")) return 0;

#ifdef JAMMR_MIYOO
    if (!SDL_getenv("JAMMR_SDL_AUDIO") && miyoo_audio_start(miyoo_render) == 0) return 0;
    fprintf(stderr, "miyoo: falling back to SDL audio\n");
#endif
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = SAMPLE_RATE;
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = AUDIO_SAMPLES;
#ifdef JAMMR_MIYOO
    want.format = AUDIO_S16SYS;
    /* The Miyoo audio driver needs a bigger period than desktop SDL. */
    {
        const char *as = SDL_getenv("JAMMR_AUDIO_SAMPLES");
        int n = as ? SDL_atoi(as) : 1024;
        if (n < 256) n = 256;
        if (n > 4096) n = 4096;
        want.samples = (Uint16)n;
    }
#endif
#ifdef JAMMR_MIYOO
    want.callback = miyoo_s16_cb;
#else
    want.callback = sdl_audio_cb;
#endif
    g.dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
#ifdef JAMMR_MIYOO
    if (g.dev) fprintf(stderr, "miyoo: audio %d Hz, %d ch, %d samples, fmt 0x%x\n", have.freq, have.channels, have.samples, have.format);
#endif
    if (!g.dev) {
        SDL_Log("Audio device unavailable: %s", SDL_GetError());
        return 0;
    }
    SDL_PauseAudioDevice(g.dev, 0);
    return 0;
}

void audio_shutdown(void) {
#ifdef JAMMR_MIYOO
    miyoo_audio_stop();
#endif
    if (g.dev) {
        SDL_CloseAudioDevice(g.dev);
        g.dev = 0;
    }
    cart_store_shutdown();
}

void audio_sample_viz(VizSnapshot *out) {
    lock_audio();
    for (int d = 0; d < DRUM_COUNT; d++) out->drums[d] = clampf(g.viz_drums[d], 0.0f, 1.0f);
    for (int p = 0; p < PAD_COUNT; p++) out->pads[p] = clampf(g.viz_pads[p], 0.0f, 1.0f);
    out->breakdown_amt = clampf(g.smooth_break * 1.2f, 0.0f, 1.0f);
    out->roll_amt = g.rolling ? fmaxf(g.roll_amt, 0.02f) : 0.0f;
    out->roll_div = g.rolling ? g.roll_div : 0;
    for (int n = 0; n < 8; n++) out->notes[n] = clampf(g.viz_notes[n], 0.0f, 1.0f);
    out->chord_flash = clampf(g.viz_chord, 0.0f, 1.0f);
    out->bass_energy = clampf(g.viz_bass, 0.0f, 1.0f);
    out->beat_phase = (float)(g.beats - floor(g.beats));
    int st = g.last_step < 0 ? 0 : g.last_step;
    int lsteps = (g.loop_steps == 32 || g.loop_steps == 64 || g.loop_steps == 128) ? g.loop_steps : LOOP_STEPS;
    out->loop_steps = lsteps;
    out->step32 = st & (lsteps - 1);
    out->song_step = st & 255;
    out->bar_in_phrase = (st >> 4) & 7;
    {
        const Cartridge *fc = cart_active();
        bool sk = (fc->kit_extra == KIT_EXTRA_NONE) && fc->soft_hats && !fc->break_drums;
        bool brk = (fc->kit_extra == KIT_EXTRA_NONE) && fc->break_drums;
        int ef = fc->fill_mode;
        if (ef == FILL_AUTO) ef = (sk || brk) ? FILL_OFF : FILL_CLUB_ROLL;
        int bar16 = (st >> 4) & 15;
        uint8_t fmask = 0, bmask = 0;
        if (ef != FILL_OFF) {
            switch (fc->fill_interval) {
            case FILL_INT_8_ONLY:
                fmask = (1u << 7);
                bmask = (1u << 7);
                break;
            case FILL_INT_4_ALL:
                fmask = (1u << 3) | (1u << 7);
                bmask = (1u << 3) | (1u << 7);
                break;
            case FILL_INT_16:
                fmask = (1u << 7);
                bmask = (bar16 >= 8) ? (1u << 7) : 0;
                break;
            case FILL_INT_4_8:
            default:
                fmask = (1u << 3) | (1u << 7);
                bmask = (1u << 7);
                break;
            }
        }
        out->fill_bar_mask = fmask;
        out->fill_big_mask = bmask;
    }
    out->in_fill = g.in_fill;
    out->chord_idx = g.chord_slot & 7;
    out->active_note = g.dpad_degree;
    out->active_midi = (g.lead.active && g.lead.env > 0.05f) ? g.lead.midi : -1;
    if (g.dpad_mode == DPAD_BASS) out->active_midi = (g.pbass.env > 0.05f) ? g.pbass_midi : -1;
    out->pbass_style = pbass_style_now();
    out->chord_style = (g.chord_style >= 0 && g.chord_style < CHORD_STYLE_COUNT) ? g.chord_style : 0;
    out->synth_engine = g.engine;
    out->drop_in = g.drop_pending ? (float)fmax(0.0, g.drop_at - g.beats) : -1.0f;
    out->rewinding = g.rewinding;
    out->filter_cutoff = clampf(g.smooth_filter, 0.0f, 1.0f);
    out->riser_amt = clampf(g.smooth_riser, 0.0f, 1.0f);
    out->tape_speed = g.tape_engaged ? g.tape_speed : 1.0f;
    out->vu_l = clampf(g.vu_l * 1.25f, 0.0f, 1.0f);
    out->vu_r = clampf(g.vu_r * 1.25f, 0.0f, 1.0f);
    for (int s = 0; s < 4; s++) out->stem_vu[s] = clampf(g.stem_vu[s], 0.0f, 1.0f);
    out->drop_flash = clampf(g.viz_drop_flash, 0.0f, 1.0f);
    out->drop_punch = g.drop_punch_event;
    g.drop_punch_event = false;
    out->loop_rec_live = g.loop_rec;
    out->undo_depth = g.undo_n;
    if (g.loop_rec_arm) out->rec_in = (float)fmax(0.0, g.rec_arm_at - g.beats);
    else out->rec_in = -1.0f;

    bool drums = false;
    for (int i = 0; i < LOOP_STEPS_MAX; i++) {
        if (i < lsteps) {
            out->loop_drums[i] = g.loop_drums[i];
            out->loop_stab_len[i] = g.loop_stab_len[i];
            out->loop_boom_len[i] = g.loop_boom_len[i];
            if (g.loop_drums[i]) drums = true;
            for (int t = 0; t < LOOPTRK_COUNT; t++) {
                out->loop_notes[t][i] = g.trk[t][i].idx;
                out->loop_lens[t][i] = g.trk[t][i].len;
            }
        } else {
            out->loop_drums[i] = 0;
            out->loop_stab_len[i] = 0;
            out->loop_boom_len[i] = 0;
            for (int t = 0; t < LOOPTRK_COUNT; t++) {
                out->loop_notes[t][i] = -1;
                out->loop_lens[t][i] = 0;
            }
        }
    }
    out->loop_drums_has = drums;
    bool any = drums;
    for (int t = 0; t < LOOPTRK_COUNT; t++) {
        out->loop_track_has[t] = g.trk_has[t];
        any = any || g.trk_has[t];
    }
    out->loop_has_data = any;
    out->loop_last_part = peek_last_loop_part();
    out->player_chord = g.player_root;
    out->player_chord_name[0] = '\0';
    if (g.player_root >= 0) chord_name_for_root_cart(g.cart_id, g.key, g.player_root, out->player_chord_name, 12);
    out->band_bass_replaced = band_bass_replaced() && g.backing == BACKING_FULL;

    ScaleId sc = cart_active()->scale_id;
    int root = harmony_root();
    int pcs[4];
    for (int k = 0; k < 4; k++) pcs[k] = scale_semi(sc, root + 2 * k) % 12;
    uint8_t mask = 0;
    for (int d = 0; d < 8; d++) {
        int pc = scale_semi(sc, COMPASS_IDX[d]) % 12;
        for (int k = 0; k < 4; k++) {
            if (pcs[k] == pc) mask |= (uint8_t)(1u << d);
        }
    }
    out->chord_tone_mask = mask;

    for (int i = 0; i < SCOPE_SAMPLES; i++) {
        int idx = (g.scope_w + i) & (SCOPE_SAMPLES - 1);
        out->scope_l[i] = g.scope_l[idx];
        out->scope_r[i] = g.scope_r[idx];
    }
    unlock_audio();
}

void audio_render_frames_offline(float *interleaved_stereo, int frames) {
    lock_audio();
    render_engine_frames(interleaved_stereo, frames);
    unlock_audio();
}
