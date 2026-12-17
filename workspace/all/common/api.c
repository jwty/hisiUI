#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>

#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>


#include "defines.h"
#include "api.h"
#include "utils.h"

///////////////////////////////

void LOG_note(int level, const char* fmt, ...) {
	char buf[1024] = {0};
	va_list args;
	va_start(args, fmt);
	vsnprintf(buf, sizeof(buf), fmt, args);
	va_end(args);
	switch(level) {
#ifdef DEBUG
	case LOG_DEBUG:
		printf("[DEBUG] %s", buf);
		break;
#endif
	case LOG_INFO:
		printf("[INFO] %s", buf);
		break;
	case LOG_WARN:
		fprintf(stderr, "[WARN] %s", buf);
		break;
	case LOG_ERROR:
		fprintf(stderr, "[ERROR] %s", buf);
		break;
	default:
		break;
	}
	fflush(stdout);
}

///////////////////////////////

uint32_t RGB_WHITE;
uint32_t RGB_BLACK;
uint32_t RGB_LIGHT_GRAY;
uint32_t RGB_GRAY;
uint32_t RGB_DARK_GRAY;

static struct GFX_Context {
	SDL_Surface* screen;
	SDL_Surface* assets;

	int mode;
	int vsync;
} gfx;

static SDL_Rect asset_rects[ASSET_COUNT];
static uint32_t asset_rgbs[ASSET_COLORS];
GFX_Fonts font;

///////////////////////////////

static struct PWR_Context {
	int initialized;
	int can_poweroff;
} pwr = {0};

///////////////////////////////

static int _;

SDL_Surface* GFX_init(int mode) {
	// TODO: this doesn't really belong here...
	// tried adding to PWR_init() but that was no good (not sure why)
	PLAT_initLid();
	
	gfx.screen = PLAT_initVideo();
	gfx.vsync = VSYNC_STRICT;
	gfx.mode = mode;
	
	RGB_WHITE		= SDL_MapRGB(gfx.screen->format, TRIAD_WHITE);
	RGB_BLACK		= SDL_MapRGB(gfx.screen->format, TRIAD_BLACK);
	RGB_LIGHT_GRAY	= SDL_MapRGB(gfx.screen->format, TRIAD_LIGHT_GRAY);
	RGB_GRAY		= SDL_MapRGB(gfx.screen->format, TRIAD_GRAY);
	RGB_DARK_GRAY	= SDL_MapRGB(gfx.screen->format, TRIAD_DARK_GRAY);
	
	asset_rgbs[ASSET_WHITE_PILL]	= RGB_WHITE;
	asset_rgbs[ASSET_BLACK_PILL]	= RGB_BLACK;
	asset_rgbs[ASSET_DARK_GRAY_PILL]= RGB_DARK_GRAY;
	asset_rgbs[ASSET_OPTION]		= RGB_DARK_GRAY;
	asset_rgbs[ASSET_BUTTON]		= RGB_WHITE;
	asset_rgbs[ASSET_PAGE_BG]		= RGB_WHITE;
	asset_rgbs[ASSET_STATE_BG]		= RGB_WHITE;
	asset_rgbs[ASSET_PAGE]			= RGB_BLACK;
	asset_rgbs[ASSET_BAR]			= RGB_WHITE;
	asset_rgbs[ASSET_BAR_BG]		= RGB_BLACK;
	asset_rgbs[ASSET_BAR_BG_MENU]	= RGB_DARK_GRAY;
	asset_rgbs[ASSET_UNDERLINE]		= RGB_GRAY;
	asset_rgbs[ASSET_DOT]			= RGB_LIGHT_GRAY;
	asset_rgbs[ASSET_HOLE]			= RGB_BLACK;
	
	asset_rects[ASSET_WHITE_PILL]		= (SDL_Rect){SCALE4( 1, 1,30,30)};
	asset_rects[ASSET_BLACK_PILL]		= (SDL_Rect){SCALE4(33, 1,30,30)};
	asset_rects[ASSET_DARK_GRAY_PILL]	= (SDL_Rect){SCALE4(65, 1,30,30)};
	asset_rects[ASSET_OPTION]			= (SDL_Rect){SCALE4(97, 1,20,20)};
	asset_rects[ASSET_BUTTON]			= (SDL_Rect){SCALE4( 1,33,20,20)};
	asset_rects[ASSET_PAGE_BG]			= (SDL_Rect){SCALE4(64,33,15,15)};
	asset_rects[ASSET_STATE_BG]			= (SDL_Rect){SCALE4(23,54, 8, 8)};
	asset_rects[ASSET_PAGE]				= (SDL_Rect){SCALE4(39,54, 6, 6)};
	asset_rects[ASSET_BAR]				= (SDL_Rect){SCALE4(33,58, 4, 4)};
	asset_rects[ASSET_BAR_BG]			= (SDL_Rect){SCALE4(15,55, 4, 4)};
	asset_rects[ASSET_BAR_BG_MENU]		= (SDL_Rect){SCALE4(85,56, 4, 4)};
	asset_rects[ASSET_UNDERLINE]		= (SDL_Rect){SCALE4(85,51, 3, 3)};
	asset_rects[ASSET_DOT]				= (SDL_Rect){SCALE4(33,54, 2, 2)};
	asset_rects[ASSET_BRIGHTNESS]		= (SDL_Rect){SCALE4(23,33,19,19)};
	asset_rects[ASSET_VOLUME_MUTE]		= (SDL_Rect){SCALE4(44,33,10,16)};
	asset_rects[ASSET_VOLUME]			= (SDL_Rect){SCALE4(44,33,18,16)};
	asset_rects[ASSET_BATTERY]			= (SDL_Rect){SCALE4(47,51,17,10)};
	asset_rects[ASSET_BATTERY_LOW]		= (SDL_Rect){SCALE4(66,51,17,10)};
	asset_rects[ASSET_BATTERY_FILL]		= (SDL_Rect){SCALE4(81,33,12, 6)};
	asset_rects[ASSET_BATTERY_FILL_LOW]	= (SDL_Rect){SCALE4( 1,55,12, 6)};
	asset_rects[ASSET_BATTERY_BOLT]		= (SDL_Rect){SCALE4(81,41,12, 6)};
	asset_rects[ASSET_SCROLL_UP]		= (SDL_Rect){SCALE4(97,23,24, 6)};
	asset_rects[ASSET_SCROLL_DOWN]		= (SDL_Rect){SCALE4(97,31,24, 6)};
	asset_rects[ASSET_WIFI]				= (SDL_Rect){SCALE4(95,39,14,10)};
	asset_rects[ASSET_HOLE]				= (SDL_Rect){SCALE4( 1,63,20,20)};
	
	char asset_path[MAX_PATH];
	sprintf(asset_path, RES_PATH "/assets@%ix.png", FIXED_SCALE);
	if (!exists(asset_path)) LOG_info("missing assets, you're about to segfault dummy!\n");
	gfx.assets = IMG_Load(asset_path);
	
	TTF_Init();
	font.large 	= TTF_OpenFont(FONT_PATH, SCALE1(FONT_LARGE));
	font.medium = TTF_OpenFont(FONT_PATH, SCALE1(FONT_MEDIUM));
	font.small 	= TTF_OpenFont(FONT_PATH, SCALE1(FONT_SMALL));
	font.tiny 	= TTF_OpenFont(FONT_PATH, SCALE1(FONT_TINY));
	
	TTF_SetFontStyle(font.large, TTF_STYLE_BOLD);
	TTF_SetFontStyle(font.medium, TTF_STYLE_BOLD);
	TTF_SetFontStyle(font.small, TTF_STYLE_BOLD);
	TTF_SetFontStyle(font.tiny, TTF_STYLE_BOLD);
	
	return gfx.screen;
}
void GFX_quit(void) {
	TTF_CloseFont(font.large);
	TTF_CloseFont(font.medium);
	TTF_CloseFont(font.small);
	TTF_CloseFont(font.tiny);
	
	SDL_FreeSurface(gfx.assets);
	
	GFX_freeAAScaler();
	
	GFX_clearAll();

	PLAT_quitVideo();
}

void GFX_setMode(int mode) {
	gfx.mode = mode;
}
int GFX_getVsync(void) {
	return gfx.vsync;
}
void GFX_setVsync(int vsync) {
	PLAT_setVsync(vsync);
	gfx.vsync = vsync;
}


