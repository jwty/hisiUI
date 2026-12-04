// hisi/platform/platform.c -- KG-NVR2018L (Hi3536Dv100, hifb, 1280x720)
//
// The board's display is brought up by hisi-media / hisi-vo-init; hifb layer0
// is /dev/fb0 at 1280x720x16 and SDL 1.2's fbcon driver drives it without a
// mode change.  So unlike the Allwinner platforms there is no DE/ion/MMIO
// code here and no vendor display layer: init, blit, flip.
//
// Seen working with: SDL 1.2.15 (fbcon, no X11), patched so fbcon does not
// wait for a VT switch (build/patches/sdl-fbcon-no-vt-wait.patch).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

#include "defines.h"
#include "api.h"
#include "utils.h"

#include "platform.h"

///////////////////////////////

static SDL_Surface* video = NULL;

///////////////////////////////

// Input: the pad is a normal SDL joystick; common/api.c's weak PLAT_pollInput
// maps buttons and hats through the JOY_* defines above.
void PLAT_initInput(void) {
	SDL_InitSubSystem(SDL_INIT_JOYSTICK);
	SDL_JoystickEventState(SDL_ENABLE);
	// SDL 1.2 only polls joysticks that were opened, so open every one: the pad
	// may not be index 0 (another device can enumerate first), and this makes
	// a second pad or an injected virtual device usable without a rebuild.
	int n = SDL_NumJoysticks();
	for (int i = 0; i < n; i++) {
		SDL_JoystickOpen(i);
	}
	LOG_info("input: %d joystick(s)\n", n);
}
void PLAT_quitInput(void) {
	// leave the pad open: the emulator opens it again for itself
}

///////////////////////////////

SDL_Surface* PLAT_initVideo(void) {
	SDL_InitSubSystem(SDL_INIT_VIDEO);
	SDL_ShowCursor(0);

	video = SDL_SetVideoMode(FIXED_WIDTH, FIXED_HEIGHT, FIXED_DEPTH, SDL_SWSURFACE);
	if (!video) {
		LOG_info("SDL_SetVideoMode(%ix%i): %s\n", FIXED_WIDTH, FIXED_HEIGHT, SDL_GetError());
		return NULL;
	}
	LOG_info("video %ix%i %ibpp pitch %i\n", video->w, video->h,
	         video->format->BitsPerPixel, video->pitch);

	memset(video->pixels, 0, video->pitch * video->h);
	SDL_Flip(video);
	return video;
}

void PLAT_quitVideo(void) {
	// the display belongs to the system: leave the layer showing the last frame
}

void PLAT_clearVideo(SDL_Surface* screen) {
	SDL_FillRect(screen, NULL, SDL_MapRGB(screen->format, 0, 0, 0));
}

void PLAT_clearAll(void) {
	if (video) PLAT_clearVideo(video);
}

void PLAT_setVsync(int vsync) { (void)vsync; }

SDL_Surface* PLAT_resizeVideo(int w, int h, int pitch) {
	(void)w; (void)h; (void)pitch;
	return video;
}

void PLAT_setVideoScaleClip(int x, int y, int width, int height) {
	(void)x; (void)y; (void)width; (void)height;
}

void PLAT_setNearestNeighbor(int enabled) { (void)enabled; }
void PLAT_setSharpness(int sharpness) { (void)sharpness; }
void PLAT_setEffect(int effect) { (void)effect; }

void PLAT_vsync(int remaining) {
	if (remaining > 0) SDL_Delay(remaining);
}

// Frame scaling for minarch: pick a C scaler for the integer factor minarch
// chose, and blit it into the video surface at the computed offset.  (The NEON
// variants in common/scaler.c are an option once this is measured.)
// Core frames are RGB565; hifb layer0 is ARGB1555 (7c00/03e0/001f).  The stock
// scalers copy 16-bit pixels verbatim, which shifts every colour, so scale with
// the same conversion picoarch's hifb layer uses: keep R and B at 5 bits, drop
// the low bit of green.
static inline uint16_t c565to555(uint16_t p) {
	return (uint16_t)(((p >> 1) & 0x7c00) | ((p >> 1) & 0x03e0) | (p & 0x001f));
}

static int blit_scale = 1;
static int logged_once = 0;

