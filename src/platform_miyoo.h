/* Miyoo Mini / Mini Plus (OnionOS) backend: software renderer -> /dev/fb0, evdev buttons. */
#ifndef JAMMR_PLATFORM_MIYOO_H
#define JAMMR_PLATFORM_MIYOO_H

#ifdef JAMMR_MIYOO

#include "common.h"
#include <SDL.h>

/* Renders into an off-screen 640x480 surface with SDL's software renderer. */
SDL_Renderer *miyoo_video_init(void);
/* Copies the finished frame to the framebuffer (rotated 180 degrees) and paces the loop. */
void miyoo_present(SDL_Renderer *ren);
void miyoo_video_shutdown(void);

void miyoo_input_init(void);
/* ORs the physical buttons currently held into now[]. */
void miyoo_input_poll(bool now[BTN_COUNT]);
void miyoo_input_shutdown(void);

/* Direct audio out through the firmware's libmi_ao.so on a real-time thread.
 * render() fills frames*2 interleaved float samples; it runs with the audio lock held. */
typedef void (*miyoo_render_fn)(float *out, int frames);
int miyoo_audio_start(miyoo_render_fn render);
void miyoo_audio_stop(void);
void miyoo_audio_lock(void);
void miyoo_audio_unlock(void);
bool miyoo_audio_active(void);

/* load meter shared with the SDL fallback path */
extern volatile Uint64 g_miyoo_audio_busy;
extern volatile Uint64 g_miyoo_audio_frames;

#endif /* JAMMR_MIYOO */
#endif
