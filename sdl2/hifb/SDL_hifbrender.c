/*
  SDL renderer backend for hifb: TDE operations into the layer's canvas page.
  The driver itself is SDL_hifbvideo.c.
*/

#include "../../SDL_internal.h"

#if SDL_VIDEO_DRIVER_HIFB

#include "SDL_video.h"
#include "SDL_hints.h"
#include "../SDL_sysvideo.h"
#include "../../events/SDL_events_c.h"
#include "SDL_hifb.h"
#include "SDL_hifb_internal.h"
#include "hifb.h"
#include "hifb_tde.h"
#include "hifb_mmz.h"
#include "../../render/SDL_sysrender.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/*
  TDE-backed SDL_Renderer for hifb.

  Draws straight into the hifb canvas page (page 3, ARGB1555, physical address
  known) with TDE operations, and presents with FBIO_REFRESH.  Textures live in
  MMZ so the TDE can read them; a texture that cannot be allocated there is a
  hard failure at creation rather than a silent slow path.

  Operations the TDE cannot express (colour modulation, additive/modulated
  blending, rotation, XRGB source-over) are composited on the CPU; see the
  [CPU] tags below.  Render targets are the one unsupported feature, and they
  are not advertised.  Creation is gated on SDL_RENDER_DRIVER=hifb, so an
  unaware application keeps getting the software renderer.
*/

typedef struct HIFB_RenderData
{
    int canvas_ready;
    int canvas_w, canvas_h;
    unsigned char *canvas;
    unsigned int canvas_phys;
    SDL_Rect viewport;
    SDL_bool clip_enabled;
    SDL_Rect clip;
    Uint8 cr, cg, cb, ca;
} HIFB_RenderData;

typedef struct HIFB_TexData
{
    HIFB_MMZ_Block block;
    Uint32 format;
    SDL_ScaleMode scale_mode;
    int w, h;
    void *locked;
    int locked_pitch;
} HIFB_TexData;

static int HIFB_RenderFormat(Uint32 format, HIFB_Format *out)
{
    switch (format)
    {
    case SDL_PIXELFORMAT_ARGB1555: *out = HIFB_SURF_ARGB1555; return 0;
    case SDL_PIXELFORMAT_RGB555:   *out = HIFB_SURF_RGB555;   return 0;
    case SDL_PIXELFORMAT_BGR555:   *out = HIFB_SURF_BGR555;   return 0;
    case SDL_PIXELFORMAT_RGB565:   *out = HIFB_SURF_RGB565;   return 0;
    case SDL_PIXELFORMAT_BGR565:   *out = HIFB_SURF_BGR565;   return 0;
    /* SDL_PIXELFORMAT_RGB888 is 32-bit XRGB (4 bytes per pixel), not the
     * TDE's 24-bit packed RGB888.  Its memory layout matches ARGB8888 with an
     * unused X byte, so opaque copies map straight through; for blending the
     * X byte (0) cannot stand in for alpha, so those go to the CPU path. */
    case SDL_PIXELFORMAT_RGB888:   *out = HIFB_SURF_ARGB8888; return 0;
    case SDL_PIXELFORMAT_ARGB8888: *out = HIFB_SURF_ARGB8888; return 0;
    case SDL_PIXELFORMAT_ABGR8888: *out = HIFB_SURF_ABGR8888; return 0;
    case SDL_PIXELFORMAT_RGBA8888: *out = HIFB_SURF_RGBA8888; return 0;
    case SDL_PIXELFORMAT_BGRA8888: *out = HIFB_SURF_BGRA8888; return 0;
    default: return -1;
    }
}

static unsigned short HIFB_Color555(Uint8 r, Uint8 g, Uint8 b)
{
    return (unsigned short)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
}

static SDL_Rect HIFB_ClipToViewport(HIFB_RenderData *data, const SDL_Rect *r)
{
    SDL_Rect out = *r;
    SDL_Rect vp = data->viewport;

    if (out.x < vp.x)
    {
        out.w -= vp.x - out.x;
        out.x = vp.x;
    }
    if (out.y < vp.y)
    {
        out.h -= vp.y - out.y;
        out.y = vp.y;
    }
    if (out.x + out.w > vp.x + vp.w)
        out.w = vp.x + vp.w - out.x;
    if (out.y + out.h > vp.y + vp.h)
        out.h = vp.y + vp.h - out.y;
    if (data->clip_enabled)
    {
        const SDL_Rect c = data->clip;

        if (out.x < c.x)
        {
            out.w -= c.x - out.x;
            out.x = c.x;
        }
        if (out.y < c.y)
        {
            out.h -= c.y - out.y;
            out.y = c.y;
        }
        if (out.x + out.w > c.x + c.w)
            out.w = c.x + c.w - out.x;
        if (out.y + out.h > c.y + c.h)
            out.h = c.y + c.h - out.y;
    }

    if (out.w < 0) out.w = 0;
    if (out.h < 0) out.h = 0;
    return out;
}

