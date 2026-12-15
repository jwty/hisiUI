/*
  SDL2 hifb video driver for the Hi3536 hifb layer.

  A framebuffer driver, not a compositor: one 1280x720 window, one display mode,
  two hifb pages.  A plain SDL window is presented by panning between them; a
  client that composites with the TDE switches the layer to canvas mode (see
  SDL_HIFB_UseCanvasMode) and presents with FBIO_REFRESH instead, because hifb
  refuses a refresh once the layer has been panned.  The window path hands the
  back page to the application (16bpp RGB555 over an ARGB1555 canvas), so there
  is no shadow copy; the RAM shadow remains for when the mapping is absent.

  The window takes keyboard and mouse focus when it is created.  SDL discards
  joystick events whenever a window exists and no window has keyboard focus
  (SDL_joystick.c, SDL_PrivateJoystickShouldIgnoreEvent), so without this every
  client has to set SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS to see its pad.
*/

#include "../../SDL_internal.h"

#if SDL_VIDEO_DRIVER_HIFB

#include "SDL_video.h"
#include "SDL_hints.h"
#include "SDL_timer.h"
#include "SDL_mouse.h"
#include "../SDL_sysvideo.h"
#include "../SDL_pixels_c.h"
#include "../../events/SDL_events_c.h"
#include "../../events/SDL_keyboard_c.h"
#include "../../events/SDL_mouse_c.h"
#include "SDL_hifb.h"
#include "SDL_hifb_internal.h"
#include "hifb.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>

#ifndef FBIOGET_VBLANK_HIFB
#define FBIOGET_VBLANK_HIFB _IO('F', 100)
#endif

/* The two mutually exclusive presentation strategies (see SDL_hifb.h). */
#define HIFB_PRESENT_PAN    0
#define HIFB_PRESENT_CANVAS 1

typedef struct
{
    int fd;
    unsigned char *mem;
    size_t page_bytes;
    unsigned int smem_start;
    unsigned int smem_len;
    unsigned int line_length;
    struct fb_var_screeninfo var;
    int next_page;
    int vblank;
    int present_mode;   /* HIFB_PRESENT_* */
    int panned;         /* FBIOPAN_DISPLAY has run: no FBIO_REFRESH now */
    SDL_Surface *shadow;

    /* Asynchronous panning: the blanking wait goes to a helper thread so it is
       off the renderer's critical path.  WaitPan() is bounded, so a late pan
       costs one torn frame rather than a stalled frame. */
    SDL_Thread *pan_thread;
    SDL_mutex *pan_lock;
    SDL_cond *pan_cond;
    int pan_pending;
    int pan_quit;
    int pan_yoffset;
} HIFB_Window;

/* The hifb video device is a singleton; these helpers let a client reach the
 * layer's pages by physical address. */
static HIFB_Window *hifb_current;

static int HIFB_VideoInit(_THIS);
static void HIFB_VideoQuit(_THIS);
static int HIFB_SetDisplayMode(_THIS, SDL_VideoDisplay *display, SDL_DisplayMode *mode);
static void HIFB_PumpEvents(_THIS);
static int HIFB_CreateWindow(_THIS, SDL_Window *window);
static void HIFB_DestroyWindow(_THIS, SDL_Window *window);
static void HIFB_SetWindowSize(_THIS, SDL_Window *window);
static int HIFB_CreateWindowFramebuffer(_THIS, SDL_Window *window, Uint32 *format,
                                        void **pixels, int *pitch);
static int HIFB_UpdateWindowFramebuffer(_THIS, SDL_Window *window,
                                        const SDL_Rect *rects, int numrects);
static void HIFB_DestroyWindowFramebuffer(_THIS, SDL_Window *window);

static int HIFB_PanThread(void *data)
{
    HIFB_Window *hw = (HIFB_Window *)data;

    for (;;)
    {
        int yoffset;

        SDL_LockMutex(hw->pan_lock);
        while (!hw->pan_pending && !hw->pan_quit)
            SDL_CondWait(hw->pan_cond, hw->pan_lock);
        if (hw->pan_quit)
        {
            SDL_UnlockMutex(hw->pan_lock);
            break;
        }
        yoffset = hw->pan_yoffset;
        SDL_UnlockMutex(hw->pan_lock);

        /* wait for the panel's blanking interval, then point the VO at the
           page the renderer just finished */
        if (hw->vblank)
            ioctl(hw->fd, FBIOGET_VBLANK_HIFB);

        hw->var.yoffset = (unsigned int)yoffset;
        ioctl(hw->fd, FBIOPAN_DISPLAY, &hw->var);

        SDL_LockMutex(hw->pan_lock);
        hw->pan_pending = 0;
        SDL_CondBroadcast(hw->pan_cond);
        SDL_UnlockMutex(hw->pan_lock);
    }
    return 0;
}