static int frame_budget = 17; // ms, derived from core fps by GFX_setFrameRate
static uint32_t frame_start = 0;

void GFX_setFrameRate(double fps) {
	if (!(fps > 1.0) || fps > 1000.0) fps = 60.0;
	double period_ms = 1000.0 / fps;
	int budget = (int)period_ms;
	if ((double)budget < period_ms) budget++;
	frame_budget = budget < 1 ? 1 : budget;
	PLAT_setFrameRate(fps);
}

// Liveness beacon for the supervisor: the main loop is the only proof that the
// app is still making progress, so this is the single writer. One update per
// second; a stale file means "restart the frontend".
#define HB_PATH RUN_PATH "/hb"
static uint32_t hb_last;
static void HB_tick(void) {
	uint32_t now = SDL_GetTicks();
	if (now - hb_last < 1000) {
		return;
	}
	hb_last = now;
	// The supervisor creates the file; recreate it if it vanished, so a trimmed
	// tmpfs cannot look like a hung app.
	if (utimensat(AT_FDCWD, HB_PATH, NULL, 0) == 0) {
		return;
	}
	int fd = open(HB_PATH, O_WRONLY | O_CREAT, 0644);
	if (fd >= 0) {
		ssize_t n = write(fd, "x", 1);
		(void)n;
		close(fd);
	}
}

static void GFX_dimTick(void);

void GFX_startFrame(void) {
	frame_start = SDL_GetTicks();
	HB_tick();
	GFX_dimTick();
}

// Dim an ARGB1555 pixel by amount/32 (32 = unchanged). Shared by the menu LUT
// builder and any surface dimming; never use a per-pixel loop like this on the
// framebuffer itself -- write-combined reads make it ~2 orders slower.
uint16_t GFX_dim555(uint16_t v, int amount)
{
	if (amount >= 32) return v;
	unsigned r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
	r = (unsigned)(r * amount) >> 5;
	g = (unsigned)(g * amount) >> 5;
	b = (unsigned)(b * amount) >> 5;
	return (uint16_t)((r << 10) | (g << 5) | b);
}

FALLBACK_IMPLEMENTATION void PLAT_setDim(int level) { (void)level; }
FALLBACK_IMPLEMENTATION void PLAT_blank(int blank) { (void)blank; }

// Paint black before muting: a sink may latch the last frame while blanked, so
// the frame it keeps must be black and not whatever happened to be on screen.
void GFX_blankSink(SDL_Surface* screen) {
	GFX_clear(screen);
	GFX_flip(screen);
	PLAT_blank(1);
}

// Layer dim, stepped once per frame from GFX_startFrame(): a ramp never blocks
// the caller, so input stays live through the fade and a game keeps running.
static int dim_level = 255;
static int dim_target = 255;
static int dim_step = 0;

void GFX_dimJump(int level) {
	if (level < 0) level = 0;
	if (level > 255) level = 255;
	dim_level = dim_target = level;
	dim_step = 0;
	PLAT_setDim(dim_level);
}
void GFX_dimTo(int level, int ms) {
	if (level < 0) level = 0;
	if (level > 255) level = 255;
	dim_target = level;
	int delta = dim_target - dim_level;
	if (delta == 0) { dim_step = 0; return; }
	int steps = ms / 16;
	if (steps < 1) steps = 1;
	dim_step = delta / steps;
	if (dim_step == 0) dim_step = delta > 0 ? 1 : -1;
}
static void GFX_dimTick(void) {
	if (!dim_step) return;
	dim_level += dim_step;
	if ((dim_step > 0 && dim_level >= dim_target) ||
	    (dim_step < 0 && dim_level <= dim_target)) {
		dim_level = dim_target;
		dim_step = 0;
	}
	PLAT_setDim(dim_level);
}
void GFX_flip(SDL_Surface* screen) {
	int should_vsync = (gfx.vsync!=VSYNC_OFF && (gfx.vsync==VSYNC_STRICT || frame_start==0 || SDL_GetTicks()-frame_start<frame_budget));
	PLAT_flip(screen, should_vsync);
}
void GFX_sync(void) {
	uint32_t frame_duration = SDL_GetTicks() - frame_start;
	if (gfx.vsync!=VSYNC_OFF) {
		// this limiting condition helps SuperFX chip games
		if (gfx.vsync==VSYNC_STRICT || frame_start==0 || frame_duration<frame_budget) { // only wait if we're under frame budget
			PLAT_vsync(frame_budget-frame_duration);
		}
	}
	else {
		if (frame_duration<frame_budget) SDL_Delay(frame_budget-frame_duration);
	}
}

FALLBACK_IMPLEMENTATION int PLAT_supportsOverscan(void) { return 0; }
FALLBACK_IMPLEMENTATION void PLAT_setEffectColor(int next_color) { }

static int GFX_truncateTextEx(TTF_Font* font, const char* in_name, char* out_name, int max_width, int padding, int* truncated) {
	int text_width;
	size_t len = strlen(in_name);
	size_t keep = len; // bytes of in_name before the ellipsis
	if (truncated) *truncated = 0;

	strcpy(out_name, in_name);
	TTF_SizeUTF8(font, out_name, &text_width, NULL);
	text_width += padding;

	while (text_width>max_width && keep>0) {
		// step back one UTF-8 codepoint (lead byte including its
		// continuations) so the cut never lands mid-character
		size_t next = keep - 1;
		while (next>0 && (in_name[next] & 0xC0)==0x80) next--;
		keep = next;

		// the ellipsis has to fit in the space the dropped bytes freed,
		// which keeps the result no longer than the input (wrapText copies
		// the result back over its own buffer)
		if (keep+3>len) continue;

		memcpy(out_name, in_name, keep);
		memcpy(out_name + keep, "...", 4);
		TTF_SizeUTF8(font, out_name, &text_width, NULL);
		text_width += padding;
	}

	if (truncated && keep < len) *truncated = 1;
	return text_width;
}
int GFX_truncateText(TTF_Font* font, const char* in_name, char* out_name, int max_width, int padding) {
	return GFX_truncateTextEx(font, in_name, out_name, max_width, padding, NULL);
}
static int GFX_wrapTextEx(TTF_Font* font, char* str, int max_width, int max_lines, int* truncated);

char* GFX_wrapDescription(TTF_Font* font, const char* desc, int max_width, int max_lines, int* truncated) {
	if (!desc) return NULL;
	if (truncated) *truncated = 0;
	char* text = calloc(1, strlen(desc) + 1);
	if (!text) return NULL;
	strcpy(text, desc);
	char* brk = strchr(text, '\n');
	if (!brk) {
		GFX_wrapTextEx(font, text, max_width, max_lines, truncated);
		return text;
	}
	*brk = '\0';
	char* rest = brk + 1;
	for (char* p=rest; *p; p++) if (*p=='\n') *p=' ';
	int cut = 0;
	GFX_wrapTextEx(font, text, max_width, max_lines, &cut);
	int used = 1;
	for (char* p=text; *p; p++) if (*p=='\n') used++;
	if (used < max_lines) {
		int cut2 = 0;
		GFX_wrapTextEx(font, rest, max_width, max_lines - used, &cut2);
		if (cut2) cut = 1;
		char* joined = calloc(1, strlen(text) + strlen(rest) + 2);
		if (joined) {
			sprintf(joined, "%s\n%s", text, rest);
			free(text);
			text = joined;
		}
	}
	else if (*rest) {
		cut = 1; // the rest was not appended
	}
	if (truncated && cut) *truncated = 1;
	return text;
}