static void blit565to555(const void* src, void* dst, uint32_t sw, uint32_t sh,
                         uint32_t sp, uint32_t dw, uint32_t dh, uint32_t dp) {
	(void)dw; (void)dh;
	int n = blit_scale < 1 ? 1 : blit_scale;
	for (uint32_t y = 0; y < sh; y++) {
		const uint16_t* s = (const uint16_t*)((const uint8_t*)src + (size_t)y * sp);
		uint16_t* d = (uint16_t*)((uint8_t*)dst + (size_t)(y * n) * dp);
		for (uint32_t x = 0; x < sw; x++) {
			uint16_t v = c565to555(s[x]);
			for (int k = 0; k < n; k++) d[x * n + k] = v;
		}
		for (int r = 1; r < n; r++) {
			memcpy((uint8_t*)d + (size_t)r * dp, d, (size_t)sw * n * 2);
		}
	}
}

scaler_t PLAT_getScaler(GFX_Renderer* renderer) {
	if (!logged_once) {
		logged_once = 1;
		LOG_info("scaler: scale=%d src=%dx%d sp=%d dst=%dx%d dp=%d at %d,%d aspect=%.3f\n",
		         renderer->scale, renderer->src_w, renderer->src_h, renderer->src_p,
		         renderer->dst_w, renderer->dst_h, renderer->dst_p,
		         renderer->dst_x, renderer->dst_y, renderer->aspect);
	}
	blit_scale = renderer->scale;
	return blit565to555;
}

void PLAT_blitRenderer(GFX_Renderer* renderer) {
	// Only integer scaling is available here (the scalar C scalers).  The
	// Aspect/Fullscreen modes ask for fractional destination sizes that would
	// overrun the surface, so degrade those to a centred integer fit.
	int sw = renderer->src_w * renderer->scale;
	int sh = renderer->src_h * renderer->scale;
	if (renderer->scale > 0 && (renderer->dst_w != sw || renderer->dst_h != sh)) {
		renderer->dst_x = (video->w - sw) / 2;
		renderer->dst_y = (video->h - sh) / 2;
	}

	void* dst = (char*)renderer->dst + (renderer->dst_y * renderer->dst_p) +
	            (renderer->dst_x * FIXED_BPP);
	((scaler_t)renderer->blit)(renderer->src, dst, renderer->src_w, renderer->src_h,
	                           renderer->src_p, renderer->dst_w, renderer->dst_h,
	                           renderer->dst_p);
}

void PLAT_flip(SDL_Surface* screen, int sync) {
	(void)screen;
	if (!video) return;

	// Frame pacing, same approach as picoarch's hifb layer: a 60 Hz deadline
	// rather than a vsync ioctl.  Without it minarch runs ~105 fps here and
	// saturates the CPU; with it the emulator is held to the panel's refresh.
	static uint64_t next = 0;
	if (sync) {
		struct timespec ts;
		clock_gettime(CLOCK_MONOTONIC, &ts);
		uint64_t t = (uint64_t)ts.tv_sec * 1000000ull + ts.tv_nsec / 1000;
		// Fixed 60 Hz phase: advance the deadline by one period and sleep the
		// remainder, instead of re-anchoring after the sleep (which folds the
		// cost of SDL_Flip into the period and lands at ~50 fps).
		if (!next || t > next + 100000) next = t;
		next += 16666;
		if (t < next) usleep(next - t);
	}

	SDL_Flip(video);
}

///////////////////////////////

// No battery/volume overlay on this board, but PWR_init() blits into whatever
// PLAT_initOverlay() returns, so it cannot be NULL: hand back a scratch
// surface and never show it.
static SDL_Surface* overlay = NULL;

SDL_Surface* PLAT_initOverlay(void) {
	if (!overlay && video) {
		overlay = SDL_CreateRGBSurface(SDL_SWSURFACE, 32, 32,
		                               video->format->BitsPerPixel,
		                               video->format->Rmask, video->format->Gmask,
		                               video->format->Bmask, video->format->Amask);
	}
	return overlay;
}

void PLAT_quitOverlay(void) {
	if (overlay) {
		SDL_FreeSurface(overlay);
		overlay = NULL;
	}
}

void PLAT_enableOverlay(int enable) { (void)enable; }

///////////////////////////////

// No battery, no backlight control, no rumble, no cpufreq policy changes.
void PLAT_getBatteryStatus(int* is_charging, int* charge) {
	*is_charging = 1;
	*charge = 100;
}

void PLAT_enableBacklight(int enable) { (void)enable; }

void PLAT_powerOff(void) {
	LOG_info("power off requested\n");
}

void PLAT_setCPUSpeed(int speed) { (void)speed; }
void PLAT_setRumble(int strength) { (void)strength; }

int PLAT_pickSampleRate(int requested, int max) {
	return MIN(requested, max);
}

char* PLAT_getModel(void) {
	return "KG-NVR2018L";
}

int PLAT_isOnline(void) {
	return 0;
}