/* Wait (bounded) until the queued pan has been performed.  Called before the
 * renderer writes the page that was on screen until that pan. */
void SDL_HIFB_WaitPan(void)
{
    HIFB_Window *hw = hifb_current;
    Uint32 deadline;

    if (!hw || !hw->pan_thread)
        return;

    deadline = SDL_GetTicks() + 8;
    SDL_LockMutex(hw->pan_lock);
    while (hw->pan_pending)
    {
        if (SDL_TICKS_PASSED(SDL_GetTicks(), deadline))
            break;                       /* late: take one torn frame */
        SDL_CondWaitTimeout(hw->pan_cond, hw->pan_lock, 2);
    }
    SDL_UnlockMutex(hw->pan_lock);
}

static void HIFB_Present(HIFB_Window *hw)
{
    if (hw->present_mode == HIFB_PRESENT_CANVAS)
    {
        /* A canvas client owns the layer: replaying the SDL window surface
         * here would put the layer back on the pan path, and hifb refuses
         * FBIO_REFRESH after that. */
        SDL_SetError("hifb: window surface present while in canvas mode");
        return;
    }

    hw->panned = 1;

    if (hw->pan_thread)
    {
        SDL_LockMutex(hw->pan_lock);
        while (hw->pan_pending)
            SDL_CondWait(hw->pan_cond, hw->pan_lock);
        hw->pan_yoffset = hw->next_page * hw->var.yres;
        hw->pan_pending = 1;
        SDL_CondSignal(hw->pan_cond);
        SDL_UnlockMutex(hw->pan_lock);

        hw->next_page ^= 1;
        return;
    }

    /* Synchronous fallback (thread creation failed). */
    if (hw->vblank && ioctl(hw->fd, FBIOGET_VBLANK_HIFB) != 0)
        hw->vblank = 0;

    hw->var.yoffset = hw->next_page * hw->var.yres;
    if (ioctl(hw->fd, FBIOPAN_DISPLAY, &hw->var) != 0)
    {
        hw->var.yoffset = 0;
        hw->vblank = 0;
    }

    hw->next_page ^= 1;
}

static void HIFB_DeleteDevice(SDL_VideoDevice *device)
{
    SDL_free(device);
}

static SDL_VideoDevice *HIFB_CreateDevice(void)
{
    SDL_VideoDevice *device;

    device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(SDL_VideoDevice));
    if (!device)
    {
        SDL_OutOfMemory();
        return NULL;
    }

    device->VideoInit = HIFB_VideoInit;
    device->VideoQuit = HIFB_VideoQuit;
    device->SetDisplayMode = HIFB_SetDisplayMode;
    device->PumpEvents = HIFB_PumpEvents;
    device->CreateSDLWindow = HIFB_CreateWindow;
    device->DestroyWindow = HIFB_DestroyWindow;
    device->SetWindowSize = HIFB_SetWindowSize;
    device->CreateWindowFramebuffer = HIFB_CreateWindowFramebuffer;
    device->UpdateWindowFramebuffer = HIFB_UpdateWindowFramebuffer;
    device->DestroyWindowFramebuffer = HIFB_DestroyWindowFramebuffer;
    device->free = HIFB_DeleteDevice;

    return device;
}

unsigned int SDL_HIFB_GetPhysBase(void)
{
    return hifb_current ? hifb_current->smem_start : 0;
}

unsigned int SDL_HIFB_GetPageBytes(void)
{
    return hifb_current ? (unsigned int)hifb_current->page_bytes : 0;
}

unsigned int SDL_HIFB_GetLineLength(void)
{
    return hifb_current ? hifb_current->line_length : 0;
}

int SDL_HIFB_Available(void)
{
    return hifb_current != NULL;
}

int SDL_HIFB_GetPageCount(void)
{
    HIFB_Window *hw = hifb_current;

    return (hw && hw->page_bytes) ? (int)(hw->smem_len / hw->page_bytes) : 0;
}