static int GFX_wrapTextEx(TTF_Font* font, char* str, int max_width, int max_lines, int* truncated) {
	if (!str) return 0;
	if (truncated) *truncated = 0;
	
	int line_width;
	int max_line_width = 0;
	char* line = str;
	// Size from the input: a screen-wide line of multibyte text can exceed
	// MAX_PATH.
	char* buffer = malloc(strlen(str) + 8);
	if (!buffer) return 0;
	
	TTF_SizeUTF8(font, line, &line_width, NULL);
	if (line_width<=max_width) {
		line_width = GFX_truncateTextEx(font,line,buffer,max_width,0,truncated);
		strcpy(line,buffer);
		free(buffer);
		return line_width;
	}
	
	char* prev = NULL;
	char* tmp = line;
	int lines = 1;
	int i = 0;
	while (!max_lines || lines<max_lines) {
		tmp = strchr(tmp, ' ');
		if (!tmp) {
			if (prev) {
				TTF_SizeUTF8(font, line, &line_width, NULL);
				if (line_width>=max_width) {
					if (line_width>max_line_width) max_line_width = line_width;
					prev[0] = '\n';
					line = prev + 1;
				}
			}
			break;
		}
		tmp[0] = '\0';
		
		TTF_SizeUTF8(font, line, &line_width, NULL);

		if (line_width>=max_width) { // wrap
			if (line_width>max_line_width) max_line_width = line_width;
			tmp[0] = ' ';
			if (prev) { // break at the previous space
				prev[0] = '\n';
				line = prev + 1;
			}
			else { // no space fits yet (first word is wider than the line)
				tmp[0] = '\n';
				line = tmp + 1;
			}
			prev = NULL; // the new line has no known break point yet
			tmp += 1;
			lines += 1;
		}
		else { // continue
			tmp[0] = ' ';
			prev = tmp;
			tmp += 1;
		}
		i += 1;
	}
	
	int cut = 0;
	line_width = GFX_truncateTextEx(font,line,buffer,max_width,0,&cut);
	if (truncated && cut) *truncated = 1;
	strcpy(line,buffer);
	
	if (line_width>max_line_width) max_line_width = line_width;
	free(buffer);
	return max_line_width;
}
int GFX_wrapText(TTF_Font* font, char* str, int max_width, int max_lines) {
	return GFX_wrapTextEx(font, str, max_width, max_lines, NULL);
}

///////////////////////////////

// scale_blend (and supporting logic) from picoarch

struct blend_args {
	int w_ratio_in;
	int w_ratio_out;
	uint16_t w_bp[2];
	int h_ratio_in;
	int h_ratio_out;
	uint16_t h_bp[2];
	uint16_t *blend_line;
} blend_args;

#if __ARM_ARCH >= 5
static inline uint32_t average16(uint32_t c1, uint32_t c2) {
	uint32_t ret, lowbits = 0x0821;
	asm ("eor %0, %2, %3\r\n"
	     "and %0, %0, %1\r\n"
	     "add %0, %3, %0\r\n"
	     "add %0, %0, %2\r\n"
	     "lsr %0, %0, #1\r\n"
	     : "=&r" (ret) : "r" (lowbits), "r" (c1), "r" (c2) : );
	return ret;
}
static inline uint32_t average32(uint32_t c1, uint32_t c2) {
	uint32_t ret, lowbits = 0x08210821;

	asm ("eor %0, %3, %1\r\n"
	     "and %0, %0, %2\r\n"
	     "adds %0, %1, %0\r\n"
	     "and %1, %1, #0\r\n"
	     "movcs %1, #0x80000000\r\n"
	     "adds %0, %0, %3\r\n"
	     "rrx %0, %0\r\n"
	     "orr %0, %0, %1\r\n"
	     : "=&r" (ret), "+r" (c2) : "r" (lowbits), "r" (c1) : "cc" );

	return ret;
}

#define AVERAGE16_NOCHK(c1, c2) (average16((c1), (c2)))
#define AVERAGE32_NOCHK(c1, c2) (average32((c1), (c2)))

#else

static inline uint32_t average16(uint32_t c1, uint32_t c2) {
	return (c1 + c2 + ((c1 ^ c2) & 0x0821))>>1;
}
static inline uint32_t average32(uint32_t c1, uint32_t c2) {
	uint32_t sum = c1 + c2;
	uint32_t ret = sum + ((c1 ^ c2) & 0x08210821);
	uint32_t of = ((sum < c1) | (ret < sum)) << 31;

	return (ret >> 1) | of;
}

#define AVERAGE16_NOCHK(c1, c2) (average16((c1), (c2)))
#define AVERAGE32_NOCHK(c1, c2) (average32((c1), (c2)))

#endif

#define AVERAGE16(c1, c2) ((c1) == (c2) ? (c1) : AVERAGE16_NOCHK((c1), (c2)))
#define AVERAGE16_1_3(c1, c2) ((c1) == (c2) ? (c1) : (AVERAGE16_NOCHK(AVERAGE16_NOCHK((c1), (c2)), (c2))))

#define AVERAGE32(c1, c2) ((c1) == (c2) ? (c1) : AVERAGE32_NOCHK((c1), (c2)))
#define AVERAGE32_1_3(c1, c2) ((c1) == (c2) ? (c1) : (AVERAGE32_NOCHK(AVERAGE32_NOCHK((c1), (c2)), (c2))))

static inline int gcd(int a, int b) {
	return b ? gcd(b, a % b) : a;
}

static void scaleAA(void* __restrict src, void* __restrict dst, uint32_t w, uint32_t h, uint32_t pitch, uint32_t dst_w, uint32_t dst_h, uint32_t dst_p) {
	int dy = 0;
	int lines = h;

	int rat_w = blend_args.w_ratio_in;
	int rat_dst_w = blend_args.w_ratio_out;
	uint16_t *bw = blend_args.w_bp;

	int rat_h = blend_args.h_ratio_in;
	int rat_dst_h = blend_args.h_ratio_out;
	uint16_t *bh = blend_args.h_bp;

	while (lines--) {
		while (dy < rat_dst_h) {
			uint16_t *dst16 = (uint16_t *)dst;
			uint16_t *pblend = (uint16_t *)blend_args.blend_line;
			int col = w;
			int dx = 0;

			uint16_t *pnext = (uint16_t *)(src + pitch);
			if (!lines)
				pnext -= (pitch / sizeof(uint16_t));

			if (dy > rat_dst_h - bh[0]) {
				pblend = pnext;
			} else if (dy <= bh[0]) {
				/* Drops const, won't get touched later though */
				pblend = (uint16_t *)src;
			} else {
				const uint32_t *src32 = (const uint32_t *)src;
				const uint32_t *pnext32 = (const uint32_t *)pnext;
				uint32_t *pblend32 = (uint32_t *)pblend;
				int count = w / 2;

				if (dy <= bh[1]) {
					const uint32_t *tmp = pnext32;
					pnext32 = src32;
					src32 = tmp;
				}

				if (dy > rat_dst_h - bh[1] || dy <= bh[1]) {
					while(count--) {
						*pblend32++ = AVERAGE32_1_3(*src32, *pnext32);
						src32++;
						pnext32++;
					}
				} else {
					while(count--) {
						*pblend32++ = AVERAGE32(*src32, *pnext32);
						src32++;
						pnext32++;
					}
				}
			}

			while (col--) {
				uint16_t a, b, out;

				a = *pblend;
				b = *(pblend+1);

				while (dx < rat_dst_w) {
					if (a == b) {
						out = a;
					} else if (dx > rat_dst_w - bw[0]) { // top quintile, bbbb
						out = b;
					} else if (dx <= bw[0]) { // last quintile, aaaa
						out = a;
					} else {
						if (dx > rat_dst_w - bw[1]) { // 2nd quintile, abbb
							a = AVERAGE16_NOCHK(a,b);
						} else if (dx <= bw[1]) { // 4th quintile, aaab
							b = AVERAGE16_NOCHK(a,b);
						}

						out = AVERAGE16_NOCHK(a, b); // also 3rd quintile, aabb
					}
					*dst16++ = out;
					dx += rat_w;
				}

				dx -= rat_dst_w;
				pblend++;
			}

			dy += rat_h;
			dst += dst_p;
		}

		dy -= rat_dst_h;
		src += pitch;
	}
}

