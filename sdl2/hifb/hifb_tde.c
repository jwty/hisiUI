/*
  hifb_tde.c -- TDE jobs over the hifb pages.  See hifb_tde.h.

  Everything here is mechanical: describe a source and a destination surface in
  the vendor's terms, map one operation onto it, and let the caller batch
  operations into a job.  The vendor types never escape this file.
*/

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "hifb_tde.h"
#include "hi_tde_api.h"
#include "hi_tde_type.h"

struct HIFB_Job
{
    TDE_HANDLE handle;
    int open;
};

static int tde_refs;

int HIFB_TDE_Init(void)
{
    if (tde_refs == 0 && HI_TDE2_Open() != 0)
        return -1;

    tde_refs++;
    return 0;
}

void HIFB_TDE_Quit(void)
{
    if (tde_refs > 0 && --tde_refs == 0)
        HI_TDE2_Close();
}

void HIFB_TDE_WaitAll(void)
{
    HI_TDE2_WaitAllDone();
}

static void surface_setup(TDE2_SURFACE_S *out, const HIFB_Surface *in)
{
    memset(out, 0, sizeof(*out));
    out->u32PhyAddr = in->phys;
    switch (in->format)
    {
    case HIFB_SURF_CLUT8:    out->enColorFmt = TDE2_COLOR_FMT_CLUT8;    break;
    case HIFB_SURF_ARGB1555: out->enColorFmt = TDE2_COLOR_FMT_ARGB1555; break;
    case HIFB_SURF_RGB555:   out->enColorFmt = TDE2_COLOR_FMT_RGB555;   break;
    case HIFB_SURF_BGR555:   out->enColorFmt = TDE2_COLOR_FMT_BGR555;   break;
    case HIFB_SURF_RGB565:   out->enColorFmt = TDE2_COLOR_FMT_RGB565;   break;
    case HIFB_SURF_BGR565:   out->enColorFmt = TDE2_COLOR_FMT_BGR565;   break;
    case HIFB_SURF_RGB888:   out->enColorFmt = TDE2_COLOR_FMT_RGB888;   break;
    case HIFB_SURF_BGR888:   out->enColorFmt = TDE2_COLOR_FMT_BGR888;   break;
    case HIFB_SURF_ARGB8888: out->enColorFmt = TDE2_COLOR_FMT_ARGB8888; break;
    case HIFB_SURF_ABGR8888: out->enColorFmt = TDE2_COLOR_FMT_ABGR8888; break;
    case HIFB_SURF_RGBA8888: out->enColorFmt = TDE2_COLOR_FMT_RGBA8888; break;
    case HIFB_SURF_BGRA8888: out->enColorFmt = TDE2_COLOR_FMT_BGRA8888; break;
    default:                 out->enColorFmt = TDE2_COLOR_FMT_ARGB1555; break;
    }
    out->u32Width = (HI_U32)in->w;
    out->u32Height = (HI_U32)in->h;
    /* Strides are bytes in the vendor API: 64 for a 64-pixel CLUT8 surface,
     * 2560 for the 1280-pixel ARGB1555 canvas. */
    out->u32Stride = (HI_U32)in->stride;
    out->pu8ClutPhyAddr = (HI_U8 *)(uintptr_t)in->clut_phys;
    out->bYCbCrClut = HI_FALSE;
    out->bAlphaMax255 = HI_TRUE;
}

static void opt_setup(TDE2_OPT_S *opt, const HIFB_Op *op, int resized)
{
    memset(opt, 0, sizeof(*opt));

    opt->bResize = resized ? HI_TRUE : HI_FALSE;
    /* There is no "linear" mode in the vendor API: filtering colour is what
     * bilinear scaling means here (ALPHA filters alpha, BOTH filters both). */
    opt->enFilterMode = op->linear ? TDE2_FILTER_MODE_COLOR
                                   : TDE2_FILTER_MODE_NONE;
    switch (op->mirror)
    {
    case 1:  opt->enMirror = TDE2_MIRROR_HORIZONTAL; break;
    case 2:  opt->enMirror = TDE2_MIRROR_VERTICAL;   break;
    case 3:  opt->enMirror = TDE2_MIRROR_BOTH;       break;
    default: opt->enMirror = TDE2_MIRROR_NONE;       break;
    }
    opt->bClutReload = op->clut_reload ? HI_TRUE : HI_FALSE;
    if (op->blend)
    {
        /* source-over: the engine's NONE command is fs: sa, fd: 1.0-sa.  A
         * global alpha (SDL's texture alpha mod) multiplies the source alpha,
         * so it can ride along with per-pixel blending. */
        opt->enAluCmd = TDE2_ALUCMD_BLEND;
        opt->stBlendOpt.eBlendCmd = TDE2_BLENDCMD_NONE;

        if (op->alpha >= 0)
        {
            opt->stBlendOpt.bGlobalAlphaEnable = HI_TRUE;
            opt->u8GlobalAlpha = (HI_U8)op->alpha;
        }
        else
        {
            opt->stBlendOpt.bGlobalAlphaEnable = HI_FALSE;
        }
    }
    else
    {
        opt->enAluCmd = (op->alpha >= 0) ? TDE2_ALUCMD_BLEND : TDE2_ALUCMD_NONE;

        if (op->alpha >= 0)
        {
            opt->stBlendOpt.bGlobalAlphaEnable = HI_TRUE;
            opt->stBlendOpt.eBlendCmd = TDE2_BLENDCMD_NONE;
            opt->u8GlobalAlpha = (HI_U8)op->alpha;
        }
    }

    if (op->colorkey >= 0)
    {
        /* Key one palette index (the hardware compares the CLUT entry, so the
         * mask selects the index range 0..0 with mask 0xff). */
        opt->enColorKeyMode = TDE2_COLORKEY_MODE_FOREGROUND;
        opt->unColorKeyValue.struCkClut.stClut.bCompIgnore = 0;
        opt->unColorKeyValue.struCkClut.stClut.bCompOut = 0;
        opt->unColorKeyValue.struCkClut.stClut.u8CompMin = (HI_U8)op->colorkey;
        opt->unColorKeyValue.struCkClut.stClut.u8CompMax = (HI_U8)op->colorkey;
        opt->unColorKeyValue.struCkClut.stClut.u8CompMask = 0xff;
        opt->unColorKeyValue.struCkClut.stAlpha.bCompIgnore = 1;
    }
}

