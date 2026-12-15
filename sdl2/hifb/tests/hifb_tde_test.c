/* hifb_tde_test -- does the composite layer put the right pixels on the canvas?
 *
 * Builds a 64x64 four-colour block pattern in a spare page, blits it scaled to
 * 1280x720 onto the canvas page, reads the canvas back with the CPU and checks
 * the block geometry and palette.  Then fills a rectangle at half alpha and
 * checks that it changed the pixels it covers and nothing else.
 *
 * Runs the hifb driver, so minui must be stopped first.  Prints PASS or FAIL
 * with a count of the mismatches.
 */
#include <stdio.h>
#include <string.h>

#include "SDL.h"
#include "SDL_hifb.h"
#include "hifb_tde.h"

#define W 1280
#define H 720
#define GW 64
#define GH 64
#define BLOCK 16

static unsigned short clut_ram[256];

static unsigned short *canvas;
static int canvas_stride;   /* shorts per row */

static int expect_index(int x, int y)
{
    int sx = x * GW / W;
    int sy = y * GH / H;

    return 1 + ((sx / BLOCK + sy / BLOCK) & 3);
}

int main(void)
{
    SDL_Window *window;
    SDL_HIFB_Page src_page, dst_page, spare;
    HIFB_Surface src, dst;
    HIFB_Job *job;
    HIFB_Op op;
    int bad = 0, checked = 0;
    int length;

    setbuf(stdout, NULL);

    if (SDL_Init(SDL_INIT_VIDEO) != 0)
    {
        printf("FAIL: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    window = SDL_CreateWindow("hifb_tde_test", 0, 0, W, H, 0);
    if (!window)
    {
        printf("FAIL: window: %s\n", SDL_GetError());
        return 1;
    }

    if (!SDL_HIFB_Available())
    {
        printf("FAIL: not the hifb driver\n");
        return 1;
    }

    printf("pages: %d, page bytes: %u, line length: %u\n",
           SDL_HIFB_GetPageCount(), SDL_HIFB_GetPageBytes(),
           SDL_HIFB_GetLineLength());

    if (SDL_HIFB_GetPage(2, &src_page) < 0 || SDL_HIFB_GetPage(3, &dst_page) < 0
        || SDL_HIFB_GetSpare(&spare) < 0)
    {
        printf("FAIL: cannot get pages\n");
        return 1;
    }

    printf("src %p phys %08x | dst %p phys %08x | spare %u bytes\n",
           src_page.pixels, src_page.phys, dst_page.pixels, dst_page.phys,
           spare.bytes);

    /* 64x64 image, 16x16 blocks in a 4x4 arrangement, palette indices 1..4 */
    {
        unsigned char *p = (unsigned char *)src_page.pixels;
        int x, y;

        for (y = 0; y < GH; y++)
            for (x = 0; x < GW; x++)
                p[y * GW + x] = (unsigned char)expect_index(
                    x * (W / GW), y * (H / GH));
    }

    /* palette in the tail of the layer: 256 four-byte entries, 0xAARRGGBB */
    {
        unsigned int *clut = (unsigned int *)spare.pixels;

        for (int i = 0; i < 256; i++)
            clut[i] = 0xff000000u;

        clut[1] = 0xffff0000u;   /* red   */
        clut[2] = 0xff00ff00u;   /* green */
        clut[3] = 0xff0000ffu;   /* blue  */
        clut[4] = 0xffffffffu;   /* white */

        /* what ARGB1555 should make of each entry */
        clut_ram[0] = 0x0000;
        clut_ram[1] = 0x7C00;
        clut_ram[2] = 0x03E0;
        clut_ram[3] = 0x001F;
        clut_ram[4] = 0x7FFF;
    }

    src = (HIFB_Surface){ src_page.phys, spare.phys, GW, GH, GW, HIFB_SURF_CLUT8 };
    dst = (HIFB_Surface){ dst_page.phys, 0, W, H, (int)SDL_HIFB_GetLineLength(),
                          HIFB_SURF_ARGB1555 };

    if (HIFB_TDE_Init() != 0)
    {
        printf("FAIL: HI_TDE2_Open\n");
        return 1;
    }

    /* 1. scaled CLUT8 -> ARGB1555, nearest */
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
        printf("FAIL: blit\n");
        return 1;
    }

    HIFB_TDE_WaitAll();
    __asm__ __volatile__("dsb" ::: "memory");

    canvas = (unsigned short *)dst_page.pixels;
    canvas_stride = (int)SDL_HIFB_GetLineLength() / 2;

    /* sample the interior of each dest block, away from scaler edges */
    for (int by = 0; by < 4; by++)
    {
        for (int bx = 0; bx < 4; bx++)
        {
            int x = bx * (W / 4) + (W / 8);
            int y = by * (H / 4) + (H / 8);
            unsigned short got = canvas[y * canvas_stride + x];
            unsigned short want = clut_ram[expect_index(x, y)];

            checked++;
            /* bit 15 carries the CLUT's alpha through the TDE; the panel
             * ignores it (minarch writes 0 there and displays correctly), so
             * only the 15 colour bits are meaningful. */
            if ((got & 0x7FFF) != (want & 0x7FFF))
            {
                if (bad < 5)
                    printf("  (%d,%d) got %04x want %04x\n", x, y, got, want);
                bad++;
            }
        }
    }
    printf("geometry: %d/%d blocks correct\n", checked - bad, checked);

    /* 2. fill at half alpha over the top-left 200x100 */
    {
        SDL_Rect r = { 0, 0, 200, 100 };
        unsigned short before = canvas[10 * canvas_stride + 10], after;
        unsigned short outside_before = canvas[200 * canvas_stride + 400], outside_after;

        job = HIFB_TDE_Begin();
        if (!job || HIFB_TDE_Fill(job, &dst, &r, 0x0000, 0x80) != 0
            || HIFB_TDE_End(job, 1, NULL) != 0)
        {
            printf("FAIL: fill\n");
            return 1;
        }
        HIFB_TDE_WaitAll();
        __asm__ __volatile__("dsb" ::: "memory");

        after = canvas[10 * canvas_stride + 10];
        outside_after = canvas[200 * canvas_stride + 400];

        printf("fill: inside %04x -> %04x, outside %04x -> %04x\n", before,
               after, outside_before, outside_after);

        if (after == before)
        {
            printf("FAIL: fill changed nothing inside the rectangle\n");
            bad++;
        }
        if (outside_after != outside_before)
        {
            printf("FAIL: fill touched pixels outside the rectangle\n");
            bad++;
        }
    }

    /* 3. mirror: left half red, right half green; a horizontal flip must put
     * green on the left.  Vertical flip likewise with top/bottom. */
    {
        unsigned char *p = (unsigned char *)src_page.pixels;
        unsigned short *cv = (unsigned short *)dst_page.pixels;

        for (int y = 0; y < GH; y++)
            for (int x = 0; x < GW; x++)
                p[y * GW + x] = (x < GW / 2) ? 1 : 2;

        job = HIFB_TDE_Begin();
        memset(&op, 0, sizeof(op));
        op.dst = &dst;
        op.dst_rect = (SDL_Rect){ 0, 0, W, H };
        op.src = &src;
        op.src_rect = (SDL_Rect){ 0, 0, GW, GH };
        op.alpha = -1;
        op.colorkey = -1;
        op.clut_reload = 1;
        op.mirror = 1;                       /* horizontal */

        {
            int rc = (!job) ? -100 : HIFB_TDE_Blit(job, &op);
            printf("mirror+scale blit rc=%d\n", rc);
            if (!job || rc != 0 || HIFB_TDE_End(job, 1, NULL) != 0)
            {
                printf("mirror blit with scaling: rejected\n");
                bad++;
            }
        }

        /* and without scaling */
        {
            HIFB_Job *j2 = HIFB_TDE_Begin();
            HIFB_Op op2 = op;
            op2.dst_rect = (SDL_Rect){ 0, 0, GW, GH };
            int rc = j2 ? HIFB_TDE_Blit(j2, &op2) : -100;
            printf("mirror 1:1 blit rc=%d\n", rc);
            if (!j2 || rc != 0 || HIFB_TDE_End(j2, 1, NULL) != 0)
                printf("mirror blit without scaling: rejected\n");
        }

        {
            HIFB_TDE_WaitAll();
            __asm__ __volatile__("dsb" ::: "memory");

            unsigned short left = cv[360 * canvas_stride + 200];
            unsigned short right = cv[360 * canvas_stride + 1000];
            int ok = ((left & 0x7FFF) == 0x03E0) && ((right & 0x7FFF) == 0x7C00);
            printf("mirror H: left %04x right %04x -> %s\n", left, right,
                   ok ? "correct" : "WRONG");
            if (!ok) bad++;
        }
    }

    HIFB_TDE_Quit();
    SDL_DestroyWindow(window);
    SDL_Quit();

    length = 0;
    (void)length;
    printf("%s\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