scaler_t GFX_getAAScaler(GFX_Renderer* renderer) {
	int gcd_w, div_w, gcd_h, div_h;
	blend_args.blend_line = calloc(renderer->src_w, sizeof(uint16_t));

	gcd_w = gcd(renderer->src_w, renderer->dst_w);
	blend_args.w_ratio_in = renderer->src_w / gcd_w;
	blend_args.w_ratio_out = renderer->dst_w / gcd_w;
	
	double blend_denominator = (renderer->src_w>renderer->dst_w) ? 5 : 2.5; // TODO: these values are really only good for the nano...
	// blend_denominator = 5.0; // better for trimui
	// LOG_info("blend_denominator: %f (%i && %i)\n", blend_denominator, HAS_SKINNY_SCREEN, renderer->dst_w>renderer->src_w);
	
	div_w = round(blend_args.w_ratio_out / blend_denominator);
	blend_args.w_bp[0] = div_w;
	blend_args.w_bp[1] = blend_args.w_ratio_out >> 1;

	gcd_h = gcd(renderer->src_h, renderer->dst_h);
	blend_args.h_ratio_in = renderer->src_h / gcd_h;
	blend_args.h_ratio_out = renderer->dst_h / gcd_h;

	div_h = round(blend_args.h_ratio_out / blend_denominator);
	blend_args.h_bp[0] = div_h;
	blend_args.h_bp[1] = blend_args.h_ratio_out >> 1;
	
	return scaleAA;
}
void GFX_freeAAScaler(void) {
	if (blend_args.blend_line != NULL) {
		free(blend_args.blend_line);
		blend_args.blend_line = NULL;
	}
}

///////////////////////////////

void GFX_blitAsset(int asset, SDL_Rect* src_rect, SDL_Surface* dst, SDL_Rect* dst_rect) {
	SDL_Rect* rect = &asset_rects[asset];
	SDL_Rect adj_rect = {
		.x = rect->x,
		.y = rect->y,
		.w = rect->w,
		.h = rect->h,
	};
	if (src_rect) {
		adj_rect.x += src_rect->x;
		adj_rect.y += src_rect->y;
		adj_rect.w  = src_rect->w;
		adj_rect.h  = src_rect->h;
	}
	SDL_BlitSurface(gfx.assets, &adj_rect, dst, dst_rect);
}
void GFX_blitPill(int asset, SDL_Surface* dst, SDL_Rect* dst_rect) {
	int x = dst_rect->x;
	int y = dst_rect->y;
	int w = dst_rect->w;
	int h = dst_rect->h;

	if (h==0) h = asset_rects[asset].h;
	
	int r = h / 2;
	if (w < h) w = h;
	w -= h;
	
	GFX_blitAsset(asset, &(SDL_Rect){0,0,r,h}, dst, &(SDL_Rect){x,y});
	x += r;
	if (w>0) {
		SDL_FillRect(dst, &(SDL_Rect){x,y,w,h}, asset_rgbs[asset]);
		x += w;
	}
	GFX_blitAsset(asset, &(SDL_Rect){r,0,r,h}, dst, &(SDL_Rect){x,y});
}
void GFX_blitRect(int asset, SDL_Surface* dst, SDL_Rect* dst_rect) {
	int x = dst_rect->x;
	int y = dst_rect->y;
	int w = dst_rect->w;
	int h = dst_rect->h;
	int c = asset_rgbs[asset];
	
	SDL_Rect* rect = &asset_rects[asset];
	int d = rect->w;
	int r = d / 2;

	GFX_blitAsset(asset, &(SDL_Rect){0,0,r,r}, dst, &(SDL_Rect){x,y});
	SDL_FillRect(dst, &(SDL_Rect){x+r,y,w-d,r}, c);
	GFX_blitAsset(asset, &(SDL_Rect){r,0,r,r}, dst, &(SDL_Rect){x+w-r,y});
	SDL_FillRect(dst, &(SDL_Rect){x,y+r,w,h-d}, c);
	GFX_blitAsset(asset, &(SDL_Rect){0,r,r,r}, dst, &(SDL_Rect){x,y+h-r});
	SDL_FillRect(dst, &(SDL_Rect){x+r,y+h-r,w-d,r}, c);
	GFX_blitAsset(asset, &(SDL_Rect){r,r,r,r}, dst, &(SDL_Rect){x+w-r,y+h-r});
}
int GFX_getButtonWidth(char* hint, char* button) {
	int button_width = 0;
	int width;
	
	
	if (strlen(button)==1) {
		button_width += SCALE1(BUTTON_SIZE);
	}
	else {
		button_width += SCALE1(BUTTON_SIZE) / 2;
		TTF_SizeUTF8(font.tiny, button, &width, NULL);
		button_width += width;
	}
	button_width += SCALE1(BUTTON_MARGIN);
	
	TTF_SizeUTF8(font.small, hint, &width, NULL);
	button_width += width + SCALE1(BUTTON_MARGIN);
	return button_width;
}
void GFX_blitButton(char* hint, char*button, SDL_Surface* dst, SDL_Rect* dst_rect) {
	SDL_Surface* text;
	int ox = 0;
	
	
	// button
	if (strlen(button)==1) {
		GFX_blitAsset(ASSET_BUTTON, NULL, dst, dst_rect);

		// label
		text = TTF_RenderUTF8_Blended(font.medium, button, COLOR_BUTTON_TEXT);
		SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){dst_rect->x+(SCALE1(BUTTON_SIZE)-text->w)/2,dst_rect->y+(SCALE1(BUTTON_SIZE)-text->h)/2});
		ox += SCALE1(BUTTON_SIZE);
		SDL_FreeSurface(text);
	}
	else {
		text = TTF_RenderUTF8_Blended(font.tiny, button, COLOR_BUTTON_TEXT);
		GFX_blitPill(ASSET_BUTTON, dst, &(SDL_Rect){dst_rect->x,dst_rect->y,SCALE1(BUTTON_SIZE)/2+text->w,SCALE1(BUTTON_SIZE)});
		ox += SCALE1(BUTTON_SIZE)/4;
		
		SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){ox+dst_rect->x,dst_rect->y+(SCALE1(BUTTON_SIZE)-text->h)/2,text->w,text->h});
		ox += text->w;
		ox += SCALE1(BUTTON_SIZE)/4;
		SDL_FreeSurface(text);
	}
	
	ox += SCALE1(BUTTON_MARGIN);

	// hint text
	text = TTF_RenderUTF8_Blended(font.small, hint, COLOR_WHITE);
	SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){ox+dst_rect->x,dst_rect->y+(SCALE1(BUTTON_SIZE)-text->h)/2,text->w,text->h});
	SDL_FreeSurface(text);
}
void GFX_blitMessage(TTF_Font* font, char* msg, SDL_Surface* dst, SDL_Rect* dst_rect) {
	if (!dst_rect) dst_rect = &(SDL_Rect){0,0,dst->w,dst->h};
	
	// LOG_info("GFX_blitMessage: %p (%ix%i)", dst, dst_rect->w,dst_rect->h);
	
	SDL_Surface* text;
#define TEXT_BOX_MAX_ROWS 16
#define LINE_HEIGHT 24
	char* rows[TEXT_BOX_MAX_ROWS];
	int row_count = 0;

	char* tmp;
	rows[row_count++] = msg;
	while ((tmp=strchr(rows[row_count-1], '\n'))!=NULL) {
		if (row_count+1>=TEXT_BOX_MAX_ROWS) return; // TODO: bail
		rows[row_count++] = tmp+1;
	}
	
	int rendered_height = SCALE1(LINE_HEIGHT) * row_count;
	int y = dst_rect->y;
	y += (dst_rect->h - rendered_height) / 2;
	
	char line[256];
	for (int i=0; i<row_count; i++) {
		int len;
		if (i+1<row_count) {
			len = rows[i+1]-rows[i]-1;
			if (len) strncpy(line, rows[i], len);
			line[len] = '\0';
		}
		else {
			len = strlen(rows[i]);
			strcpy(line, rows[i]);
		}
		
		
		if (len) {
			text = TTF_RenderUTF8_Blended(font, line, COLOR_WHITE);
			int x = dst_rect->x;
			x += (dst_rect->w - text->w) / 2;
			SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){x,y});
			SDL_FreeSurface(text);
		}
		y += SCALE1(LINE_HEIGHT);
	}
}

// One indicator in a right-aligned pill. Returns the width it occupied so the
// caller can keep its own text clear of the stack.
static int blitStatusIcon(SDL_Surface* dst, int right, int asset) {
	SDL_Rect rect = asset_rects[asset];
	int w = SCALE1(PILL_SIZE);
	int x = dst->w - right - w;
	int y = SCALE1(PADDING);
	GFX_blitPill(gfx.mode==MODE_MAIN ? ASSET_DARK_GRAY_PILL : ASSET_BLACK_PILL,
	             dst, &(SDL_Rect){x, y, w, SCALE1(PILL_SIZE)});
	GFX_blitAsset(asset, NULL, dst, &(SDL_Rect){
		x + (w - rect.w) / 2,
		y + (SCALE1(PILL_SIZE) - rect.h) / 2});
	return w;
}

