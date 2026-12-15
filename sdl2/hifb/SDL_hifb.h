/*
  SDL_hifb.h -- interface to the hifb video driver beyond what SDL exposes.

  The hifb layer is a linear mapping of fixed-size pages: 0 and 1 are the
  display buffers (the driver pans between them), and the rest is a tail the
  driver does not use.  An application that composites with the TDE uses pages
  2 and 3 for its source surface, HUD layer, CLUT and canvas; the slot
  accessors below keep that layout here.  An application that just draws can
  ignore this header entirely.

  Nothing here is part of SDL's API, and the layout it describes is a property
  of this driver, not of SDL.
*/

#ifndef SDL_hifb_h_
#define SDL_hifb_h_

#include "SDL_stdinc.h"

/* SDL2 is built with -fvisibility=hidden; the frontends and Woof call this
   page API directly, so it has to be exported from the shared library. */
#ifndef SDL_HIFB_API
#define SDL_HIFB_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* One page of the hifb layer. */
typedef struct SDL_HIFB_Page
{
    int index;            /* page number, 0-based; -1 for the tail */
    void *pixels;         /* mapped address (CPU writes) */
    unsigned int phys;    /* physical base (TDE surface address) */
    unsigned int bytes;   /* usable size of this range */
} SDL_HIFB_Page;

/* Nonzero when the hifb driver is the active video driver. */
extern SDL_HIFB_API int SDL_HIFB_Available(void);

/* Number of whole pages in the layer (display buffers included). */
extern SDL_HIFB_API int SDL_HIFB_GetPageCount(void);

/* Describe page `index`.  Returns 0 on success, -1 if there is no such page. */
extern SDL_HIFB_API int SDL_HIFB_GetPage(int index, SDL_HIFB_Page *page);

/* The page the next pan will display: draw here, then present as usual. */
extern SDL_HIFB_API int SDL_HIFB_GetBackPage(SDL_HIFB_Page *page);

/* The unused tail after the last whole page -- room for an extra CLUT, an
 * overlay buffer or scratch.  Returns 0 and sets *page (index -1) on success,
 * -1 when the layer has no tail. */
extern SDL_HIFB_API int SDL_HIFB_GetSpare(SDL_HIFB_Page *page);

/* Number of keyboard devices the driver currently reads (0 when none is
 * attached).  Useful for diagnostics and for probes that need to know when
 * typing can start. */
extern SDL_HIFB_API int SDL_HIFB_KeyboardCount(void);

/* Bytes per row of the layer, as the hardware pads it. */
extern SDL_HIFB_API unsigned int SDL_HIFB_GetLineLength(void);

/* Block (bounded) until the queued pan has been performed.  Call before
 * writing the page that was on screen until that pan. */
extern SDL_HIFB_API void SDL_HIFB_WaitPan(void);

/* Block until the next blanking interval (~16.65 ms).  Do not combine it with
 * a pan that already waits for blanking: the frame would pay two waits. */
extern SDL_HIFB_API void SDL_HIFB_WaitVblank(void);

extern SDL_HIFB_API unsigned int SDL_HIFB_GetPhysBase(void);
extern SDL_HIFB_API unsigned int SDL_HIFB_GetPageBytes(void);

/* ---- presentation ------------------------------------------------------
 * hifb accepts one strategy per layer: panning between the two display pages
 * (FBIOPAN_DISPLAY), or a buffered refresh out of a canvas (FBIO_REFRESH).
 * After a pan, FBIO_REFRESH fails with EPERM, so a process must pick one and
 * stay on it.  A plain SDL window uses panning; a client that composites with
 * the TDE calls UseCanvasMode() once, before its first present.
 */
extern SDL_HIFB_API int SDL_HIFB_UseCanvasMode(void);    /* 0 on success */
extern SDL_HIFB_API int SDL_HIFB_InCanvasMode(void);
extern SDL_HIFB_API int SDL_HIFB_PresentCanvas(unsigned int phys, int w, int h);
extern SDL_HIFB_API void SDL_HIFB_ShowLayer(void);

/* Blank every page of the layer and show it.  Usable before SDL_Init(): the
 * frontend's frame otherwise stays on screen until video init, which for a
 * client that loads data first is seconds.  Opens its own descriptor. */
extern SDL_HIFB_API int SDL_HIFB_BlankLayer(void);

/* ---- slots of the TDE layout -------------------------------------------
 * Page 2 carries the client's 8-bit source surface, its HUD layer and the
 * CLUT; page 3 is the composition canvas.  These keep the page numbers and
 * the CLUT offset out of every client.
 */
extern SDL_HIFB_API int SDL_HIFB_GetSurfacePage(SDL_HIFB_Page *page);   /* page 2 */
extern SDL_HIFB_API int SDL_HIFB_GetCanvasPage(SDL_HIFB_Page *page);    /* page 3 */
extern SDL_HIFB_API unsigned int SDL_HIFB_GetClutOffset(void);          /* inside page 2 */

#ifdef __cplusplus
}
#endif

#endif /* SDL_hifb_h_ */

/* vi: set ts=4 sw=4 expandtab: */
