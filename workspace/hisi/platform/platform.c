// hisi/platform/platform.c -- KG-NVR2018L (Hi3536Dv100, hifb, 1280x720)
//
// The board's display is brought up by hisi-media / hisi-vo-init; hifb layer0
// is /dev/fb0 at 1280x720x16. SDL owns no window here: this file maps the
// layer, keeps two pages and presents by panning on the panel's vblank.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>

#include "defines.h"
#include "api.h"
#include "utils.h"

#include "platform.h"

#include "hifb.h"

// AVMUTE is applied by hisi-vo-init, which owns /dev/hdmi for the session.
#define AVMUTE_STATE "/run/hisi/vo-avmute"

///////////////////////////////

static SDL_Surface* video = NULL;

// The layer is scanned out as it is drawn unless the virtual screen is taller
// than the visible one and the driver is told which page to show: then the
// page being written is never on screen, and presenting is a pointer change.
static int fb_fd = -1;
static unsigned char* fb_mem = NULL;
static size_t fb_page_bytes = 0;
static int fb_page = 0;              // page being drawn into
static int fb_paged = 0;
static int fb_vblank = 1;            // present on the panel's vblank (default)
static double frame_rate = 60.0;     // core fps, set by minarch after load
static int frame_rate_panel_locked = 1;
static uint64_t frame_period_ns = 16666667ull;
static uint64_t next_ns = 0;

#ifndef FBIOGET_VBLANK_HIFB
#define FBIOGET_VBLANK_HIFB _IO('F', 100)
#endif
static struct fb_var_screeninfo fb_var;
static int fb_core_frame = 0;        // this frame carried a core blit
static int fb_ui_since_core = 1;     // menu/launcher pixels are on the pages
static int fb_need_clear = 2;        // back pages still to blank before display

///////////////////////////////

void PLAT_initInput(void) {
	SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
	// Joystick events must stay enabled: SDL derives controller events from
	// them, so SDL_JoystickEventState(SDL_DISABLE) silences every pad.

	int mapped = SDL_GameControllerAddMappingsFromFile(
		"/usr/share/minui/gamecontrollerdb.txt");
	if (mapped >= 0)
		LOG_info("input: %d controller mappings loaded\n", mapped);
	else
		LOG_info("input: no controller database; SDL's built-in table only\n");

	LOG_info("input: SDL2 controller subsystem up (%d present)\n", SDL_NumJoysticks());
}
void PLAT_quitInput(void) {
}

///////////////////////////////

SDL_Surface* PLAT_initVideo(void) {
	// No SDL video: the layer is ours (mmap, two pages, pan, vblank); the
	// drawing surface is an RGB555 view of the back page.
	SDL_Init(0);

	// Two pages inside the layer's memory, presented by panning (fb_pan_display
	// just points the VO at the other page).  Without this the frame is built on
	// the screen: every blit is visible as it lands, and menus look laboured.
	fb_fd = open("/dev/fb0", O_RDWR);
	if (fb_fd >= 0 && ioctl(fb_fd, FBIOGET_VSCREENINFO, &fb_var) == 0) {
		struct fb_fix_screeninfo fix;
		if (ioctl(fb_fd, FBIOGET_FSCREENINFO, &fix) == 0) {
			struct fb_var_screeninfo two = fb_var;
			size_t page = (size_t)fix.line_length * two.yres;
			two.yres_virtual = two.yres * 2;
			two.yoffset = 0;
			if (ioctl(fb_fd, FBIOPUT_VSCREENINFO, &two) == 0 &&
			    (size_t)fix.smem_len >= page * 2) {
				fb_mem = mmap(NULL, fix.smem_len, PROT_READ | PROT_WRITE,
				              MAP_SHARED, fb_fd, 0);
				if (fb_mem != MAP_FAILED) {
					SDL_Surface* s = SDL_CreateRGBSurfaceFrom(fb_mem,
					        FIXED_WIDTH, FIXED_HEIGHT, FIXED_DEPTH, fix.line_length,
					        0x7c00, 0x03e0, 0x001f, 0);
					if (s) {
						fb_var = two;
						fb_page_bytes = page;
						fb_paged = 1;
						video = s;
					}
				}
			}
		}
	}
	if (!video) {
		LOG_info("video: framebuffer paging unavailable\n");
		return NULL;
	}

	// Present on the panel's vblank by default; MINUI_VBLANK=0 is the escape
	// hatch for A/B against the wall-clock deadline.
	const char* vb = getenv("MINUI_VBLANK");
	if (vb && *vb == '0') fb_vblank = 0;

	LOG_info("video %ix%i %ibpp pitch %i %s%s\n", video->w, video->h,
	         video->format->BitsPerPixel, video->pitch,
	         fb_paged ? "paged" : "single",
	         fb_vblank ? ", vblank present" : "");

	memset(video->pixels, 0, fb_paged ? fb_page_bytes : (size_t)video->pitch * video->h);

	// Always come up undimmed and unblanked: the previous process may have
	// died asleep.
	PLAT_setDim(255);
	PLAT_blank(0);
	return video;
}

void PLAT_quitVideo(void) {
	// the display belongs to the system: leave the layer showing the last frame
}

// Dim the whole layer at scanout: 0 = black, 255 = unchanged. One ioctl, no
// repaint, so it costs nothing per frame.
void PLAT_setDim(int level) {
	if (level < 0) level = 0;
	if (level > 255) level = 255;
	if (fb_fd < 0) return;

	HIFB_ALPHA_S a;
	memset(&a, 0, sizeof(a));
	a.bAlphaEnable = HI_TRUE;
	a.bAlphaChannel = HI_TRUE; // global alpha is applied only when set
	a.u8Alpha0 = 255;
	a.u8Alpha1 = 255;
	a.u8GlobalAlpha = (HI_U8)level;
	if (ioctl(fb_fd, FBIOPUT_ALPHA_HIFB, &a) != 0) {
		static int warned = 0;
		if (!warned) { warned = 1; LOG_info("FBIOPUT_ALPHA_HIFB failed\n"); }
	}
}