static int HIFB_RenderCanvasInit(SDL_Renderer *renderer)
{
    HIFB_RenderData *data = (HIFB_RenderData *)renderer->driverdata;
    SDL_HIFB_Page page;

    if (data->canvas_ready)
        return 0;

    if (SDL_HIFB_UseCanvasMode() < 0)
    {
        /* SDL_SetError formats into the buffer SDL_GetError() returns. */
        char why[192];

        SDL_snprintf(why, sizeof(why), "%s", SDL_GetError());
        return SDL_SetError("hifb renderer: %s", why);
    }

    if (SDL_HIFB_GetCanvasPage(&page) < 0)
        return SDL_SetError("hifb renderer: no canvas page");

    data->canvas = (unsigned char *)page.pixels;
    data->canvas_phys = page.phys;
    data->canvas_w = HIFB_WIDTH;
    data->canvas_h = HIFB_HEIGHT;

    /* Fill both display buffers with black before the layer is shown: showing
     * it scans out whatever the previous owner left there. */
    memset(data->canvas, 0, (size_t)SDL_HIFB_GetLineLength() * HIFB_HEIGHT);
    SDL_HIFB_PresentCanvas(data->canvas_phys, HIFB_WIDTH, HIFB_HEIGHT);
    SDL_HIFB_PresentCanvas(data->canvas_phys, HIFB_WIDTH, HIFB_HEIGHT);
    SDL_HIFB_ShowLayer();
    SDL_HIFB_PresentCanvas(data->canvas_phys, HIFB_WIDTH, HIFB_HEIGHT);

    data->canvas_ready = 1;
    return 0;
}

static int HIFB_RenderGetOutputSize(SDL_Renderer *renderer, int *w, int *h)
{
    (void)renderer;
    *w = HIFB_WIDTH;
    *h = HIFB_HEIGHT;
    return 0;
}

static int HIFB_RenderCreateTexture(SDL_Renderer *renderer, SDL_Texture *texture)
{
    HIFB_TexData *tex;
    HIFB_Format fmt;
    size_t bytes;
    Uint32 bpp;

    if (HIFB_RenderFormat(texture->format, &fmt) < 0)
        return SDL_SetError("hifb renderer: unsupported texture format %s",
                            SDL_GetPixelFormatName(texture->format));

    bpp = SDL_BYTESPERPIXEL(texture->format);
    bytes = (size_t)texture->w * texture->h * bpp;

    tex = (HIFB_TexData *)SDL_calloc(1, sizeof(*tex));
    if (!tex)
        return SDL_OutOfMemory();

    if (HIFB_MMZ_Alloc(bytes, 0, &tex->block) != 0)
    {
        SDL_free(tex);
        return SDL_SetError("hifb renderer: MMZ allocation of %zu bytes failed",
                            bytes);
    }

    if (SDL_getenv("SDL_HIFB_DEBUG_RECTS"))
        SDL_Log("hifb texture: %s %dx%d", SDL_GetPixelFormatName(texture->format),
                texture->w, texture->h);

    tex->format = texture->format;
    tex->w = texture->w;
    tex->h = texture->h;

    texture->driverdata = tex;
    return 0;
}

static void HIFB_RenderDestroyTexture(SDL_Renderer *renderer, SDL_Texture *texture)
{
    HIFB_TexData *tex = (HIFB_TexData *)texture->driverdata;

    (void)renderer;

    if (tex)
    {
        HIFB_MMZ_Free(&tex->block);
        SDL_free(tex);
        texture->driverdata = NULL;
    }
}

static int HIFB_RenderUpdateTexture(SDL_Renderer *renderer, SDL_Texture *texture,
                                    const SDL_Rect *rect, const void *pixels,
                                    int pitch)
{
    HIFB_TexData *tex = (HIFB_TexData *)texture->driverdata;
    const int bpp = SDL_BYTESPERPIXEL(texture->format);
    const int w = rect ? rect->w : texture->w;
    const int h = rect ? rect->h : texture->h;
    const int x = rect ? rect->x : 0;
    const int y = rect ? rect->y : 0;

    (void)renderer;

    if (!tex || !pixels)
        return -1;

    for (int row = 0; row < h; row++)
    {
        memcpy((Uint8 *)tex->block.virt + (size_t)(y + row) * tex->w * bpp
                   + (size_t)x * bpp,
               (const Uint8 *)pixels + (size_t)row * pitch, (size_t)w * bpp);
    }

    /* the mapping is uncached, so the TDE sees these writes immediately; a
     * cached mapping would need a flush here */
    return 0;
}

static int HIFB_RenderLockTexture(SDL_Renderer *renderer, SDL_Texture *texture,
                                  const SDL_Rect *rect, void **pixels, int *pitch)
{
    HIFB_TexData *tex = (HIFB_TexData *)texture->driverdata;
    const int bpp = SDL_BYTESPERPIXEL(texture->format);
    const int x = rect ? rect->x : 0;
    const int y = rect ? rect->y : 0;

    (void)renderer;

    if (!tex)
        return -1;

    tex->locked = (Uint8 *)tex->block.virt + (size_t)y * tex->w * bpp
                  + (size_t)x * bpp;
    tex->locked_pitch = tex->w * bpp;

    *pixels = tex->locked;
    *pitch = tex->locked_pitch;
    return 0;
}

static void HIFB_RenderUnlockTexture(SDL_Renderer *renderer, SDL_Texture *texture)
{
    HIFB_TexData *tex = (HIFB_TexData *)texture->driverdata;

    (void)renderer;

    if (tex)
        tex->locked = NULL;
}

