/*
  hifb_tde.h -- compositing primitives for the hifb pages.

  The hifb driver owns the layer's pages and does not decide what goes on
  them.  This library sits one level above it: it turns "blit this source rect
  to that destination rect, optionally scaled / alpha-blended / colour-keyed"
  into a TDE job, and leaves *policy* -- which rects, in what order, with which
  palette -- to the caller.

  It depends on SDL only for the page addresses (SDL_hifb.h); the vendor TDE
  libraries are linked by whoever uses it.  The driver's own renderer and a
  port both use it.
*/

#ifndef HIFB_TDE_H
#define HIFB_TDE_H

#include "SDL_hifb.h"
#include "SDL_rect.h"
#include "SDL_pixels.h"

#ifndef HIFB_TDE_API
#define HIFB_TDE_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    HIFB_SURF_CLUT8 = 1,      /* 8-bit indexed, needs clut_phys */
    HIFB_SURF_ARGB1555,       /* 16-bit, the hifb canvas format */
    HIFB_SURF_RGB555,
    HIFB_SURF_BGR555,
    HIFB_SURF_RGB565,
    HIFB_SURF_BGR565,
    HIFB_SURF_RGB888,
    HIFB_SURF_BGR888,
    HIFB_SURF_ARGB8888,
    HIFB_SURF_ABGR8888,
    HIFB_SURF_RGBA8888,
    HIFB_SURF_BGRA8888
} HIFB_Format;

typedef struct HIFB_Surface
{
    unsigned int phys;       /* TDE surface address */
    unsigned int clut_phys;  /* CLUT8: address of the 256-entry CLUT */
    int w, h;                /* extent in pixels */
    int stride;              /* row length in bytes (the hardware may pad it) */
    HIFB_Format format;
} HIFB_Surface;

typedef struct HIFB_Op
{
    const HIFB_Surface *dst;
    SDL_Rect dst_rect;

    const HIFB_Surface *src;
    SDL_Rect src_rect;

    int linear;              /* 0 = nearest (default for this panel) */
    int alpha;               /* <0 = opaque; 0..255 = global alpha blend */
    int blend;               /* 1 = per-pixel alpha (source-over) */
    int mirror;              /* 0 none, 1 horizontal, 2 vertical, 3 both */
    int colorkey;            /* <0 = none; else the CLUT index keyed out */
    int clut_reload;         /* CLUT8: reload the hardware CLUT before the op */
} HIFB_Op;

typedef struct HIFB_Job HIFB_Job;

/* Completion token for a job submitted without waiting. */
typedef struct HIFB_Token
{
    void *handle;
} HIFB_Token;

/* Open/close the TDE device.  Reference counted; Init returns 0 on success. */
int  HIFB_TDE_API HIFB_TDE_Init(void);
void HIFB_TDE_API HIFB_TDE_Quit(void);

/* A job is a batch of operations submitted together.  NULL if the TDE cannot
 * be opened. */
HIFB_TDE_API HIFB_Job *HIFB_TDE_Begin(void);

/* Queue one operation.  Returns 0 on success. */
int  HIFB_TDE_API HIFB_TDE_Blit(HIFB_Job *job, const HIFB_Op *op);

/* Queue a filled rectangle; alpha < 0 means opaque. */
int  HIFB_TDE_API HIFB_TDE_Fill(HIFB_Job *job, const HIFB_Surface *dst,
                   const SDL_Rect *rect, unsigned short color, int alpha);

/* Submit.  wait != 0 blocks until it is complete.  wait == 0 submits and
 * returns a token for HIFB_TDE_Wait(); the token may be NULL if the caller
 * does not need to wait on that job specifically (HIFB_TDE_WaitAll() covers
 * everything).  The job is freed either way.  Returns 0 on success. */
int  HIFB_TDE_API HIFB_TDE_End(HIFB_Job *job, int wait, HIFB_Token *token);

/* Block until the job behind a token has completed. */
void HIFB_TDE_API HIFB_TDE_Wait(const HIFB_Token *token);

/* Write a 256-entry CLUT in the hardware's format (0xAARRGGBB words) through
 * the mapped (virtual) address of the CLUT, not its physical one. */
int  HIFB_TDE_API HIFB_TDE_SetPalette(void *clut, const SDL_Palette *palette);

/* Abandon a job that has not been submitted. */
void HIFB_TDE_API HIFB_TDE_Cancel(HIFB_Job *job);

/* Block until every outstanding job is done (used before reading a surface
 * back with the CPU). */
void HIFB_TDE_API HIFB_TDE_WaitAll(void);

#ifdef __cplusplus
}
#endif

#endif /* HIFB_TDE_H */

/* vi: set ts=4 sw=4 expandtab: */
