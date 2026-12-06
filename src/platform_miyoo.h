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

#endif /* JAMMR_MIYOO */
#endif