/* SDL calls this op unconditionally (SDL_SetTextureScaleMode has no NULL
 * check), so leaving it unassigned is a jump to address 0 in any client that
 * sets a scale mode -- which is every port using a streaming texture. */
static void HIFB_RenderSetTextureScaleMode(SDL_Renderer *renderer,
                                           SDL_Texture *texture,
                                           SDL_ScaleMode scaleMode)
{
    HIFB_TexData *tex = (HIFB_TexData *)texture->driverdata;

    (void)renderer;

    if (tex)
        tex->scale_mode = scaleMode;
}

static int HIFB_RenderQueueSetViewport(SDL_Renderer *renderer, SDL_RenderCommand *cmd)
{
    HIFB_RenderData *data = (HIFB_RenderData *)renderer->driverdata;

    data->viewport = cmd->data.viewport.rect;
    return 0;
}

static int HIFB_RenderQueueSetDrawColor(SDL_Renderer *renderer, SDL_RenderCommand *cmd)
{
    HIFB_RenderData *data = (HIFB_RenderData *)renderer->driverdata;

    data->cr = cmd->data.color.r;
    data->cg = cmd->data.color.g;
    data->cb = cmd->data.color.b;
    data->ca = cmd->data.color.a;
    return 0;
}

static int HIFB_RenderFillOne(HIFB_RenderData *data, HIFB_Surface *canvas,
                              SDL_Rect r, unsigned short color)
{
    HIFB_Job *job;

    r = HIFB_ClipToViewport(data, &r);
    if (r.w <= 0 || r.h <= 0)
        return 0;

    job = HIFB_TDE_Begin();
    if (!job)
        return SDL_SetError("hifb renderer: no TDE job");
    if (HIFB_TDE_Fill(job, canvas, &r, color, -1) != 0)
    {
        HIFB_TDE_Cancel(job);
        return SDL_SetError("hifb renderer: fill failed");
    }
    HIFB_TDE_End(job, 0, NULL);
    return 0;
}

static void HIFB_RenderCanvasSurface(HIFB_RenderData *data, HIFB_Surface *canvas)
{
    canvas->phys = data->canvas_phys;
    canvas->clut_phys = 0;
    canvas->w = data->canvas_w;
    canvas->h = data->canvas_h;
    canvas->stride = (int)SDL_HIFB_GetLineLength();
    canvas->format = HIFB_SURF_ARGB1555;
}

typedef struct HIFB_CopyExData
{
    SDL_Rect srcrect;
    SDL_Rect dstrect;
    double angle;
    SDL_FPoint center;
    SDL_RendererFlip flip;
} HIFB_CopyExData;

static int HIFB_RenderQueueCopyEx(SDL_Renderer *renderer, SDL_RenderCommand *cmd,
                                  SDL_Texture *texture, const SDL_Rect *srcrect,
                                  const SDL_FRect *dstrect, const double angle,
                                  const SDL_FPoint *center,
                                  const SDL_RendererFlip flip, float scale_x,
                                  float scale_y)
{
    HIFB_CopyExData *v = (HIFB_CopyExData *)SDL_AllocateRenderVertices(
        renderer, sizeof(*v), 0, &cmd->data.draw.first);

    (void)texture; (void)scale_x; (void)scale_y;

    if (!v)
        return -1;

    cmd->data.draw.count = 1;
    SDL_memcpy(&v->srcrect, srcrect, sizeof(SDL_Rect));
    v->dstrect.x = (int)dstrect->x;
    v->dstrect.y = (int)dstrect->y;
    v->dstrect.w = (int)dstrect->w;
    v->dstrect.h = (int)dstrect->h;
    v->angle = angle;
    SDL_memcpy(&v->center, center, sizeof(SDL_FPoint));
    v->flip = flip;

    return 0;
}

/* [CPU] Reads the canvas back through SDL_ConvertPixels after waiting for the
 * queue; there is no TDE read-back into client memory. */
static int HIFB_RenderReadPixels(SDL_Renderer *renderer, const SDL_Rect *rect,
                                 Uint32 format, void *pixels, int pitch)
{
    HIFB_RenderData *data = (HIFB_RenderData *)renderer->driverdata;
    SDL_Rect r;
    Uint8 *src;

    if (!data->canvas_ready)
        return SDL_SetError("hifb renderer: canvas not initialised");

    /* Jobs are submitted asynchronously; a read-back has to wait for them or
     * it samples a half-drawn canvas. */
    HIFB_TDE_WaitAll();
    __asm__ __volatile__("dsb" ::: "memory");

    r = rect ? *rect : (SDL_Rect){ 0, 0, data->canvas_w, data->canvas_h };
    src = data->canvas + (size_t)r.y * SDL_HIFB_GetLineLength()
          + (size_t)r.x * 2;

    return SDL_ConvertPixels(r.w, r.h, SDL_PIXELFORMAT_ARGB1555, src,
                             (int)SDL_HIFB_GetLineLength(), format, pixels, pitch);
}

