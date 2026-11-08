/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PRODOCK_DMA_PROBE_H
#define PRODOCK_DMA_PROBE_H
#include <linux/io.h>
#include "dma-memory-linux.h"
struct platform_device;
struct resource;
#define PRODOCK_DMA_BASE 0xf0c00000u
#define PRODOCK_DMA_SIZE 0x1000u
#define PRODOCK_DMA_NAME "prodock-spi-dma"
/* Non-devm lifetime: an uncertain owner keeps the pages, reservation and map. */
struct prodock_dma_ctx {
    struct sd_dma dma;
    struct prodock_dma_pages pages;
    struct resource *region;
    void __iomem *map;
    unsigned int claimed;
    unsigned int retained;
};
/* Claim the mandatory named native resource before SPI/GPIO programming. */
int prodock_dma_claim(struct prodock_dma_ctx *, struct platform_device *);
/* Capability/address checks and initialization only; no physical copy test. */
int prodock_dma_prepare(struct prodock_dma_ctx *, void __iomem *, unsigned int);
/* DMA-only inactivity check, also usable before SPI initialization or after
 * failed SPI transactions. Does not require clean SPI FIFOs or acknowledge IRQ. */
int prodock_dma_idle(struct prodock_dma_ctx *);
/* Recovery may reset SPI only with inactive DMA and CPU buffer ownership. */
int prodock_dma_recover_allowed(struct prodock_dma_ctx *);
/* Refuse release and retain all resources if safe ownership cannot be proved. */
int prodock_dma_release_idle(struct prodock_dma_ctx *);
#endif