HIFB_Job *HIFB_TDE_Begin(void)
{
    HIFB_Job *job;
    TDE_HANDLE handle;

    if (tde_refs <= 0)
        return NULL;

    handle = HI_TDE2_BeginJob();
    if (handle == HI_ERR_TDE_INVALID_HANDLE)
        return NULL;

    job = (HIFB_Job *)malloc(sizeof(*job));
    if (!job)
    {
        HI_TDE2_CancelJob(handle);
        return NULL;
    }

    job->handle = handle;
    job->open = 1;
    return job;
}

int HIFB_TDE_Blit(HIFB_Job *job, const HIFB_Op *op)
{
    TDE2_SURFACE_S s, d;
    TDE2_RECT_S sr, dr;
    TDE2_OPT_S opt;
    int resized;

    if (!job || !job->open || !op || !op->src || !op->dst)
        return -1;

    surface_setup(&s, op->src);
    surface_setup(&d, op->dst);

    sr = (TDE2_RECT_S){ op->src_rect.x, op->src_rect.y, op->src_rect.w,
                        op->src_rect.h };
    dr = (TDE2_RECT_S){ op->dst_rect.x, op->dst_rect.y, op->dst_rect.w,
                        op->dst_rect.h };

    resized = (op->src_rect.w != op->dst_rect.w
               || op->src_rect.h != op->dst_rect.h);

    opt_setup(&opt, op, resized);

    if (HI_TDE2_Bitblit(job->handle, &d, &dr, &s, &sr, &d, &dr, &opt) != 0)
        return -1;

    return 0;
}

int HIFB_TDE_Fill(HIFB_Job *job, const HIFB_Surface *dst,
                  const SDL_Rect *rect, unsigned short color, int alpha)
{
    TDE2_SURFACE_S d;
    TDE2_RECT_S dr;
    TDE2_FILLCOLOR_S fill;
    TDE2_OPT_S opt;

    if (!job || !job->open || !dst || !rect)
        return -1;

    surface_setup(&d, dst);
    dr = (TDE2_RECT_S){ rect->x, rect->y, rect->w, rect->h };

    memset(&fill, 0, sizeof(fill));
    fill.enColorFmt = TDE2_COLOR_FMT_ARGB1555;
    fill.u32FillColor = color;

    memset(&opt, 0, sizeof(opt));
    opt.enAluCmd = (alpha >= 0) ? TDE2_ALUCMD_BLEND : TDE2_ALUCMD_NONE;

    if (alpha >= 0)
    {
        opt.stBlendOpt.bGlobalAlphaEnable = HI_TRUE;
        opt.stBlendOpt.eBlendCmd = TDE2_BLENDCMD_NONE;
        opt.u8GlobalAlpha = (HI_U8)alpha;
    }

    if (HI_TDE2_SolidDraw(job->handle, &d, &dr, &d, &dr, &fill, &opt) != 0)
        return -1;

    return 0;
}

int HIFB_TDE_End(HIFB_Job *job, int wait, HIFB_Token *token)
{
    int rc;

    if (!job || !job->open)
        return -1;

    if (token)
        token->handle = (void *)(uintptr_t)job->handle;

    rc = HI_TDE2_EndJob(job->handle, HI_TRUE, wait ? HI_TRUE : HI_FALSE, 1000);

    job->open = 0;
    free(job);

    return (rc == 0) ? 0 : -1;
}

void HIFB_TDE_Wait(const HIFB_Token *token)
{
    if (token && token->handle)
        HI_TDE2_WaitForDone((TDE_HANDLE)(uintptr_t)token->handle);
}

int HIFB_TDE_SetPalette(void *clut_addr, const SDL_Palette *palette)
{
    unsigned int *clut = (unsigned int *)clut_addr;
    int i;

    if (!clut || !palette)
        return -1;

    for (i = 0; i < 256 && i < palette->ncolors; i++)
    {
        clut[i] = 0xff000000u | ((unsigned int)palette->colors[i].r << 16)
                  | ((unsigned int)palette->colors[i].g << 8)
                  | palette->colors[i].b;
    }

    return 0;
}

void HIFB_TDE_Cancel(HIFB_Job *job)
{
    if (!job)
        return;

    if (job->open)
    {
        HI_TDE2_CancelJob(job->handle);
        job->open = 0;
    }

    free(job);
}

/* vi: set ts=4 sw=4 expandtab: */
