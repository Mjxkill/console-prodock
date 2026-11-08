/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PRODOCK_DMA_MEMORY_LINUX_H
#define PRODOCK_DMA_MEMORY_LINUX_H
#include "prodock-spi-dma.h"
struct prodock_dma_pages {
    struct sd_dma_memory memory;
    struct sd_dma *dma;
    unsigned long allocation;
    unsigned int published;
};
/* Whole-L1D SBI writeback/invalidate (EID 0x0900031e, FID 0x100).
 * Call only with DMA inactive and established buffer ownership. This primitive
 * does not change ownership; publish/acquire do so only after successful return.
 * This is not a range flush or a measured physical DDR completion guarantee.
 */
int prodock_dma_cache_sync_all(void);
int prodock_dma_pages_create(struct prodock_dma_pages *pages, struct sd_dma *dma);
/* Failure preserves pages. The built-in driver must retain the DMA resource
 * and refuse further transfers, rather than let a new owner reuse the channel.
 */
int prodock_dma_pages_release(struct prodock_dma_pages *pages);
#endif
