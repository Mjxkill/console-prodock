// SPDX-License-Identifier: GPL-2.0-or-later
/* Linux ordered MMIO and monotonic time hooks for the shared DMA core. */
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/platform_device.h>
#include "prodock-spi-dma.h"

unsigned int sd_dma_read(struct sd_dma *dma, int dma_registers,
                         unsigned int offset)
{
    void __iomem *base = dma_registers ? dma->dma_base : dma->spi_base;

    return readl((unsigned char __iomem *)base + offset);
}

void sd_dma_write(struct sd_dma *dma, int dma_registers, unsigned int offset,
                  unsigned int value)
{
    void __iomem *base = dma_registers ? dma->dma_base : dma->spi_base;

    writel(value, (unsigned char __iomem *)base + offset);
}

/*
 * ktime_to_us() is a Linux helper.  Dividing ktime_to_ns() by NSEC_PER_USEC
 * directly makes RV32 link __divdi3, which the kernel does not provide.
 */
unsigned long long sd_dma_time_us(struct sd_dma *dma)
{
    (void)dma;
    return ktime_to_us(ktime_get());
}

void sd_dma_pause(struct sd_dma *dma)
{
    (void)dma;
    cpu_relax();
}
