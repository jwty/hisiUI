/*
  hifb_mmz.c -- MMZ allocation for TDE surfaces.  See hifb_mmz.h.

  The ioctl layout is unforgiving: mmb_name/mmz_name are declared [LEN+1] in the
  osal header, and using LEN shifts mmz_name by one byte and makes the
  allocation fail with ENOMEM.  Freeing needs the name and size as well as the
  address, and refuses (EBUSY) while the user mapping exists.
*/

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "hifb_mmz.h"

#define HIL_MMZ_NAME_LEN 32
#define HIL_MMB_NAME_LEN 16

struct mmb_info
{
    unsigned long phys_addr;
    unsigned long align;
    unsigned long size;
    unsigned int order;
    void *mapped;
    union
    {
        struct
        {
            unsigned long prot : 8;
            unsigned long flags : 12;
        };
        unsigned long w32_stuf;
    };
    char mmb_name[HIL_MMB_NAME_LEN + 1];
    char mmz_name[HIL_MMZ_NAME_LEN + 1];
    unsigned long gfp;
};

#define IOC_MMB_ALLOC             _IOWR('m', 10, struct mmb_info)
#define IOC_MMB_FREE              _IOW('m',  12, struct mmb_info)
#define IOC_MMB_USER_REMAP        _IOWR('m', 20, struct mmb_info)
#define IOC_MMB_USER_REMAP_CACHED _IOWR('m', 21, struct mmb_info)
#define IOC_MMB_USER_UNMAP        _IOW('m',  22, struct mmb_info)

#define HIFB_MMZ_DEVICE "/dev/mmz_userdev"
#define HIFB_MMZ_NAME   "anonymous"

static int mmz_fd = -1;

static int mmz_open(void)
{
    if (mmz_fd < 0)
        mmz_fd = open(HIFB_MMZ_DEVICE, O_RDWR);

    return mmz_fd;
}

int HIFB_MMZ_Alloc(size_t size, int cached, HIFB_MMZ_Block *block)
{
    struct mmb_info a, m;

    if (!block || size == 0)
        return -1;

    if (mmz_open() < 0)
        return -1;

    memset(&a, 0, sizeof(a));
    strcpy(a.mmb_name, "hifb_tde");
    strcpy(a.mmz_name, HIFB_MMZ_NAME);
    a.size = (unsigned long)size;
    a.align = 0;

    if (ioctl(mmz_fd, IOC_MMB_ALLOC, &a) != 0)
        return -1;

    memset(&m, 0, sizeof(m));
    m.phys_addr = a.phys_addr;
    m.size = a.size;
    strcpy(m.mmb_name, a.mmb_name);
    strcpy(m.mmz_name, a.mmz_name);
    m.prot = PROT_READ | PROT_WRITE;
    m.flags = MAP_SHARED;

    if (ioctl(mmz_fd, cached ? IOC_MMB_USER_REMAP_CACHED : IOC_MMB_USER_REMAP,
              &m) != 0
        || !m.mapped)
    {
        /* give the block back rather than leak it */
        struct mmb_info f;

        memset(&f, 0, sizeof(f));
        f.phys_addr = a.phys_addr;
        f.size = a.size;
        strcpy(f.mmb_name, a.mmb_name);
        strcpy(f.mmz_name, a.mmz_name);
        ioctl(mmz_fd, IOC_MMB_FREE, &f);
        return -1;
    }

    block->virt = m.mapped;
    block->phys = a.phys_addr;
    block->size = (size_t)a.size;
    block->cached = cached ? 1 : 0;
    return 0;
}

void HIFB_MMZ_Free(HIFB_MMZ_Block *block)
{
    struct mmb_info f;

    if (!block || !block->virt)
        return;

    if (mmz_fd >= 0)
    {
        struct mmb_info u;

        memset(&u, 0, sizeof(u));
        u.phys_addr = block->phys;
        u.size = block->size;
        strcpy(u.mmb_name, "hifb_tde");
        strcpy(u.mmz_name, HIFB_MMZ_NAME);
        munmap(block->virt, block->size);
        ioctl(mmz_fd, IOC_MMB_USER_UNMAP, &u);

        memset(&f, 0, sizeof(f));
        f.phys_addr = block->phys;
        f.size = block->size;
        strcpy(f.mmb_name, "hifb_tde");
        strcpy(f.mmz_name, HIFB_MMZ_NAME);
        ioctl(mmz_fd, IOC_MMB_FREE, &f);
    }

    block->virt = NULL;
    block->phys = 0;
    block->size = 0;
}

/* vi: set ts=4 sw=4 expandtab: */
