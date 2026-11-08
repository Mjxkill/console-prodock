// SPDX-License-Identifier: GPL-2.0-or-later
/* ProDock A25 M-mode cache/address adapter; shared core owns DMA sequencing. */
#include <malloc.h>
#include <mapmem.h>
#include <time.h>
#include <asm/csr.h>
#include <asm/io.h>
#include <linux/compiler.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "prodock_spi_dma.h"

#define CACHE_CONTROL 0x7ca
#define CACHE_COMMAND 0x7cc
enum { DMA_STATUS = 0x30, DMA_CHANNELS = 0x34, MIE = 8,
       BUFFER_BYTES = 1024, BLOCK_BYTES = 512, CACHE_ALIGNMENT = 64 };

static int cache_ready(void)
{
#if !defined(CONFIG_RISCV_MMODE) || !defined(CONFIG_TARGET_PRODOCK_CONSOLE) || defined(CONFIG_ARCH_RV64I)
    return -EOPNOTSUPP;
#else
    if ((csr_read(CACHE_CONTROL) & 3) != 3 || csr_read(CSR_SATP))
        return -EOPNOTSUPP;
    return 0;
#endif
}

static int cache_sync(void)
{
    unsigned long previous;
    int ret = cache_ready();

    if (ret)
        return ret;
    /* U-Boot's generic RISC-V disable_interrupts() is a no-op. Preserve MIE
     * explicitly around the documented whole-L1D writeback/invalidate command.
     * Its return is the software endpoint, not an external DDR timestamp. */
    previous = csr_read_clear(CSR_MSTATUS, MIE);
    mb();
    csr_write(CACHE_COMMAND, 6);
    mb();
    if (previous & MIE)
        csr_set(CSR_MSTATUS, MIE);
    return 0;
}

static int publish(void *opaque)
{
    struct prodock_uboot_dma *context = opaque;
    int ret;

    if (!context || !context->buffers || context->published)
        return -EINVAL;
    ret = cache_sync();
    if (!ret)
        context->published = 1;
    return ret;
}

static int acquire(void *opaque)
{
    struct prodock_uboot_dma *context = opaque;
    int ret;

    if (!context || !context->buffers || !context->published)
        return -EINVAL;
    /* The core has proved inactivity before invoking this callback. */
    ret = cache_sync();
    if (!ret)
        context->published = 0;
    return ret;
}

int prodock_uboot_dma_check_idle(void *base)
{
    if (!base)
        return -EINVAL;
    if (readl((unsigned char *)base + DMA_CHANNELS))
        return -EBUSY;
    if (readl((unsigned char *)base + DMA_STATUS))
        return -EIO;
    return 0;
}

int prodock_uboot_dma_init(struct prodock_uboot_dma *context, void *spi_base,
                         unsigned int spi_bus, void *dma_base)
{
    struct sd_dma_memory memory = {0};
    phys_addr_t tx, rx;
    int ret;

    if (!context || context->buffers)
        return -EINVAL;
    ret = prodock_uboot_dma_check_idle(dma_base);
    if (ret)
        return ret;
    ret = cache_ready();
    if (ret)
        return ret;
    if (get_tbclk() != 80000000UL)
        return -EINVAL;
    context->buffers = memalign(CACHE_ALIGNMENT, BUFFER_BYTES);
    if (!context->buffers)
        return -ENOMEM;
    tx = map_to_sysmem(context->buffers);
    rx = map_to_sysmem(context->buffers + BLOCK_BYTES);
    if ((unsigned long)context->buffers & (CACHE_ALIGNMENT - 1) ||
        tx != (unsigned long)context->buffers || rx != tx + BLOCK_BYTES ||
        tx < 0x06000000UL || tx > 0x20000000UL - BUFFER_BYTES) {
        ret = -ERANGE;
        goto fail;
    }
    context->published = 0;
    memory.tx_cpu = context->buffers;
    memory.rx_cpu = context->buffers + BLOCK_BYTES;
    memory.tx_bus = tx;
    memory.rx_bus = rx;
    memory.capacity = BLOCK_BYTES;
    memory.context = context;
    memory.ready = 1;
    memory.publish = publish;
    memory.acquire = acquire;
    ret = sd_dma_init(&context->dma, spi_base, spi_bus, dma_base, &memory);
    if (!ret)
        return 0;
fail:
    /* No DMA request or publication occurs during init; this new allocation
     * was never given to an active channel, even on a rejected controller. */
    free(context->buffers);
    context->buffers = NULL;
    return ret;
}

int prodock_uboot_dma_remove(struct prodock_uboot_dma *context)
{
    int ret;

    if (!context || !context->buffers)
        return 0;
    if (context->published || context->dma.poisoned)
        return -EBUSY;
    ret = sd_dma_stop(&context->dma);
    if (ret)
        return ret;
    free(context->buffers);
    context->buffers = NULL;
    return 0;
}

unsigned int sd_dma_read(struct sd_dma *dma, int registers, unsigned int offset)
{
    unsigned char *base = registers ? dma->dma_base : dma->spi_base;
    return readl(base + offset);
}

void sd_dma_write(struct sd_dma *dma, int registers, unsigned int offset,
                  unsigned int value)
{
    unsigned char *base = registers ? dma->dma_base : dma->spi_base;
    writel(value, base + offset);
}

unsigned long long sd_dma_time_us(struct sd_dma *dma)
{
    (void)dma;
    /* Probe checks this fixed profile. Divide before multiplication: no
     * 32-bit microsecond wrap or 64-bit tick*1000000 intermediate overflow. */
    return get_ticks() / 80ULL;
}

void sd_dma_pause(struct sd_dma *dma)
{
    (void)dma;
    barrier();
}