int SDL_HIFB_GetPage(int index, SDL_HIFB_Page *page)
{
    HIFB_Window *hw = hifb_current;

    if (!hw || !page || index < 0 || index >= SDL_HIFB_GetPageCount())
        return -1;

    page->index = index;
    page->pixels = hw->mem + (size_t)index * hw->page_bytes;
    page->phys =
        hw->smem_start + (unsigned int)((size_t)index * hw->page_bytes);
    page->bytes = hw->page_bytes;
    return 0;
}

int SDL_HIFB_GetBackPage(SDL_HIFB_Page *page)
{
    HIFB_Window *hw = hifb_current;

    return hw ? SDL_HIFB_GetPage(hw->next_page, page) : -1;
}

int SDL_HIFB_GetSpare(SDL_HIFB_Page *page)
{
    HIFB_Window *hw = hifb_current;
    size_t used;

    if (!hw || !page)
        return -1;

    used = (size_t)SDL_HIFB_GetPageCount() * hw->page_bytes;
    if (used >= hw->smem_len)
        return -1;

    page->index = -1;
    page->pixels = hw->mem + used;
    page->phys = hw->smem_start + (unsigned int)used;
    page->bytes = (unsigned int)(hw->smem_len - used);
    return 0;
}

/* ---- slots of the TDE layout ------------------------------------------- */

int SDL_HIFB_GetSurfacePage(SDL_HIFB_Page *page)
{
    return SDL_HIFB_GetPage(2, page);   /* source surface + HUD + CLUT */
}

int SDL_HIFB_GetCanvasPage(SDL_HIFB_Page *page)
{
    return SDL_HIFB_GetPage(3, page);   /* composition canvas */
}

unsigned int SDL_HIFB_GetClutOffset(void)
{
    HIFB_Window *hw = hifb_current;

    /* Last KiB of page 2, after the source surface and the HUD layer. */
    return (hw && hw->page_bytes > 1024)
               ? (unsigned int)hw->page_bytes - 1024 : 0;
}

/* ---- presentation ------------------------------------------------------ */

int SDL_HIFB_UseCanvasMode(void)
{
    HIFB_Window *hw = hifb_current;
    HIFB_LAYER_INFO_S info;

    if (!hw)
        return SDL_SetError("hifb: no video device");

    if (hw->present_mode == HIFB_PRESENT_CANVAS)
        return 0;

    if (hw->panned)
        return SDL_SetError("hifb: canvas mode unavailable after panning"
                            " (FBIO_REFRESH would be refused)");

    memset(&info, 0, sizeof(info));
    info.BufMode = HIFB_LAYER_BUF_DOUBLE;
    info.u32CanvasWidth = HIFB_WIDTH;
    info.u32CanvasHeight = HIFB_HEIGHT;
    info.u32DisplayWidth = HIFB_WIDTH;
    info.u32DisplayHeight = HIFB_HEIGHT;
    info.u32ScreenWidth = HIFB_WIDTH;
    info.u32ScreenHeight = HIFB_HEIGHT;
    info.u32Mask = HIFB_LAYERMASK_BUFMODE | HIFB_LAYERMASK_CANVASSIZE
                 | HIFB_LAYERMASK_DISPSIZE | HIFB_LAYERMASK_SCREENSIZE;

    if (ioctl(hw->fd, FBIOPUT_LAYER_INFO, &info) != 0)
        return SDL_SetError("hifb: FBIOPUT_LAYER_INFO failed");

    hw->present_mode = HIFB_PRESENT_CANVAS;
    return 0;
}

int SDL_HIFB_InCanvasMode(void)
{
    return hifb_current && hifb_current->present_mode == HIFB_PRESENT_CANVAS;
}

int SDL_HIFB_PresentCanvas(unsigned int phys, int w, int h)
{
    HIFB_Window *hw = hifb_current;
    HIFB_BUFFER_S buf;

    if (!hw)
        return SDL_SetError("hifb: no video device");

    if (hw->present_mode != HIFB_PRESENT_CANVAS)
        return SDL_SetError(hw->panned
                                ? "hifb: FBIO_REFRESH refused after panning"
                                : "hifb: canvas mode not enabled");

    memset(&buf, 0, sizeof(buf));
    buf.stCanvas.u32PhyAddr = phys;
    buf.stCanvas.u32Width = w;
    buf.stCanvas.u32Height = h;
    buf.stCanvas.u32Pitch = hw->line_length;
    buf.stCanvas.enFmt = HIFB_FMT_ARGB1555;   /* the layer format */
    buf.UpdateRect.w = w;
    buf.UpdateRect.h = h;
    return ioctl(hw->fd, FBIO_REFRESH, &buf);
}