static int HIFB_RenderPresent(SDL_Renderer *renderer)
{
    HIFB_RenderData *data = (HIFB_RenderData *)renderer->driverdata;

    if (!data->canvas_ready)
        return -1;

    HIFB_TDE_WaitAll();

    /* SDL_HIFB_DUMP_CANVAS=<path> writes the canvas once, in ARGB1555, so a
     * problem can be told apart from capture-card artifacts. */
    {
        const char *dump = SDL_getenv("SDL_HIFB_DUMP_CANVAS");
        static int dumped, frames;

        if (dump && !dumped && ++frames == 120)
        {
            FILE *f = fopen(dump, "wb");

            if (f)
            {
                fwrite(data->canvas, 1,
                       (size_t)SDL_HIFB_GetLineLength() * data->canvas_h, f);
                fclose(f);
                dumped = 1;
            }
        }
    }

    return SDL_HIFB_PresentCanvas(data->canvas_phys, data->canvas_w,
                                  data->canvas_h) == 0 ? 0 : -1;
}

static void HIFB_RenderDestroy(SDL_Renderer *renderer)
{
    HIFB_RenderData *data = (HIFB_RenderData *)renderer->driverdata;

    if (data)
    {
        SDL_free(data);
        renderer->driverdata = NULL;
    }
}


/* ---- queue model -------------------------------------------------------
 * Geometry is stored in the command's vertex block and the drawing happens in
 * RunCommandQueue, so SETDRAWCOLOR / CLEAR / COPY execute in the order the
 * application issued them.  Executing at queue time is not possible:
 * SDL_RenderClear is a queued command, so a clear would land after the draws
 * it is meant to precede.
 */

static int HIFB_RenderQFillRects(SDL_Renderer *renderer, SDL_RenderCommand *cmd,
                                 const SDL_FRect *rects, int count)
{
    SDL_Rect *verts = (SDL_Rect *)SDL_AllocateRenderVertices(
        renderer, (size_t)count * sizeof(SDL_Rect), 0, &cmd->data.draw.first);

    if (!verts)
        return -1;

    cmd->data.draw.count = count;

    for (int i = 0; i < count; i++)
    {
        verts[i].x = (int)rects[i].x;
        verts[i].y = (int)rects[i].y;
        verts[i].w = SDL_max((int)rects[i].w, 1);
        verts[i].h = SDL_max((int)rects[i].h, 1);
    }

    return 0;
}

static int HIFB_RenderQCopy(SDL_Renderer *renderer, SDL_RenderCommand *cmd,
                            SDL_Texture *texture, const SDL_Rect *srcrect,
                            const SDL_FRect *dstrect)
{
    SDL_Rect *verts = (SDL_Rect *)SDL_AllocateRenderVertices(
        renderer, 2 * sizeof(SDL_Rect), 0, &cmd->data.draw.first);

    (void)texture;

    if (!verts)
        return -1;

    cmd->data.draw.count = 1;

    SDL_memcpy(&verts[0], srcrect, sizeof(SDL_Rect));
    verts[1].x = (int)dstrect->x;
    verts[1].y = (int)dstrect->y;
    verts[1].w = (int)dstrect->w;
    verts[1].h = (int)dstrect->h;

    return 0;
}

static int HIFB_RenderQPoints(SDL_Renderer *renderer, SDL_RenderCommand *cmd,
                              const SDL_FPoint *points, int count)
{
    SDL_Point *verts = (SDL_Point *)SDL_AllocateRenderVertices(
        renderer, (size_t)count * sizeof(SDL_Point), 0, &cmd->data.draw.first);

    if (!verts)
        return -1;

    cmd->data.draw.count = count;

    for (int i = 0; i < count; i++)
    {
        verts[i].x = (int)points[i].x;
        verts[i].y = (int)points[i].y;
    }

    return 0;
}

static SDL_RendererFlip HIFB_FlipFromMirror(int mirror)
{
    return (SDL_RendererFlip)((mirror & 1 ? SDL_FLIP_HORIZONTAL : 0)
                              | (mirror & 2 ? SDL_FLIP_VERTICAL : 0));
}

/* [CPU] CPU compositor: everything the TDE cannot do -- colour modulation,
 * additive and modulated blending, XRGB source-over, rotation.  Tagged [CPU]
 * so `grep -rn '\[CPU\]'` lists every path that bypasses the engine.  Nearest
 * sampling; the cost is proportional to the destination area, which is what
 * sprites and UI are.  Angles arrive clockwise in degrees (SDL's convention)
 * about `center`, which is relative to the destination rect's top-left; NULL
 * means its middle.
 */