int GFX_blitHardwareGroup(SDL_Surface* dst, int show_setting) {
	(void)show_setting;
	int ow = 0;
	// wired, and nothing reports it yet: dormant, not dead
	if (PLAT_isOnline()) ow += blitStatusIcon(dst, ow, ASSET_WIFI);
	return ow;
}


int GFX_blitButtonGroup(char** pairs, int primary, SDL_Surface* dst, int align_right) {
	int ox;
	int oy;
	int ow;
	char* hint;
	char* button;

	struct Hint {
		char* hint;
		char* button;
		int ow;
	} hints[2]; 
	int w = 0; // individual button dimension
	int h = 0; // hints index
	ow = 0; // full pill width
	ox = align_right ? dst->w - SCALE1(PADDING) : SCALE1(PADDING);
	oy = dst->h - SCALE1(PADDING + PILL_SIZE);
	
	for (int i=0; i<2; i++) {
		if (!pairs[i*2]) break;
		if (HAS_SKINNY_SCREEN && i!=primary) continue; // space saving
		
		button = pairs[i * 2];
		hint = pairs[i * 2 + 1];
		w = GFX_getButtonWidth(hint, button);
		hints[h].hint = hint;
		hints[h].button = button;
		hints[h].ow = w;
		h += 1;
		ow += SCALE1(BUTTON_MARGIN) + w;
	}
	
	ow += SCALE1(BUTTON_MARGIN);
	if (align_right) ox -= ow;
	GFX_blitPill(ASSET_DARK_GRAY_PILL, dst, &(SDL_Rect){
		ox,
		oy,
		ow,
		SCALE1(PILL_SIZE)
	});
	
	ox += SCALE1(BUTTON_MARGIN);
	oy += SCALE1(BUTTON_MARGIN);
	for (int i=0; i<h; i++) {
		GFX_blitButton(hints[i].hint, hints[i].button, dst, &(SDL_Rect){ox,oy});
		ox += hints[i].ow + SCALE1(BUTTON_MARGIN);
	}
	return ow;
}

#define MAX_TEXT_LINES 16
// Vertical offset that centres one text line in a row of row_height,
// derived from the font's metrics.
int GFX_textOffsetY(TTF_Font* font, int row_height) {
	int dy = (row_height - TTF_FontHeight(font)) / 2;
	return dy > 0 ? dy : 0;
}
void GFX_sizeText(TTF_Font* font, char* str, int leading, int* w, int* h) {
	char* lines[MAX_TEXT_LINES];
	int count = 0;

	char* tmp;
	lines[count++] = str;
	while ((tmp=strchr(lines[count-1], '\n'))!=NULL) {
		if (count+1>MAX_TEXT_LINES) break; // TODO: bail?
		lines[count++] = tmp+1;
	}
	*h = count * leading;
	
	int mw = 0;
	// Size from the input: a screen-wide line of multibyte text can exceed
	// a fixed 256-byte buffer.
	char* line = malloc(strlen(str) + 1);
	if (!line) { *w = 0; *h = 0; return; }
	for (int i=0; i<count; i++) {
		int len;
		if (i+1<count) len = lines[i+1]-lines[i]-1;
		else len = strlen(lines[i]);

		memcpy(line, lines[i], len);
		line[len] = '\0';
		
		if (len) {
			int lw;
			TTF_SizeUTF8(font, line, &lw, NULL);
			if (lw>mw) mw = lw;
		}
	}
	free(line);
	*w = mw;
}
void GFX_blitMenuRow(SDL_Surface* dst, int x, int y, int h,
                     const char* name, int selected) {
	int pw = 0;
	TTF_SizeUTF8(font.small, (char*)name, &pw, NULL);
	pw += SCALE1(OPTION_PADDING*2);
	if (selected) {
		GFX_blitPill(ASSET_BUTTON, dst, &(SDL_Rect){x, y, pw, h});
	}
	SDL_Surface* text = TTF_RenderUTF8_Blended(font.small, (char*)name,
	                                           selected ? COLOR_BLACK : COLOR_WHITE);
	if (text) {
		SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){
			x + SCALE1(OPTION_PADDING), y + GFX_textOffsetY(font.small, h)
		});
		SDL_FreeSurface(text);
	}
}
void GFX_blitOptionRow(SDL_Surface* dst, int x, int y, int w, int h,
                       const char* name, const char* value, int selected) {
	if (selected) {
		GFX_blitPill(ASSET_OPTION, dst, &(SDL_Rect){x, y, w, h});
		int pw = 0;
		TTF_SizeUTF8(font.small, (char*)name, &pw, NULL);
		pw += SCALE1(OPTION_PADDING*2);
		GFX_blitPill(ASSET_BUTTON, dst, &(SDL_Rect){x, y, pw, h});
	}
	SDL_Color color = selected ? COLOR_BLACK : COLOR_WHITE;
	SDL_Surface* text = TTF_RenderUTF8_Blended(font.small, (char*)name, color);
	if (text) {
		SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){
			x + SCALE1(OPTION_PADDING),
			y + GFX_textOffsetY(font.small, h)
		});
		SDL_FreeSurface(text);
	}
	if (value) {
		text = TTF_RenderUTF8_Blended(font.tiny, (char*)value, COLOR_WHITE);
		if (text) {
			SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){
				x + w - text->w - SCALE1(OPTION_PADDING),
				y + GFX_textOffsetY(font.tiny, h)
			});
			SDL_FreeSurface(text);
		}
	}
}
void GFX_blitText(TTF_Font* font, char* str, int leading, SDL_Color color, SDL_Surface* dst, SDL_Rect* dst_rect, int left) {
	if (dst_rect==NULL) dst_rect = &(SDL_Rect){0,0,dst->w,dst->h};
	
	char* lines[MAX_TEXT_LINES];
	int count = 0;

	char* tmp;
	lines[count++] = str;
	while ((tmp=strchr(lines[count-1], '\n'))!=NULL) {
		if (count+1>MAX_TEXT_LINES) break; // TODO: bail?
		lines[count++] = tmp+1;
	}
	int x = dst_rect->x;
	int y = dst_rect->y;
	
	SDL_Surface* text;
	char* line = malloc(strlen(str) + 1);
	if (!line) return;
	for (int i=0; i<count; i++) {
		int len;
		if (i+1<count) len = lines[i+1]-lines[i]-1;
		else len = strlen(lines[i]);

		memcpy(line, lines[i], len);
		line[len] = '\0';
		
		if (len) {
			text = TTF_RenderUTF8_Blended(font, line, color);
			if (text) {
				SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){x+(left?0:((dst_rect->w-text->w)/2)),y+(i*leading)});
				SDL_FreeSurface(text);
			}
		}
	}
	free(line);
}

///////////////////////////////

// based on picoarch's audio 
// implementation, rewritten 
// to (try to) understand it 
// better

#define MAX_SAMPLE_RATE 48000
#define BATCH_SIZE 100
#ifndef SAMPLES
	#define SAMPLES 512 // default
#endif

#define ms SDL_GetTicks

typedef int (*SND_Resampler)(const SND_Frame frame);
static struct SND_Context {
	int initialized;
	double frame_rate;
	
	int sample_rate_in;
	int sample_rate_out;
	
	int buffer_seconds;     // current_audio_buffer_size
	SND_Frame* buffer;		// buf
	size_t frame_count; 	// buf_len
	
	int frame_in;     // buf_w
	int frame_out;    // buf_r
	int frame_filled; // max_buf_w
	