void SDL_HIFB_ShowLayer(void)
{
    HIFB_Window *hw = hifb_current;
    HI_BOOL show = HI_TRUE;

    if (hw)
        ioctl(hw->fd, FBIOPUT_SHOW_HIFB, &show);
}

/* Usable before SDL_Init(): no device state, its own descriptor. */
int SDL_HIFB_BlankLayer(void)
{
    int fd = open("/dev/fb0", O_RDWR);
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    HIFB_LAYER_INFO_S info;
    void *mem;

    if (fd < 0)
        return -1;

    if (ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0
        || ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0 || !fix.line_length)
    {
        close(fd);
        return -1;
    }

    var.yres_virtual = var.yres * 2;
    var.yoffset = 0;
    if (ioctl(fd, FBIOPUT_VSCREENINFO, &var) < 0)
    {
        close(fd);
        return -1;
    }

    memset(&info, 0, sizeof(info));
    info.BufMode = HIFB_LAYER_BUF_DOUBLE;
    info.u32CanvasWidth = var.xres;
    info.u32CanvasHeight = var.yres;
    info.u32DisplayWidth = var.xres;
    info.u32DisplayHeight = var.yres;
    info.u32ScreenWidth = var.xres;
    info.u32ScreenHeight = var.yres;
    info.u32Mask = HIFB_LAYERMASK_BUFMODE | HIFB_LAYERMASK_CANVASSIZE
                 | HIFB_LAYERMASK_DISPSIZE | HIFB_LAYERMASK_SCREENSIZE;
    ioctl(fd, FBIOPUT_LAYER_INFO, &info);

    mem = mmap(NULL, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem != MAP_FAILED)
    {
        size_t page = (size_t)fix.line_length * var.yres;

        /* Every page, not just the two display buffers: hifb may restore a
         * display page from the canvas when the layer is shown, so a dirty
         * canvas puts the frontend's frame back. */
        size_t pages = fix.smem_len / page;
        for (size_t i = 0; i < pages; i++)
            memset((char *)mem + page * i, 0, page);
        munmap(mem, fix.smem_len);
    }

    {
        HI_BOOL show = HI_TRUE;
        ioctl(fd, FBIOPUT_SHOW_HIFB, &show);
    }
    close(fd);
    return 0;
}

VideoBootStrap HIFB_bootstrap = {
    HIFBVID_DRIVER_NAME, "SDL hifb video driver", HIFB_CreateDevice
};

/* Block until the next panel blanking interval (~16.65 ms).  This is for
 * clients that pace themselves; do not combine it with a pan that already
 * waits for blanking, or the frame pays two waits. */
void SDL_HIFB_WaitVblank(void)
{
    HIFB_Window *hw = hifb_current;

    if (hw && hw->fd >= 0)
        ioctl(hw->fd, FBIOGET_VBLANK_HIFB);
}