static int HIFB_RenderSoftwareCopy(HIFB_RenderData *data, SDL_Texture *texture,
                                   SDL_Rect src, SDL_Rect dst, double angle,
                                   const SDL_FPoint *center,
                                   SDL_RendererFlip flip,
                                   Uint8 mr, Uint8 mg, Uint8 mb, Uint8 ma,
                                   SDL_BlendMode blend)
{
    HIFB_TexData *tex = (HIFB_TexData *)texture->driverdata;
    const int bpp = SDL_BYTESPERPIXEL(tex->format);
    const int spitch = tex->w * bpp;
    const int line = (int)SDL_HIFB_GetLineLength();
    const double cx = dst.x + (center ? center->x : dst.w / 2.0f);
    const double cy = dst.y + (center ? center->y : dst.h / 2.0f);
    const double rad = angle * 3.14159265358979323846 / 180.0;
    const double cc = cos(rad), ss = sin(rad);
    const double dst_x1 = dst.x + dst.w, dst_y1 = dst.y + dst.h;
    Uint8 *tmp;
    int x0, y0, x1, y1;

    if (src.w <= 0 || src.h <= 0 || dst.w <= 0 || dst.h <= 0)
        return 0;

    /* The TDE is a second producer on this canvas.  Queued fills and copies
     * run asynchronously, so a CPU composite that starts now would be
     * overwritten when they land -- let them finish first. */
    HIFB_TDE_WaitAll();

    if (SDL_getenv("SDL_HIFB_DEBUG_RECTS"))
        SDL_Log("hifb swcopy: %d,%d %dx%d -> %d,%d %dx%d angle %.1f blend %d",
                src.x, src.y, src.w, src.h, dst.x, dst.y, dst.w, dst.h,
                angle, (int)blend);

    tmp = (Uint8 *)SDL_malloc((size_t)src.w * src.h * 4);
    if (!tmp)
        return SDL_OutOfMemory();

    if (SDL_ConvertPixels(src.w, src.h, tex->format,
                          (Uint8 *)tex->block.virt + (size_t)src.y * spitch
                              + (size_t)src.x * bpp,
                          spitch, SDL_PIXELFORMAT_ARGB8888, tmp, src.w * 4) != 0)
    {
        SDL_free(tmp);
        return -1;
    }

    if (angle != 0.0)
    {
        double minx = 1e9, miny = 1e9, maxx = -1e9, maxy = -1e9;

        for (int i = 0; i < 4; i++)
        {
            const double px = ((i & 1) ? dst_x1 : dst.x) - cx;
            const double py = ((i & 2) ? dst_y1 : dst.y) - cy;
            const double qx = cx + px * cc - py * ss;
            const double qy = cy + px * ss + py * cc;

            if (qx < minx) minx = qx;
            if (qy < miny) miny = qy;
            if (qx > maxx) maxx = qx;
            if (qy > maxy) maxy = qy;
        }
        x0 = (int)floor(minx); y0 = (int)floor(miny);
        x1 = (int)ceil(maxx);  y1 = (int)ceil(maxy);
    }
    else
    {
        x0 = dst.x; y0 = dst.y; x1 = dst_x1; y1 = dst_y1;
    }

    if (x0 < data->viewport.x) x0 = data->viewport.x;
    if (y0 < data->viewport.y) y0 = data->viewport.y;
    if (x1 > data->viewport.x + data->viewport.w)
        x1 = data->viewport.x + data->viewport.w;
    if (y1 > data->viewport.y + data->viewport.h)
        y1 = data->viewport.y + data->viewport.h;
    if (data->clip_enabled)
    {
        if (x0 < data->clip.x) x0 = data->clip.x;
        if (y0 < data->clip.y) y0 = data->clip.y;
        if (x1 > data->clip.x + data->clip.w) x1 = data->clip.x + data->clip.w;
        if (y1 > data->clip.y + data->clip.h) y1 = data->clip.y + data->clip.h;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > data->canvas_w) x1 = data->canvas_w;
    if (y1 > data->canvas_h) y1 = data->canvas_h;

    for (int y = y0; y < y1; y++)
    {
        for (int x = x0; x < x1; x++)
        {
            /* inverse rotation: canvas pixel -> unrotated destination point */
            const double px = x - cx, py = y - cy;
            const double rx = px * cc + py * ss + cx;
            const double ry = -px * ss + py * cc + cy;
            double u, v;
            int mx, my, r, g, b, a;
            Uint32 p;
            Uint16 *dp;

            if (rx < dst.x || rx >= dst_x1 || ry < dst.y || ry >= dst_y1)
                continue;

            u = (rx - dst.x) / dst.w;
            v = (ry - dst.y) / dst.h;
            if (flip & SDL_FLIP_HORIZONTAL) u = 1.0 - u;
            if (flip & SDL_FLIP_VERTICAL) v = 1.0 - v;
            mx = (int)(u * src.w);
            my = (int)(v * src.h);
            if (mx < 0) mx = 0; else if (mx >= src.w) mx = src.w - 1;
            if (my < 0) my = 0; else if (my >= src.h) my = src.h - 1;

            p = ((const Uint32 *)(tmp + (size_t)my * src.w * 4))[mx];
            r = (int)((p >> 16) & 0xff) * mr / 255;
            g = (int)((p >> 8) & 0xff) * mg / 255;
            b = (int)(p & 0xff) * mb / 255;
            a = (int)((p >> 24) & 0xff) * ma / 255;

            dp = (Uint16 *)(void *)(data->canvas + (size_t)y * line
                                    + (size_t)x * 2);

            if (blend != SDL_BLENDMODE_NONE)
            {
                int dr = ((*dp >> 10) & 31) * 255 / 31;
                int dg = ((*dp >> 5) & 31) * 255 / 31;
                int db = (*dp & 31) * 255 / 31;

                if (blend == SDL_BLENDMODE_ADD)
                {
                    r = r * a / 255 + dr;
                    g = g * a / 255 + dg;
                    b = b * a / 255 + db;
                }
                else if (blend == SDL_BLENDMODE_MOD || blend == SDL_BLENDMODE_MUL)
                {
                    /* the canvas is opaque, so MUL's destination-alpha term
                     * is 1 and it collapses to MOD */
                    r = r * dr / 255;
                    g = g * dg / 255;
                    b = b * db / 255;
                }
                else
                {
                    r = (r * a + dr * (255 - a)) / 255;
                    g = (g * a + dg * (255 - a)) / 255;
                    b = (b * a + db * (255 - a)) / 255;
                }
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
            }

            *dp = (Uint16)(0x8000 | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
        }
    }

    /* Drain the write-combining buffer: the next reader is the TDE or the
     * layer's refresh, neither of which sees pending CPU stores. */
    __asm__ __volatile__("dsb" ::: "memory");

    SDL_free(tmp);
    return 0;
}

static int HIFB_RenderCopyOp(HIFB_RenderData *data, HIFB_Surface *canvas,
                             SDL_Texture *texture, SDL_Rect srcrect,
                             SDL_Rect dst, SDL_BlendMode blend,
                             Uint8 mr, Uint8 mg, Uint8 mb, Uint8 ma,
                             int mirror)
{
    HIFB_TexData *tex = (HIFB_TexData *)texture->driverdata;
    HIFB_Surface src;
    HIFB_Format fmt;
    HIFB_Op op;
    HIFB_Job *job;
    const int src_rect_w = srcrect.w;
    const int src_rect_h = srcrect.h;

    dst = HIFB_ClipToViewport(data, &dst);
    if (dst.w <= 0 || dst.h <= 0)
        return 0;

    if (!tex || HIFB_RenderFormat(tex->format, &fmt) < 0)
        return SDL_SetError("hifb renderer: texture not usable by the TDE");

    if (blend != SDL_BLENDMODE_NONE && blend != SDL_BLENDMODE_BLEND
        && blend != SDL_BLENDMODE_ADD && blend != SDL_BLENDMODE_MOD
        && blend != SDL_BLENDMODE_MUL)
        return SDL_SetError("hifb renderer: blend mode %d not supported", (int)blend);

    if (SDL_getenv("SDL_HIFB_DEBUG_RECTS"))
        SDL_Log("hifb copy: fmt %s blend %d alphaMod %d",
                SDL_GetPixelFormatName(tex->format), (int)blend, (int)ma);

    /* [CPU] The TDE blends source-over only, so additive and modulated draws
     * are composited on the CPU. */
    if (blend == SDL_BLENDMODE_ADD || blend == SDL_BLENDMODE_MOD
        || blend == SDL_BLENDMODE_MUL)
        return HIFB_RenderSoftwareCopy(data, texture, srcrect, dst, 0.0, NULL,
                                       HIFB_FlipFromMirror(mirror), mr, mg, mb,
                                       ma, blend);

    /* [CPU] XRGB8888 has no usable alpha; blending it must be done on the
     * CPU. */
    if (blend == SDL_BLENDMODE_BLEND && tex->format == SDL_PIXELFORMAT_RGB888)
        return HIFB_RenderSoftwareCopy(data, texture, srcrect, dst, 0.0, NULL,
                                       HIFB_FlipFromMirror(mirror), mr, mg, mb,
                                       ma, blend);

    /* [CPU] A modulated draw cannot go through the TDE; SDL hands us the
     * effective colour in cmd->data.draw, default 255. */
    if (mr != 255 || mg != 255 || mb != 255 || ma != 255)
        return HIFB_RenderSoftwareCopy(data, texture, srcrect, dst, 0.0, NULL,
                                       HIFB_FlipFromMirror(mirror), mr, mg, mb,
                                       ma, blend);

    /* [CPU] TDE mirror works only at 1:1 (measured: rejected with scaling),
     * and a flipped sprite is usually scaled too. */
    if (mirror && (src_rect_w != dst.w || src_rect_h != dst.h))
        return HIFB_RenderSoftwareCopy(data, texture, srcrect, dst, 0.0, NULL,
                                       HIFB_FlipFromMirror(mirror), mr, mg, mb,
                                       ma, blend);

    src.phys = (unsigned int)tex->block.phys;
    src.clut_phys = 0;
    src.w = tex->w;
    src.h = tex->h;
    src.stride = tex->w * SDL_BYTESPERPIXEL(tex->format);
    src.format = fmt;

    memset(&op, 0, sizeof(op));
    op.dst = canvas;
    op.dst_rect = dst;
    op.src = &src;
    op.src_rect = srcrect;
    /* SDL folds the texture alpha mod into cmd->data.draw.a; -1 means "no
     * global alpha", letting per-pixel alpha stand alone. */
    op.alpha = (ma < 255) ? ma : -1;
    op.blend = (blend == SDL_BLENDMODE_BLEND) ? 1 : 0;
    op.mirror = mirror;
    op.colorkey = -1;
    op.clut_reload = 0;
    /* SDL_SetTextureScaleMode: the TDE filters colour when asked to scale with
     * linear/best.  Nearest is the default and the cheaper path. */
    op.linear = (tex->scale_mode != SDL_ScaleModeNearest)
                && (src_rect_w != dst.w || src_rect_h != dst.h);

    job = HIFB_TDE_Begin();
    if (!job)
        return SDL_SetError("hifb renderer: no TDE job");
    if (HIFB_TDE_Blit(job, &op) != 0)
    {
        HIFB_TDE_Cancel(job);
        return SDL_SetError("hifb renderer: copy failed");
    }
    HIFB_TDE_End(job, 0, NULL);
    return 0;
}

static int HIFB_RenderQRun(SDL_Renderer *renderer, SDL_RenderCommand *cmd,
                           void *vertices, size_t vertsize)
{
    HIFB_RenderData *data = (HIFB_RenderData *)renderer->driverdata;
    HIFB_Surface canvas;

    (void)vertsize;

    HIFB_RenderCanvasSurface(data, &canvas);

    while (cmd)
    {
        switch (cmd->command)
        {
        case SDL_RENDERCMD_SETDRAWCOLOR:
            data->cr = cmd->data.color.r;
            data->cg = cmd->data.color.g;
            data->cb = cmd->data.color.b;
            data->ca = cmd->data.color.a;
            break;

        case SDL_RENDERCMD_SETVIEWPORT:
            data->viewport = cmd->data.viewport.rect;
            if (SDL_getenv("SDL_HIFB_DEBUG_RECTS"))
                SDL_Log("hifb viewport %d,%d %dx%d logical %dx%d",
                        data->viewport.x, data->viewport.y,
                        data->viewport.w, data->viewport.h,
                        renderer->logical_w, renderer->logical_h);
            break;

        case SDL_RENDERCMD_SETCLIPRECT:
            data->clip_enabled = cmd->data.cliprect.enabled;
            data->clip = cmd->data.cliprect.rect;
            break;

        case SDL_RENDERCMD_CLEAR:
        {
            SDL_Rect r = { 0, 0, data->canvas_w, data->canvas_h };
            const unsigned short color = HIFB_Color555(
                cmd->data.color.r, cmd->data.color.g, cmd->data.color.b);
            if (HIFB_RenderFillOne(data, &canvas, r, color) != 0)
                return -1;
            break;
        }

        case SDL_RENDERCMD_FILL_RECTS:
        {
            SDL_Rect *rects = (SDL_Rect *)((Uint8 *)vertices + cmd->data.draw.first);
            const unsigned short color = HIFB_Color555(
                cmd->data.draw.r, cmd->data.draw.g, cmd->data.draw.b);
            for (size_t i = 0; i < cmd->data.draw.count; i++)
                if (HIFB_RenderFillOne(data, &canvas, rects[i], color) != 0)
                    return -1;
            break;
        }

        case SDL_RENDERCMD_COPY:
        {
            SDL_Rect *rects = (SDL_Rect *)((Uint8 *)vertices + cmd->data.draw.first);
            {
                static int dumped;
                if (!dumped && SDL_getenv("SDL_HIFB_DEBUG_RECTS"))
                {
                    dumped = 1;
                    SDL_Log("hifb copy: src %d,%d %dx%d dst %d,%d %dx%d vp %d,%d %dx%d out %dx%d",
                            rects[0].x, rects[0].y, rects[0].w, rects[0].h,
                            rects[1].x, rects[1].y, rects[1].w, rects[1].h,
                            data->viewport.x, data->viewport.y, data->viewport.w,
                            data->viewport.h, data->canvas_w, data->canvas_h);
                }
            }
            if (HIFB_RenderCopyOp(data, &canvas, cmd->data.draw.texture,
                                  rects[0], rects[1], cmd->data.draw.blend,
                                  cmd->data.draw.r, cmd->data.draw.g,
                                  cmd->data.draw.b, cmd->data.draw.a, 0) != 0)
                return -1;
            break;
        }

        case SDL_RENDERCMD_COPY_EX:
        {
            HIFB_CopyExData *v = (HIFB_CopyExData *)((Uint8 *)vertices
                                                     + cmd->data.draw.first);
            int mirror;

            if (v->angle != 0.0)
            {
                /* [CPU] The TDE has mirror, not rotation. */
                if (HIFB_RenderSoftwareCopy(data, cmd->data.draw.texture,
                                            v->srcrect, v->dstrect, v->angle,
                                            &v->center, v->flip,
                                            cmd->data.draw.r, cmd->data.draw.g,
                                            cmd->data.draw.b, cmd->data.draw.a,
                                            cmd->data.draw.blend) != 0)
                    return -1;
                break;
            }

            mirror = (v->flip == SDL_FLIP_HORIZONTAL) ? 1
                   : (v->flip == SDL_FLIP_VERTICAL) ? 2
                   : (v->flip == (SDL_RendererFlip)(SDL_FLIP_HORIZONTAL
                                                    | SDL_FLIP_VERTICAL)) ? 3
                   : 0;

            if (HIFB_RenderCopyOp(data, &canvas, cmd->data.draw.texture,
                                  v->srcrect, v->dstrect, cmd->data.draw.blend,
                                  cmd->data.draw.r, cmd->data.draw.g,
                                  cmd->data.draw.b, cmd->data.draw.a,
                                  mirror) != 0)
                return -1;
            break;
        }

        case SDL_RENDERCMD_DRAW_POINTS:
        case SDL_RENDERCMD_DRAW_LINES:
        {
            SDL_Point *pts = (SDL_Point *)((Uint8 *)vertices + cmd->data.draw.first);
            const unsigned short color = HIFB_Color555(
                cmd->data.draw.r, cmd->data.draw.g, cmd->data.draw.b);
            const int count = (int)cmd->data.draw.count;

            if (cmd->command == SDL_RENDERCMD_DRAW_POINTS)
            {
                for (int i = 0; i < count; i++)
                {
                    SDL_Rect r = { pts[i].x, pts[i].y, 1, 1 };
                    if (HIFB_RenderFillOne(data, &canvas, r, color) != 0)
                        return -1;
                }
            }
            else
            {
                for (int i = 1; i < count; i++)
                {
                    int x0 = pts[i - 1].x, y0 = pts[i - 1].y;
                    int x1 = pts[i].x, y1 = pts[i].y;
                    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
                    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
                    int err = dx + dy;
                    for (;;)
                    {
                        SDL_Rect r = { x0, y0, 1, 1 };
                        if (HIFB_RenderFillOne(data, &canvas, r, color) != 0)
                            return -1;
                        if (x0 == x1 && y0 == y1)
                            break;
                        {
                            int e2 = 2 * err;
                            if (e2 >= dy) { err += dy; x0 += sx; }
                            if (e2 <= dx) { err += dx; y0 += sy; }
                        }
                    }
                }
            }
            break;
        }

        default:
            break;
        }

        cmd = cmd->next;
    }

    return 0;
}

SDL_RenderDriver HIFB_RenderDriver;

static int HIFB_RenderCreate(SDL_Renderer *renderer, SDL_Window *window, Uint32 flags)
{
    HIFB_RenderData *data;
    const char *forced = SDL_GetHint("SDL_RENDER_DRIVER");

    (void)window;

    /* Opt-in while the backend is being brought up: without this the software
     * renderer keeps serving applications exactly as before. */
    if (!forced || SDL_strcasecmp(forced, HIFBVID_DRIVER_NAME) != 0)
        return -1;

    if (!SDL_HIFB_Available())
        return -1;

    if (HIFB_TDE_Init() != 0)
    {
        SDL_SetError("hifb renderer: cannot open the TDE");
        return -1;
    }

    data = (HIFB_RenderData *)SDL_calloc(1, sizeof(*data));
    if (!data)
    {
        SDL_OutOfMemory();
        return -1;
    }

    data->viewport = (SDL_Rect){ 0, 0, HIFB_WIDTH, HIFB_HEIGHT };

    renderer->info = HIFB_RenderDriver.info;
    renderer->driverdata = data;

    renderer->GetOutputSize = HIFB_RenderGetOutputSize;
    renderer->CreateTexture = HIFB_RenderCreateTexture;
    renderer->UpdateTexture = HIFB_RenderUpdateTexture;
    renderer->LockTexture = HIFB_RenderLockTexture;
    renderer->UnlockTexture = HIFB_RenderUnlockTexture;
    renderer->SetTextureScaleMode = HIFB_RenderSetTextureScaleMode;
    renderer->QueueSetViewport = HIFB_RenderQueueSetViewport;
    renderer->QueueSetDrawColor = HIFB_RenderQueueSetDrawColor;
    renderer->QueueFillRects = HIFB_RenderQFillRects;
    renderer->QueueCopy = HIFB_RenderQCopy;
    renderer->QueueDrawPoints = HIFB_RenderQPoints;
    renderer->QueueDrawLines = HIFB_RenderQPoints;
    renderer->QueueCopyEx = HIFB_RenderQueueCopyEx;
    renderer->QueueGeometry = NULL;
    renderer->RunCommandQueue = HIFB_RenderQRun;
    renderer->RenderReadPixels = HIFB_RenderReadPixels;
    renderer->RenderPresent = HIFB_RenderPresent;
    renderer->DestroyTexture = HIFB_RenderDestroyTexture;
    renderer->DestroyRenderer = HIFB_RenderDestroy;
    renderer->SetVSync = NULL;
    renderer->WindowEvent = NULL;

    if (HIFB_RenderCanvasInit(renderer) != 0)
    {
        HIFB_RenderDestroy(renderer);
        return -1;
    }

    return 0;
}

SDL_RenderDriver HIFB_RenderDriver = {
    HIFB_RenderCreate,
    {
        "hifb",
        SDL_RENDERER_ACCELERATED,
        9,
        {
            SDL_PIXELFORMAT_ARGB8888,
            SDL_PIXELFORMAT_ABGR8888,
            SDL_PIXELFORMAT_RGBA8888,
            SDL_PIXELFORMAT_BGRA8888,
            SDL_PIXELFORMAT_RGB888,
            SDL_PIXELFORMAT_RGB565,
            SDL_PIXELFORMAT_BGR565,
            SDL_PIXELFORMAT_RGB555,
            SDL_PIXELFORMAT_ARGB1555,
        },
        /* Textures are not the canvas: ports legitimately ask for more (hq4x
         * needs 1280x800 at 320x200).  MMZ has ~24 MB, so this ceiling keeps a
         * full-size texture affordable while letting scalers work. */
        1920, 1080,
    }
};

#endif /* SDL_VIDEO_DRIVER_HIFB */

/* vi: set ts=4 sw=4 expandtab: */