	SND_Resampler resample;
	int rate_feedback;      // 60 Hz-class panel-clocked cores
	int rate_ppm;           // feedback adjustment to input rate
	uint32_t rate_last_ms;  // feedback tick throttle
	double lin_step;        // input samples per output frame
	double lin_phase;       // interpolation phase in [0,1)
	int lin_have;
	SND_Frame lin_prev;
} snd = {0};
static void SND_audioCallback(void* userdata, uint8_t* stream, int len) { // plat_sound_callback
	
	// return (void)memset(stream,0,len); // TODO: tmp, silent
	
	if (snd.frame_count==0) return;
	
	int16_t *out = (int16_t *)stream;
	len /= (sizeof(int16_t) * 2);
	// int full_len = len;
	
	// if (snd.frame_out!=snd.frame_in) LOG_info("%8i consuming samples (%i frames)\n", ms(), len);
	
	while (snd.frame_out!=snd.frame_in && len>0) {
		*out++ = snd.buffer[snd.frame_out].left;
		*out++ = snd.buffer[snd.frame_out].right;
		
		snd.frame_filled = snd.frame_out;
		
		snd.frame_out += 1;
		len -= 1;
		
		if (snd.frame_out>=snd.frame_count) snd.frame_out = 0;
	}
	
	int zero = len>0 && len==SAMPLES;
	if (zero) return (void)memset(out,0,len*(sizeof(int16_t) * 2));
	// else if (len>=5) LOG_info("%8i BUFFER UNDERRUN (%i/%i frames)\n", ms(), len,full_len);

	int16_t *in = out-1;
	while (len>0) {
		*out++ = (void*)in>(void*)stream ? *--in : 0;
		*out++ = (void*)in>(void*)stream ? *--in : 0;
		len -= 1;
	}
}
static void SND_resizeBuffer(void) { // plat_sound_resize_buffer
	snd.frame_count = snd.buffer_seconds * snd.sample_rate_in / snd.frame_rate;
	if (snd.frame_count==0) return;
	
	// LOG_info("frame_count: %i (%i * %i / %f)\n", snd.frame_count, snd.buffer_seconds, snd.sample_rate_in, snd.frame_rate);
	// snd.frame_count *= 2; // no help
	
	SDL_LockAudio();
	
	int buffer_bytes = snd.frame_count * sizeof(SND_Frame);
	snd.buffer = realloc(snd.buffer, buffer_bytes);
	
	memset(snd.buffer, 0, buffer_bytes);
	
	snd.frame_in = 0;
	snd.frame_out = 0;
	snd.frame_filled = snd.frame_count - 1;
	
	SDL_UnlockAudio();
}
static int SND_resampleNone(SND_Frame frame) { // audio_resample_passthrough
	snd.buffer[snd.frame_in++] = frame;
	if (snd.frame_in >= snd.frame_count) snd.frame_in = 0;
	return 1;
}
static int SND_resampleNear(SND_Frame frame) { // audio_resample_nearest
	static int diff = 0;
	int consumed = 0;

	if (diff < snd.sample_rate_out) {
		snd.buffer[snd.frame_in++] = frame;
		if (snd.frame_in >= snd.frame_count) snd.frame_in = 0;
		diff += snd.sample_rate_in;
	}

	if (diff >= snd.sample_rate_out) {
		consumed++;
		diff -= snd.sample_rate_out;
	}

	return consumed;
}
static int SND_resampleLinear(SND_Frame frame) {
	if (!snd.lin_have) {
		snd.lin_prev = frame;
		snd.lin_have = 1;
		snd.lin_phase = 0.0;
		return 1;
	}
	if (snd.lin_phase >= 1.0) {
		snd.lin_phase -= 1.0;
		snd.lin_prev = frame;
		return 1;
	}
	double p = snd.lin_phase;
	double l = snd.lin_prev.left + ((double)frame.left - snd.lin_prev.left) * p;
	double r = snd.lin_prev.right + ((double)frame.right - snd.lin_prev.right) * p;
	SND_Frame o;
	o.left = (int16_t)(l + (l >= 0.0 ? 0.5 : -0.5));
	o.right = (int16_t)(r + (r >= 0.0 ? 0.5 : -0.5));
	snd.buffer[snd.frame_in++] = o;
	if (snd.frame_in >= snd.frame_count) snd.frame_in = 0;
	snd.lin_phase += snd.lin_step;
	if (snd.lin_phase >= 1.0) {
		snd.lin_phase -= 1.0;
		snd.lin_prev = frame;
		return 1;
	}
	return 0;
}
static void SND_updateLinearStep(void) {
	double in_eff = (double)snd.sample_rate_in *
	                (1.0 + (double)snd.rate_ppm / 1e6);
	snd.lin_step = in_eff / snd.sample_rate_out;
}
static void SND_rateFeedbackTick(void) {
	uint32_t now = SDL_GetTicks();
	if (now - snd.rate_last_ms < 12) return;
	snd.rate_last_ms = now;
	if (gfx.vsync == VSYNC_OFF || !PLAT_panelPaced()) {
		if (snd.rate_ppm != 0) {
			snd.rate_ppm = 0;
			SND_updateLinearStep();
		}
		return;
	}
	int occ = snd.frame_in - snd.frame_out;
	if (occ < 0) occ += (int)snd.frame_count;
	int target = (int)snd.frame_count / 2;
	int dead = (int)snd.frame_count / 4;
	int before = snd.rate_ppm;
	if (occ > target + dead) snd.rate_ppm += 150;
	else if (occ < target - dead) snd.rate_ppm -= 150;
	if (snd.rate_ppm > 5000) snd.rate_ppm = 5000;
	if (snd.rate_ppm < -5000) snd.rate_ppm = -5000;
	if (snd.rate_ppm != before) SND_updateLinearStep();
}
static void SND_selectResampler(void) { // plat_sound_select_resampler
	if (snd.rate_feedback) {
		snd.lin_have = 0;
		snd.lin_phase = 0.0;
		SND_updateLinearStep();
		snd.resample = SND_resampleLinear;
	}
	else if (snd.sample_rate_in==snd.sample_rate_out) {
		snd.resample =  SND_resampleNone;
	}
	else {
		snd.resample = SND_resampleNear;
	}
}
size_t SND_batchSamples(const SND_Frame* frames, size_t frame_count) { // plat_sound_write / plat_sound_write_resample
	
	// return frame_count; // TODO: tmp, silent
	
	if (snd.frame_count==0) return 0;
	
	// LOG_info("%8i batching samples (%i frames)\n", ms(), frame_count);
	
	SDL_LockAudio();

	int consumed = 0;
	int consumed_frames = 0;
	while (frame_count > 0) {
		int tries = 0;
		int amount = MIN(BATCH_SIZE, frame_count);
		
		while (tries < 10 && snd.frame_in==snd.frame_filled) {
			tries++;
			SDL_UnlockAudio();
			SDL_Delay(1);
			SDL_LockAudio();
		}
		// if (tries) LOG_info("%8i waited %ims for buffer to get low...\n", ms(), tries);

		while (amount && snd.frame_in != snd.frame_filled) {
			consumed_frames = snd.resample(*frames);
			
			frames += consumed_frames;
			amount -= consumed_frames;
			frame_count -= consumed_frames;
			consumed += consumed_frames;
		}
	}
	if (snd.rate_feedback) SND_rateFeedbackTick();
	SDL_UnlockAudio();
	
	return consumed;
}

void SND_init(double sample_rate, double frame_rate) { // plat_sound_init
	LOG_info("SND_init\n");
	
	SDL_InitSubSystem(SDL_INIT_AUDIO);
	
	LOG_info("Available audio drivers:\n");
	for (int i=0; i<SDL_GetNumAudioDrivers(); i++) {
		LOG_info("- %s\n", SDL_GetAudioDriver(i));
	}
	LOG_info("Current audio driver: %s\n", SDL_GetCurrentAudioDriver());

	memset(&snd, 0, sizeof(struct SND_Context));
	snd.frame_rate = frame_rate;

	SDL_AudioSpec spec_in;
	SDL_AudioSpec spec_out;

	spec_in.freq = PLAT_pickSampleRate(sample_rate, MAX_SAMPLE_RATE);
	spec_in.format = AUDIO_S16;
	spec_in.channels = 2;
	spec_in.samples = SAMPLES;
	spec_in.callback = SND_audioCallback;
	
	if (SDL_OpenAudio(&spec_in, &spec_out)<0) LOG_info("SDL_OpenAudio error: %s\n", SDL_GetError());
	
	snd.buffer_seconds = 5;
	snd.sample_rate_in  = sample_rate;
	snd.sample_rate_out = spec_out.freq;
	snd.rate_feedback = (frame_rate >= 59.0 && frame_rate <= 61.0) &&
	                    PLAT_panelPaced() && gfx.vsync != VSYNC_OFF;
	snd.rate_ppm = 0;
	snd.rate_last_ms = 0;
	
	SND_selectResampler();
	SND_resizeBuffer();
	
	SDL_PauseAudio(0);

	LOG_info("sample rate: %i (req) %i (rec) [samples %i]%s\n",
	         snd.sample_rate_in, snd.sample_rate_out, SAMPLES,
	         snd.rate_feedback ? " feedback" : "");
	snd.initialized = 1;
}
void SND_quit(void) { // plat_sound_finish
	if (!snd.initialized) return;
	
	SDL_PauseAudio(1);
	SDL_CloseAudio();
	
	if (snd.buffer) {
		free(snd.buffer);
		snd.buffer = NULL;
	}
}