static int HIFB_VideoInit(_THIS)
{
    SDL_DisplayMode mode;
    struct fb_fix_screeninfo fix;
    struct fb_var_screeninfo var;
    HIFB_Window *hw;
    int fd;
    unsigned char *mem;
    size_t page;

    fd = open("/dev/fb0", O_RDWR);
    if (fd < 0)
        return SDL_SetError("hifb: cannot open /dev/fb0");

    if (ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0)
    {
        close(fd);
        return SDL_SetError("hifb: FBIOGET_VSCREENINFO failed");
    }

    /* hifb already owns the 1280x720 16bpp canvas.  Do not rewrite its
       format fields: change only the virtual height so the layer has two
       pages, exactly as MinUI's platform layer does. */
    if (var.bits_per_pixel != 16 || var.xres != HIFB_WIDTH ||
        var.yres != HIFB_HEIGHT)
    {
        close(fd);
        return SDL_SetError("hifb: expected a 1280x720 16bpp canvas");
    }
    var.yres_virtual = var.yres * 2;
    var.yoffset = 0;

    if (ioctl(fd, FBIOPUT_VSCREENINFO, &var) < 0)
    {
        close(fd);
        return SDL_SetError("hifb: could not request two pages");
    }

    if (ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0)
    {
        close(fd);
        return SDL_SetError("hifb: FBIOGET_FSCREENINFO failed");
    }

    page = (size_t)fix.line_length * var.yres;
    if ((size_t)fix.smem_len < page * 2)
    {
        close(fd);
        return SDL_SetError("hifb: less than two pages of framebuffer");
    }

    mem = mmap(NULL, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED)
    {
        close(fd);
        return SDL_SetError("hifb: mmap failed");
    }

    _this->driverdata = SDL_calloc(1, sizeof(HIFB_Window));
    if (!_this->driverdata)
    {
        munmap(mem, fix.smem_len);
        close(fd);
        return SDL_OutOfMemory();
    }

    hw = (HIFB_Window *)_this->driverdata;
    hw->fd = fd;
    hw->mem = mem;
    hw->page_bytes = page;
    hw->smem_start = (unsigned int)fix.smem_start;
    hw->smem_len = (unsigned int)fix.smem_len;
    hw->line_length = (unsigned int)fix.line_length;
    hw->var = var;
    hw->next_page = 1;  /* page 0 is blank; first frame goes to page 1 */
    hw->vblank = SDL_getenv("SDL_HIFB_VBLANK") ? 1 : 0;
    hifb_current = hw;

    /* Async panning: the blanking wait runs on its own thread, so it costs the
       renderer nothing.  Enable the vblank wait by default for this path. */
    hw->pan_lock = SDL_CreateMutex();
    hw->pan_cond = SDL_CreateCond();
    /* Off by default: with a bounded wait the pan can land after we start
       writing the page that is still on screen, which tears *more* often than
       the synchronous path.  Opt in with SDL_HIFB_PANTHREAD=1 for experiments. */
    if (hw->pan_lock && hw->pan_cond && SDL_getenv("SDL_HIFB_PANTHREAD"))
    {
        hw->pan_thread = SDL_CreateThread(HIFB_PanThread, "hifb-pan", hw);
        if (hw->pan_thread)
        {
            SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
            if (!SDL_getenv("SDL_HIFB_NOVBLANK"))
                hw->vblank = 1;
        }
    }

    mode.format = SDL_PIXELFORMAT_RGB555;
    mode.w = HIFB_WIDTH;
    mode.h = HIFB_HEIGHT;
    /* hifb refreshes at the panel rate; FBIOGET_VBLANK_HIFB blocks 16.65 ms. */
    mode.refresh_rate = 60;
    mode.driverdata = NULL;
    if (SDL_AddBasicVideoDisplay(&mode) < 0)
    {
        munmap(mem, fix.smem_len);
        close(fd);
        return -1;
    }

    /* Add the mode to the list as well as the display: a client that
     * enumerates modes instead of reading the current one would otherwise get
     * a zeroed entry. */
    SDL_AddDisplayMode(&_this->displays[0], &mode);

    return 0;
}

/* ---- evdev keyboard ----------------------------------------------------
 * SDL's own evdev backend enumerates devices through udev, which this build
 * does not link, so the keyboard has no feed.  This scans /dev/input/event*
 * itself and translates keycodes with SDL's own table (SDL_evdev.c).  No
 * EVIOCGRAB: the console keeps seeing keys, we read alongside it.
 */

#define HIFB_MAX_KBD 4

extern SDL_Scancode SDL_EVDEV_translate_keycode(int keycode);

static struct
{
    int fd;
    int index;      /* /dev/input/eventN, -1 when free */
} hifb_kbd[HIFB_MAX_KBD] = {
    { -1, -1 }, { -1, -1 }, { -1, -1 }, { -1, -1 }
};

static Uint32 hifb_kbd_scan_ticks;

static int HIFB_KeyboardOpen(int fd)
{
    unsigned long keys[(KEY_CNT + 8 * sizeof(long) - 1) / (8 * sizeof(long))];

#define HIFB_KEY(k) (keys[(k) / (8 * sizeof(long))] \
                     & (1UL << ((k) % (8 * sizeof(long)))))
    memset(keys, 0, sizeof(keys));
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) < 0)
        return 0;

    return HIFB_KEY(KEY_A) && HIFB_KEY(KEY_Z) && HIFB_KEY(KEY_ENTER)
           && HIFB_KEY(KEY_SPACE);
