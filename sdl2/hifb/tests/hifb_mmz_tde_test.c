/* hifb_mmz_tde_test -- can a TDE surface live in MMZ?
 *
 * The renderer's texture model in one question: take physically contiguous
 * memory that is not the framebuffer, write a pattern with the CPU, blit it
 * with the TDE onto the canvas, and read the canvas back.  If this works, a
 * texture pool is just bookkeeping.
 *
 * Also checks the block is actually releasable (alloc -> free -> alloc), since
 * a leak of a few megabytes per run would be invisible until it wasn't.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "SDL.h"
#include "SDL_hifb.h"
#include "hifb_tde.h"
#include "hifb_mmz.h"

#define W 1280
#define H 720
#define GW 64
#define GH 64
#define BLOCK 16

static unsigned short *canvas;
static int canvas_stride;
static unsigned short expected[256];

static int expect_index(int x, int y)
{
    int sx = x * GW / W;
    int sy = y * GH / H;

    return 1 + ((sx / BLOCK + sy / BLOCK) & 3);
}

int main(void)
{
    SDL_Window *window;
    SDL_HIFB_Page dst_page, spare;
    HIFB_Surface src, dst;
    HIFB_MMZ_Block tex, tex2;
    HIFB_Job *job;
    HIFB_Op op;
    int bad = 0;

    setbuf(stdout, NULL);

    if (SDL_Init(SDL_INIT_VIDEO) != 0)
    {
        printf("FAIL: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    window = SDL_CreateWindow("mmz_tde", 0, 0, W, H, 0);
    if (!window || !SDL_HIFB_Available())
    {
        printf("FAIL: no hifb window\n");
        return 1;
    }

    if (SDL_HIFB_GetPage(3, &dst_page) < 0 || SDL_HIFB_GetSpare(&spare) < 0)
    {
        printf("FAIL: cannot get pages\n");
        return 1;
    }

    if (HIFB_MMZ_Alloc(1024 * 1024, 0, &tex) != 0)
    {
        printf("FAIL: MMZ alloc: %s\n", strerror(errno));
        return 1;
    }
    printf("texture block: %p phys %#lx (%zu bytes, %s)\n", tex.virt, tex.phys,
           tex.size, tex.cached ? "cached" : "uncached");

    /* 64x64 four-colour pattern, palette indices 1..4 */
    {
        unsigned char *p = (unsigned char *)tex.virt;

        for (int y = 0; y < GH; y++)
            for (int x = 0; x < GW; x++)
                p[y * GW + x] = (unsigned char)expect_index(x * (W / GW),
                                                            y * (H / GH));
    }

    /* 256 x 0xAARRGGBB CLUT in the layer's spare tail */
    {
        unsigned int *clut = (unsigned int *)spare.pixels;

        for (int i = 0; i < 256; i++)
            clut[i] = 0xff000000u;
        clut[1] = 0xffff0000u;   /* red   */
        clut[2] = 0xff00ff00u;   /* green */
        clut[3] = 0xff0000ffu;   /* blue  */
        clut[4] = 0xffffffffu;   /* white */

        expected[0] = 0x0000;
        expected[1] = 0x7C00;
        expected[2] = 0x03E0;
        expected[3] = 0x001F;
        expected[4] = 0x7FFF;
    }

    src = (HIFB_Surface){ (unsigned int)tex.phys, spare.phys, GW, GH, GW,
                          HIFB_SURF_CLUT8 };
    dst = (HIFB_Surface){ dst_page.phys, 0, W, H, (int)SDL_HIFB_GetLineLength(),
                          HIFB_SURF_ARGB1555 };

    if (HIFB_TDE_Init() != 0)
    {
        printf("FAIL: HI_TDE2_Open\n");
        return 1;
    }

    job = HIFB_TDE_Begin();
    memset(&op, 0, sizeof(op));
    op.dst = &dst;
    op.dst_rect = (SDL_Rect){ 0, 0, W, H };
    op.src = &src;
    op.src_rect = (SDL_Rect){ 0, 0, GW, GH };
    op.alpha = -1;
    op.colorkey = -1;
    op.clut_reload = 1;

    if (!job || HIFB_TDE_Blit(job, &op) != 0 || HIFB_TDE_End(job, 1, NULL) != 0)
    {
        printf("FAIL: blit from MMZ\n");
        return 1;
    }

    HIFB_TDE_WaitAll();
    __asm__ __volatile__("dsb" ::: "memory");

    canvas = (unsigned short *)dst_page.pixels;
    canvas_stride = (int)SDL_HIFB_GetLineLength() / 2;

    for (int by = 0; by < 4; by++)
    {
        for (int bx = 0; bx < 4; bx++)
        {
            int x = bx * (W / 4) + (W / 8);
            int y = by * (H / 4) + (H / 8);
            unsigned short got = canvas[y * canvas_stride + x];
            unsigned short want = expected[expect_index(x, y)];

            if ((got & 0x7FFF) != (want & 0x7FFF))
            {
                if (bad < 4)
                    printf("  (%d,%d) got %04x want %04x\n", x, y, got, want);
                bad++;
            }
        }
    }
    printf("blit from MMZ: %d/16 blocks correct\n", 16 - bad);

    /* the block must be releasable, and the allocator reusable afterwards */
    HIFB_MMZ_Free(&tex);
    if (tex.virt != NULL)
        printf("FAIL: free did not clear the block\n");

    if (HIFB_MMZ_Alloc(1024 * 1024, 0, &tex2) == 0)
    {
        printf("re-alloc after free: phys %#lx\n", tex2.phys);
        HIFB_MMZ_Free(&tex2);
    }
    else
    {
        printf("FAIL: re-alloc after free: %s\n", strerror(errno));
        bad++;
    }

    HIFB_TDE_Quit();
    SDL_DestroyWindow(window);
    SDL_Quit();

    printf("%s\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