// Blank the sink (video and audio) or restore it. The keeper owns the bit and
// applies whatever this file says, so repeating a state is harmless.
void PLAT_blank(int blank) {
	// Write beside it and rename, so the keeper never reads a truncated file.
	char tmp[] = AVMUTE_STATE ".new";
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		static int warned = 0;
		if (!warned) { warned = 1; LOG_info("blank: cannot write %s (keeper running?)\n", AVMUTE_STATE); }
		return;
	}
	char c = blank ? '1' : '0';
	ssize_t n = write(fd, &c, 1);
	(void)n;
	close(fd);
	rename(tmp, AVMUTE_STATE);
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
	uint32_t w = (uint32_t)sw * (uint32_t)n;
	// The destination is the framebuffer: uncached, write-combined memory, fast
	// for sequential stores and very slow to read back.  So expand one row into
	// a cached line, then copy that line into the frame n times.
	static uint16_t line[4096];
	if (w > 4096) {
		for (uint32_t y = 0; y < sh; y++) {
			const uint16_t* s = (const uint16_t*)((const uint8_t*)src + (size_t)y * sp);
			uint16_t* d = (uint16_t*)((uint8_t*)dst + (size_t)(y * n) * dp);
			for (uint32_t x = 0; x < sw; x++) {
				uint16_t v = c565to555(s[x]);
				for (int k = 0; k < n; k++) d[x * n + k] = v;
			}
		}
		return;
	}
	for (uint32_t y = 0; y < sh; y++) {
		const uint16_t* s = (const uint16_t*)((const uint8_t*)src + (size_t)y * sp);
		uint8_t* d = (uint8_t*)dst + (size_t)(y * n) * dp;
		for (uint32_t x = 0; x < sw; x++) {
			uint16_t v = c565to555(s[x]);
			for (int k = 0; k < n; k++) line[x * n + k] = v;
		}
		for (int r = 0; r < n; r++) memcpy(d + (size_t)r * dp, line, (size_t)w * 2);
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
	fb_core_frame = 1;
	if (fb_paged && fb_ui_since_core) {
		// Back in the game: both pages still hold menu pixels where a core frame
		// does not draw.  Blank this page before the blit, and the other one as
		// it rotates in, or the menu shows around the game until a full redraw.
		memset(video->pixels, 0, fb_page_bytes);
		fb_need_clear = 1;
		fb_ui_since_core = 0;
	}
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

static uint64_t monotonic_ns(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void PLAT_setFrameRate(double fps) {
	if (!(fps > 1.0) || fps > 1000.0) fps = 60.0;
	frame_rate = fps;
	frame_period_ns = (uint64_t)(1e9 / fps + 0.5);
	frame_rate_panel_locked = (fps >= 59.0 && fps <= 61.0);
	next_ns = 0;
}

int PLAT_panelPaced(void) {
	return fb_paged && fb_vblank && frame_rate_panel_locked;
}

void PLAT_flip(SDL_Surface* screen, int sync) {
	(void)screen;
	if (!video) return;

	// Frame pacing. 60 Hz-class cores present on the panel's blanking
	// interval; materially different rates (e.g. PAL 50 Hz) use a
	// rate-keyed deadline instead, re-anchoring if more than two periods
	// early or late. GFX_flip clears `sync` after an overrun, so a late
	// frame is presented at once rather than missing a whole period.
	uint64_t period = frame_period_ns;
	if (sync && fb_paged && fb_vblank && frame_rate_panel_locked) {
		if (ioctl(fb_fd, FBIOGET_VBLANK_HIFB)) fb_vblank = 0; // fall back
	}
	else if (sync) {
		uint64_t t = monotonic_ns();
		if (!next_ns || t > next_ns + period * 2 || t + period * 2 < next_ns)
			next_ns = t;
		next_ns += period;
		if (t < next_ns) {
			struct timespec deadline;
			deadline.tv_sec = (time_t)(next_ns / 1000000000ull);
			deadline.tv_nsec = (long)(next_ns % 1000000000ull);
			while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME,
			                       &deadline, NULL) == EINTR) { }
		}
	}

	if (fb_paged) {
		// Show the page just finished, then move to the other one.  Nothing is
		// copied, and the frame that is now on screen is not written again.
		fb_var.yoffset = fb_page * fb_var.yres;
		if (ioctl(fb_fd, FBIOPAN_DISPLAY, &fb_var)) {
			// fall back for the rest of the session rather than tear silently
			fb_paged = 0;
		}
		fb_page ^= 1;
		video->pixels = fb_mem + (size_t)fb_page * fb_page_bytes;

		// Leaving a menu: the pages still hold menu pixels outside the game
		// rectangle, which a core frame does not redraw.
		if (!fb_core_frame) fb_ui_since_core = 1;
		fb_core_frame = 0;
		if (fb_need_clear) {
			memset(video->pixels, 0, fb_page_bytes);
			fb_need_clear--;
		}
	}
}

///////////////////////////////


void PLAT_powerOff(void) {
	LOG_info("power off requested\n");
}


int PLAT_pickSampleRate(int requested, int max) {
	return MIN(requested, max);
}

char* PLAT_getModel(void) {
	return "KG-NVR2018L";
}

int PLAT_isOnline(void) {
	return 0;
}