///////////////////////////////

LID_Context lid = {
	.has_lid = 0,
	.is_open = 1,
};

FALLBACK_IMPLEMENTATION void PLAT_initLid(void) {  }
FALLBACK_IMPLEMENTATION int PLAT_lidChanged(int* state) { return 0; }

///////////////////////////////

PAD_Context pad;

#define AXIS_DEADZONE 0x4000
void PAD_setAnalog(int neg_id,int pos_id,int value,int repeat_at) {
	// LOG_info("neg %i pos %i value %i\n", neg_id, pos_id, value);
	int neg = 1 << neg_id;
	int pos = 1 << pos_id;	
	if (value>AXIS_DEADZONE) { // pressing
		if (!(pad.is_pressed&pos)) { // not pressing
			pad.is_pressed 		|= pos; // set
			pad.just_pressed	|= pos; // set
			pad.just_repeated	|= pos; // set
			pad.repeat_at[pos_id]= repeat_at;
		
			if (pad.is_pressed&neg) { // was pressing opposite
				pad.is_pressed 		&= ~neg; // unset
				pad.just_repeated 	&= ~neg; // unset
				pad.just_released	|=  neg; // set
			}
		}
	}
	else if (value<-AXIS_DEADZONE) { // pressing
		if (!(pad.is_pressed&neg)) { // not pressing
			pad.is_pressed		|= neg; // set
			pad.just_pressed	|= neg; // set
			pad.just_repeated	|= neg; // set
			pad.repeat_at[neg_id]= repeat_at;
		
			if (pad.is_pressed&pos) { // was pressing opposite
				pad.is_pressed 		&= ~pos; // unset
				pad.just_repeated 	&= ~pos; // unset
				pad.just_released	|=  pos; // set
			}
		}
	}
	else { // not pressing
		if (pad.is_pressed&neg) { // was pressing
			pad.is_pressed 		&= ~neg; // unset
			pad.just_repeated	&=  neg; // unset
			pad.just_released	|=  neg; // set
		}
		if (pad.is_pressed&pos) { // was pressing
			pad.is_pressed 		&= ~pos; // unset
			pad.just_repeated	&=  pos; // unset
			pad.just_released	|=  pos; // set
		}
	}
}

// True if any button changed state this poll (press, release or repeat).
int PAD_changed(void) {
	return (pad.just_pressed | pad.just_released | pad.just_repeated) != BTN_NONE;
}
// Drop queued input and transient state, e.g. presses made while a sleeping
// frontend was still starting up.
void PAD_flush(void) {
	SDL_Event event;
	SDL_PumpEvents();
	while (SDL_PollEvent(&event)) { }
	PAD_reset();
}
// Drop this poll's transient state, e.g. the press that wakes a blanked screen.
void PAD_consume(void) {
	pad.just_pressed = BTN_NONE;
	pad.just_released = BTN_NONE;
	pad.just_repeated = BTN_NONE;
}
void PAD_reset(void) {
	// LOG_info("PAD_reset");
	pad.just_pressed = BTN_NONE;
	pad.is_pressed = BTN_NONE;
	pad.just_released = BTN_NONE;
	pad.just_repeated = BTN_NONE;
}

#define PAD_MAX_PADS 8
static SDL_GameController* pad_pads[PAD_MAX_PADS];
static int pad_npads;

static SDL_JoystickID pad_instance(SDL_GameController* pad) {
	return SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad));
}

static void pad_add(int device_index) {
	SDL_GameController* pad = SDL_GameControllerOpen(device_index);
	if (!pad) {
		LOG_info("input: cannot open pad %d: %s\n", device_index, SDL_GetError());
		return;
	}
	// The startup scan and a later add event can both open it; keep one handle.
	SDL_JoystickID instance = pad_instance(pad);
	for (int i = 0; i < pad_npads; i++) {
		if (pad_instance(pad_pads[i]) == instance) {
			SDL_GameControllerClose(pad);
			return;
		}
	}
	if (pad_npads >= PAD_MAX_PADS) {
		SDL_GameControllerClose(pad);
		return;
	}
	pad_pads[pad_npads++] = pad;
	LOG_info("input: pad opened: %s (%d total)\n", SDL_GameControllerName(pad), pad_npads);
	PAD_reset();
}

