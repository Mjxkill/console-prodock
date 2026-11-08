/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PRODOCK_UBOOT_SPI_DMA_H
#define PRODOCK_UBOOT_SPI_DMA_H
#include "prodock-spi-dma.h"

/* U-Boot M-mode platform ownership only. Shared sequencing stays in drivers/.
 * One private 1024-byte allocation contains two aligned 512-byte buffers.
 * Never free this state while DMA might still access those buffers.
 */
struct prodock_uboot_dma {
    struct sd_dma dma;
    unsigned char *buffers;
    int published;
};

/* Read-only precondition before SPI/GPIO setup can reset/change hardware. */
int prodock_uboot_dma_check_idle(void *dma_base);
/* SPI is initialized, CS high; establishes the cache/address ABI, not a test. */
int prodock_uboot_dma_init(struct prodock_uboot_dma *context, void *spi_base,
                         unsigned int spi_bus, void *dma_base);
/* Only free after sd_dma_stop proves inactivity and CPU owns the buffers. */
int prodock_uboot_dma_remove(struct prodock_uboot_dma *context);
#endif