#undef HIFB_KEY
}

static void HIFB_KeyboardScan(void)
{
    hifb_kbd_scan_ticks = SDL_GetTicks();

    for (int i = 0; i < 32; i++)
    {
        char path[32];
        int slot = -1;
        int fd;

        for (int k = 0; k < HIFB_MAX_KBD; k++)
            if (hifb_kbd[k].index == i)
                slot = -2;                       /* already open */

        if (slot == -2)
            continue;

        for (int k = 0; k < HIFB_MAX_KBD; k++)
            if (hifb_kbd[k].index < 0)
            {
                slot = k;
                break;
            }

        if (slot < 0)
            return;                              /* table full */

        SDL_snprintf(path, sizeof(path), "/dev/input/event%d", i);
        fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;

        if (HIFB_KeyboardOpen(fd))
        {
            hifb_kbd[slot].fd = fd;
            hifb_kbd[slot].index = i;
        }
        else
        {
            close(fd);
        }
    }
}

int SDL_HIFB_KeyboardCount(void)
{
    int n = 0;

    for (int k = 0; k < HIFB_MAX_KBD; k++)
        if (hifb_kbd[k].fd >= 0)
            n++;

    return n;
}

static void HIFB_KeyboardPump(void)
{
    struct input_event ev[32];

    if (SDL_TICKS_PASSED(SDL_GetTicks(), hifb_kbd_scan_ticks + 2000))
        HIFB_KeyboardScan();

    for (int k = 0; k < HIFB_MAX_KBD; k++)
    {
        if (hifb_kbd[k].fd < 0)
            continue;

        for (;;)
        {
            const ssize_t n = read(hifb_kbd[k].fd, ev, sizeof(ev));
            size_t count = (size_t)n / sizeof(ev[0]);

            if (n <= 0)
                break;

            for (size_t i = 0; i < count; i++)
            {
                if (ev[i].type == EV_KEY)
                {
                    const SDL_Scancode sc =
                        SDL_EVDEV_translate_keycode(ev[i].code);

                    if (sc != SDL_SCANCODE_UNKNOWN)
                        SDL_SendKeyboardKey(ev[i].value ? SDL_PRESSED
                                                       : SDL_RELEASED, sc);
                }
            }
        }
    }
}

static void HIFB_KeyboardQuit(void)
{
    for (int k = 0; k < HIFB_MAX_KBD; k++)
        if (hifb_kbd[k].fd >= 0)
        {
            close(hifb_kbd[k].fd);
            hifb_kbd[k].fd = -1;
            hifb_kbd[k].index = -1;
        }
}

static void HIFB_VideoQuit(_THIS)
{
    HIFB_Window *hw = (HIFB_Window *)_this->driverdata;

    if (hw)
    {
        if (hw->pan_thread)
        {
            SDL_LockMutex(hw->pan_lock);
            hw->pan_quit = 1;
            SDL_CondSignal(hw->pan_cond);
            SDL_UnlockMutex(hw->pan_lock);
            SDL_WaitThread(hw->pan_thread, NULL);
            hw->pan_thread = NULL;
        }
        if (hw->pan_cond)
            SDL_DestroyCond(hw->pan_cond);
        if (hw->pan_lock)
            SDL_DestroyMutex(hw->pan_lock);
        if (hw->mem)
            munmap(hw->mem, (size_t)hw->page_bytes * 2);
        if (hw->fd >= 0)
            close(hw->fd);
        SDL_free(hw);
        _this->driverdata = NULL;
        hifb_current = NULL;
    }

    HIFB_KeyboardQuit();
}

static int HIFB_SetDisplayMode(_THIS, SDL_VideoDisplay *display,
                               SDL_DisplayMode *mode)
{
    /* There is exactly one mode.  Accept it (and the "no change" request);
     * refuse anything else instead of pretending it was applied. */
    if (mode->w != HIFB_WIDTH || mode->h != HIFB_HEIGHT)
        return SDL_SetError("hifb: only %dx%d is available", HIFB_WIDTH, HIFB_HEIGHT);

    mode->format = SDL_PIXELFORMAT_RGB555;
    mode->refresh_rate = 60;
    return 0;
}


static void HIFB_PumpEvents(_THIS)
{
    if (hifb_kbd_scan_ticks == 0)
        HIFB_KeyboardScan();          /* first pump: find the keyboard */

    HIFB_KeyboardPump();
}

