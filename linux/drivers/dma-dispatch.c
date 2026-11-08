// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Transfer chunk policy for the Pro Dock A25.
 *
 * Every block of at least 16 bytes is sent through the direct DMA core, in
 * pieces no larger than 512 bytes.  A final remainder smaller than 16 bytes
 * is the only part that uses the existing PIO engine.  A DMA error is
 * returned immediately and never retried through PIO.
 */
#ifdef __KERNEL__
#include <linux/errno.h>
#else
#include <errno.h>
#endif
#include "prodock-spi-dma.h"
#include "prodock-spi-pio.h"

int prodock_spi_dma_transfer(struct sd_dma *dma, struct atcspi200 *pio,
                             const unsigned char *tx, unsigned char *rx,
                             unsigned int len)
{
    unsigned int chunk;
    int ret;

    if (!len)
        return 0;
    /* Once DMA was selected, an unready or poisoned engine rejects all
     * transfers, including a short tail that would otherwise fit PIO.
     * SPI recovery can clear pio->ready; DMA must respect that state too.
     */
    if (!dma || !pio || !pio->ready || !dma->ready || dma->poisoned)
        return -EIO;

    while (len >= 16) {
        chunk = len > 512 ? 512 : len;
        ret = sd_dma_exchange(dma, tx, rx, chunk);
        if (ret)
            return ret;
        if (tx)
            tx += chunk;
        if (rx)
            rx += chunk;
        len -= chunk;
    }
    if (!len)
        return 0;
    return SPI_Master_send_receive(pio, tx, rx, len);
}