static void pad_remove(SDL_JoystickID instance) {
	for (int i = 0; i < pad_npads; i++) {
		if (pad_instance(pad_pads[i]) != instance) continue;
		LOG_info("input: pad removed: %s (%d left)\n", SDL_GameControllerName(pad_pads[i]),
		         pad_npads - 1);
		SDL_GameControllerClose(pad_pads[i]);
		for (int j = i; j < pad_npads - 1; j++) pad_pads[j] = pad_pads[j + 1];
		pad_npads--;
		PAD_reset();
		return;
	}
}
FALLBACK_IMPLEMENTATION void PLAT_pollInput(void) {
	{
		static int scanned;
		if (!scanned) {
			scanned = 1;
			int n = SDL_NumJoysticks();
			for (int i = 0; i < n; i++) pad_add(i);
			LOG_info("input: %d pad(s) at startup\n", pad_npads);
		}
	}

	// reset transient state
	pad.just_pressed = BTN_NONE;
	pad.just_released = BTN_NONE;
	pad.just_repeated = BTN_NONE;

	uint32_t tick = SDL_GetTicks();
	for (int i=0; i<BTN_ID_COUNT; i++) {
		int btn = 1 << i;
		if ((pad.is_pressed & btn) && (tick>=pad.repeat_at[i])) {
			pad.just_repeated |= btn; // set
			pad.repeat_at[i] += PAD_REPEAT_INTERVAL;
		}
	}
	
	// the actual poll
	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		int btn = BTN_NONE;
		int pressed = 0; // 0=up,1=down
		int id = -1;
		if (event.type==SDL_KEYDOWN || event.type==SDL_KEYUP) {
			uint8_t code = event.key.keysym.scancode;
			pressed = event.type==SDL_KEYDOWN;
			// LOG_info("key event: %i (%i)\n", code,pressed);
				 if (code==CODE_UP) 		{ btn = BTN_DPAD_UP; 		id = BTN_ID_DPAD_UP; }
 			else if (code==CODE_DOWN)		{ btn = BTN_DPAD_DOWN; 		id = BTN_ID_DPAD_DOWN; }
			else if (code==CODE_LEFT)		{ btn = BTN_DPAD_LEFT; 		id = BTN_ID_DPAD_LEFT; }
			else if (code==CODE_RIGHT)		{ btn = BTN_DPAD_RIGHT; 	id = BTN_ID_DPAD_RIGHT; }
			else if (code==CODE_A)			{ btn = BTN_A; 				id = BTN_ID_A; }
			else if (code==CODE_B)			{ btn = BTN_B; 				id = BTN_ID_B; }
			else if (code==CODE_X)			{ btn = BTN_X; 				id = BTN_ID_X; }
			else if (code==CODE_Y)			{ btn = BTN_Y; 				id = BTN_ID_Y; }
			else if (code==CODE_START)		{ btn = BTN_START; 			id = BTN_ID_START; }
			else if (code==CODE_SELECT)		{ btn = BTN_SELECT; 		id = BTN_ID_SELECT; }
			else if (code==CODE_MENU)		{ btn = BTN_MENU; 			id = BTN_ID_MENU; }
			else if (code==CODE_MENU_ALT)	{ btn = BTN_MENU; 			id = BTN_ID_MENU; }
			else if (code==CODE_L1)			{ btn = BTN_L1; 			id = BTN_ID_L1; }
			else if (code==CODE_L2)			{ btn = BTN_L2; 			id = BTN_ID_L2; }
			else if (code==CODE_L3)			{ btn = BTN_L3; 			id = BTN_ID_L3; }
			else if (code==CODE_R1)			{ btn = BTN_R1; 			id = BTN_ID_R1; }
			else if (code==CODE_R2)			{ btn = BTN_R2; 			id = BTN_ID_R2; }
			else if (code==CODE_R3)			{ btn = BTN_R3; 			id = BTN_ID_R3; }
			else if (code==CODE_PLUS)		{ btn = BTN_PLUS; 			id = BTN_ID_PLUS; }
			else if (code==CODE_MINUS)		{ btn = BTN_MINUS; 			id = BTN_ID_MINUS; }
			else if (code==CODE_POWER)		{ btn = BTN_POWER; 			id = BTN_ID_POWER; }
			else if (code==CODE_POWEROFF)	{ btn = BTN_POWEROFF;		id = BTN_ID_POWEROFF; } // nano-only
		}
		else if (event.type==SDL_CONTROLLERDEVICEADDED) {
			pad_add(event.cdevice.which);        // device index
		}
		else if (event.type==SDL_CONTROLLERDEVICEREMOVED) {
			pad_remove(event.cdevice.which);     // instance id
		}
		else if (event.type==SDL_CONTROLLERBUTTONDOWN || event.type==SDL_CONTROLLERBUTTONUP) {
			pressed = event.type==SDL_CONTROLLERBUTTONDOWN;
			// Semantic mapping names the buttons; triggers (axes) stay unmapped.
			switch (event.cbutton.button) {
				case SDL_CONTROLLER_BUTTON_A:				btn = BTN_A;			id = BTN_ID_A;			break;
				case SDL_CONTROLLER_BUTTON_B:				btn = BTN_B;			id = BTN_ID_B;			break;
				case SDL_CONTROLLER_BUTTON_X:				btn = BTN_X;			id = BTN_ID_X;			break;
				case SDL_CONTROLLER_BUTTON_Y:				btn = BTN_Y;			id = BTN_ID_Y;			break;
				case SDL_CONTROLLER_BUTTON_BACK:			btn = BTN_SELECT;		id = BTN_ID_SELECT;		break;
				case SDL_CONTROLLER_BUTTON_START:			btn = BTN_START;		id = BTN_ID_START;		break;
				case SDL_CONTROLLER_BUTTON_GUIDE:			btn = BTN_MENU;			id = BTN_ID_MENU;		break;
				case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:	btn = BTN_L1;			id = BTN_ID_L1;			break;
				case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:	btn = BTN_R1;			id = BTN_ID_R1;			break;
				case SDL_CONTROLLER_BUTTON_DPAD_UP:			btn = BTN_DPAD_UP;		id = BTN_ID_DPAD_UP;	break;
				case SDL_CONTROLLER_BUTTON_DPAD_DOWN:		btn = BTN_DPAD_DOWN;	id = BTN_ID_DPAD_DOWN;	break;
				case SDL_CONTROLLER_BUTTON_DPAD_LEFT:		btn = BTN_DPAD_LEFT;	id = BTN_ID_DPAD_LEFT;	break;
				case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:		btn = BTN_DPAD_RIGHT;	id = BTN_ID_DPAD_RIGHT;	break;
				case SDL_CONTROLLER_BUTTON_LEFTSTICK:		btn = BTN_L3;			id = BTN_ID_L3;			break;
				case SDL_CONTROLLER_BUTTON_RIGHTSTICK:		btn = BTN_R3;			id = BTN_ID_R3;			break;
				default: break;
			}
		}
		// else if (event.type==SDL_QUIT) PWR_powerOff(); // added for macOS debug
		
		if (btn==BTN_NONE) continue;
		
		if (!pressed) {
			pad.is_pressed		&= ~btn; // unset
			pad.just_repeated	&= ~btn; // unset
			pad.just_released	|= btn; // set
		}
		else if ((pad.is_pressed & btn)==BTN_NONE) {
			pad.just_pressed	|= btn; // set
			pad.just_repeated	|= btn; // set
			pad.is_pressed		|= btn; // set
			pad.repeat_at[id]	= tick + PAD_REPEAT_DELAY;
		}
	}
	
	// L3+R3 tap -> BTN_MENU: menu fallback for pads without a guide button.
	{
		#define COMBO_MS 400
		static uint32_t combo_at;
		static int combo_held;
		const uint32_t pair = BTN_L3 | BTN_R3;
		const uint32_t down = pad.is_pressed & pair;

		if (!combo_held && down == pair
		    && (pad.just_pressed & pair)) {
			combo_held = 1;
			combo_at = tick;
		}
		if (combo_held) {
			if (down != pair) {
				if (tick - combo_at <= COMBO_MS) {
					pad.just_pressed  |= BTN_MENU;
					pad.just_released |= BTN_MENU;
				}
				combo_held = 0;
			}
			else if (tick - combo_at > COMBO_MS) {
				combo_held = 0;
			}
		}
	}

	if (lid.has_lid && PLAT_lidChanged(NULL)) pad.just_released |= BTN_SLEEP;
}
int PAD_anyJustPressed(void)	{ return pad.just_pressed!=BTN_NONE; }
int PAD_anyPressed(void)		{ return pad.is_pressed!=BTN_NONE; }
int PAD_anyJustReleased(void)	{ return pad.just_released!=BTN_NONE; }

int PAD_justPressed(int btn)	{ return pad.just_pressed & btn; }
int PAD_isPressed(int btn)		{ return pad.is_pressed & btn; }
int PAD_justReleased(int btn)	{ return pad.just_released & btn; }
int PAD_justRepeated(int btn)	{ return pad.just_repeated & btn; }

int PAD_tappedMenu(uint32_t now) {
	#define MENU_DELAY 300 // tap window in ms
	static uint32_t menu_start = 0;
	static int ignore_menu = 0; 
	if (PAD_justPressed(BTN_MENU)) {
		ignore_menu = 0;
		menu_start = now;
	}
	return (!ignore_menu && PAD_justReleased(BTN_MENU) && now-menu_start<MENU_DELAY);
}

///////////////////////////////




void PWR_init(void) {
	pwr.can_poweroff = 1;
	pwr.initialized = 1;
}
void PWR_quit(void) {
	if (!pwr.initialized) return;
}


// Power buttons only: sleeping belongs to the frontends' idle path.
void PWR_update(void) {
	static uint32_t power_pressed_at = 0; // timestamp when power button was just pressed

	uint32_t now = SDL_GetTicks();

	if (PAD_justReleased(BTN_POWEROFF) || (power_pressed_at && now-power_pressed_at>=1000)) {
		PWR_powerOff();
	}

	if (PAD_justPressed(BTN_POWER)) {
		power_pressed_at = now;
	}
}

void PWR_disablePowerOff(void) {
	pwr.can_poweroff = 0;
}
void PWR_powerOff(void) {
	if (pwr.can_poweroff) {
		
		gfx.screen = GFX_resize(FIXED_WIDTH, FIXED_HEIGHT, FIXED_PITCH);
		
		char* msg;
		if (HAS_POWER_BUTTON || HAS_POWEROFF_BUTTON) msg = exists(AUTO_RESUME_PATH) ? "Quicksave created,\npowering off" : "Powering off";
		else msg = exists(AUTO_RESUME_PATH) ? "Quicksave created,\npower off now" : "Power off now";
		
		// LOG_info("PWR_powerOff %s (%ix%i)\n", gfx.screen, gfx.screen->w, gfx.screen->h);
		
		// TODO: for some reason screen's dimensions end up being 0x0 in GFX_blitMessage...
		PLAT_clearVideo(gfx.screen);
		GFX_blitMessage(font.large, msg, gfx.screen,&(SDL_Rect){0,0,gfx.screen->w,gfx.screen->h}); //, NULL);
		GFX_flip(gfx.screen);
		PLAT_powerOff();
	}
}

// updated by PWR_updateBatteryStatus()

///////////////////////////////

int PLAT_setDateTime(int y, int m, int d, int h, int i, int s) {
	char cmd[512];
	sprintf(cmd, "date -s '%d-%d-%d %d:%d:%d'; hwclock --utc -w", y,m,d,h,i,s);
	system(cmd);
	return 0; // why does this return an int?
}