static int HIFB_CreateWindow(_THIS, SDL_Window *window)
{
    window->driverdata = NULL;
    window->x = 0;
    window->y = 0;
    window->w = HIFB_WIDTH;
    window->h = HIFB_HEIGHT;

    /* Focus the only window there will ever be.  SDL drops joystick events
     * while a window exists and no window has keyboard focus, so this is what
     * makes a pad work without the client setting
     * SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS. */
    SDL_SetMouseFocus(window);
    SDL_SetKeyboardFocus(window);
    SDL_SendWindowEvent(window, SDL_WINDOWEVENT_MOVED, 0, 0);

    return 0;
}

static void HIFB_DestroyWindow(_THIS, SDL_Window *window)
{
    window->driverdata = NULL;
}

/* The panel has exactly one mode, so a resize request cannot be honoured.
 * Clamp to the canvas: SDL compares window->w/h with the previous values after
 * this call, so clamping back to the same size emits no event, and
 * SDL_GetWindowSize() then tells applications the truth instead of a size they
 * will never get.  (OpenTyrian computes its scaling from that value.) */
static void HIFB_SetWindowSize(_THIS, SDL_Window *window)
{
    if (window->w != HIFB_WIDTH || window->h != HIFB_HEIGHT)
    {
        window->w = HIFB_WIDTH;
        window->h = HIFB_HEIGHT;
    }
}

static int HIFB_CreateWindowFramebuffer(_THIS, SDL_Window *window,
                                        Uint32 *format, void **pixels,
                                        int *pitch)
{
    HIFB_Window *hw = (HIFB_Window *)_this->driverdata;

    if (!hw)
        return SDL_SetError("hifb: no video state");

    *format = SDL_PIXELFORMAT_RGB555;

    /* Present the hifb back page to the application directly: it draws into
     * the page the next pan will display, so present is only a pan.  A shadow
     * surface would add a copy that costs several times the page write on this
     * SoC, so it is kept only for the case where the mapping is unavailable. */
    if (hw->mem)
    {
        *pixels = (Uint8 *)hw->mem + (size_t)hw->next_page * hw->page_bytes;
        *pitch = hw->var.xres * 2;
        return 0;
    }

    if (hw->shadow)
        SDL_FreeSurface(hw->shadow);

    hw->shadow = SDL_CreateRGBSurfaceWithFormat(0, HIFB_WIDTH, HIFB_HEIGHT,
                                                16, SDL_PIXELFORMAT_RGB555);
    if (!hw->shadow)
        return -1;

    *pixels = hw->shadow->pixels;
    *pitch = hw->shadow->pitch;
    return 0;
}

static int HIFB_UpdateWindowFramebuffer(_THIS, SDL_Window *window,
                                        const SDL_Rect *rects, int numrects)
{
    HIFB_Window *hw = (HIFB_Window *)_this->driverdata;
    unsigned char *dst;
    const unsigned char *src;
    size_t row;

    (void)rects;
    (void)numrects;

    if (!hw || !hw->mem)
        return SDL_SetError("hifb: no framebuffer");

    if (!hw->shadow)
    {
        /* Direct page path: the application already drew into the back
         * page.  Pan to it, then point the window surface at the new back
         * page for the next frame. */
        HIFB_Present(hw);

        if (window->surface)
        {
            window->surface->pixels =
                (Uint8 *)hw->mem + (size_t)hw->next_page * hw->page_bytes;
            window->surface->pitch = hw->var.xres * 2;
        }
        return 0;
    }

    dst = hw->mem + (size_t)hw->next_page * hw->page_bytes;
    src = hw->shadow->pixels;
    row = (size_t)HIFB_WIDTH * 2;

    for (int y = 0; y < HIFB_HEIGHT; y++)
        memcpy(dst + (size_t)y * hw->var.xres * 2,
               src + (size_t)y * hw->shadow->pitch, row);

    HIFB_Present(hw);
    return 0;
}

static void HIFB_DestroyWindowFramebuffer(_THIS, SDL_Window *window)
{
    HIFB_Window *hw = (HIFB_Window *)_this->driverdata;

    if (hw && hw->shadow)
    {
        SDL_FreeSurface(hw->shadow);
        hw->shadow = NULL;
    }
}

#endif /* SDL_VIDEO_DRIVER_HIFB */

/* vi: set ts=4 sw=4 expandtab: */
