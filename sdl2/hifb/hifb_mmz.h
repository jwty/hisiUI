/*
  hifb_mmz.h -- physically contiguous memory for TDE surfaces.

  The TDE addresses surfaces by physical address, so a malloc() buffer is
  useless to it.  MMZ (/dev/mmz_userdev) hands out physically contiguous blocks
  together with a user mapping, which is what a texture pool for the renderer
  needs.

  Two mapping flavours: uncached (CPU writes are slower but the TDE sees them
  immediately) and cached (about twice the write bandwidth, but the cache has to
  be flushed before the TDE reads the buffer).  Textures uploaded once per frame
  are cheap enough uncached; a texture updated at a high rate wants cached plus
  a flush.
*/

#ifndef HIFB_MMZ_H
#define HIFB_MMZ_H

#include <stddef.h>

#ifndef HIFB_MMZ_API
#define HIFB_MMZ_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HIFB_MMZ_Block
{
    void *virt;          /* user mapping */
    unsigned long phys;  /* physical base, for the TDE */
    size_t size;         /* bytes */
    int cached;          /* mapping flavour that was requested */
} HIFB_MMZ_Block;

/* Allocate a contiguous block.  Returns 0 on success. */
int HIFB_MMZ_API HIFB_MMZ_Alloc(size_t size, int cached, HIFB_MMZ_Block *block);

/* Release it (unmaps first; a mapped block cannot be freed). */
void HIFB_MMZ_API HIFB_MMZ_Free(HIFB_MMZ_Block *block);

#ifdef __cplusplus
}
#endif

#endif /* HIFB_MMZ_H */

/* vi: set ts=4 sw=4 expandtab: */
