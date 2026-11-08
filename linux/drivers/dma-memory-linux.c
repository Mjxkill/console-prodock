// SPDX-License-Identifier: GPL-2.0-or-later
/* Platform private-buffer backend, not a generic coherent DMA allocator.
 * Publication flushes dirty data before DMA. No CPU writes, shared cache lines,
 * or aliases are permitted while DMA owns the buffers. The completion flush
 * can therefore only invalidate clean cached RX data; it cannot write back a
 * stale dirty RX line. The whole-cache operation is the existing GPU SBI ABI.
 * Readiness validates the ABI and address contract, not a boot-time copy test.
 */
#include <linux/errno.h>
#include <linux/gfp.h>
#include <linux/io.h>
#include <linux/mm.h>
#include <linux/smp.h>
#include <linux/string.h>
#include <asm/sbi.h>
#include "dma-memory-linux.h"

int prodock_dma_cache_sync_all(void)
{
    struct sbiret result = sbi_ecall(0x0900031e, 0x100, 0, 0, 0, 0, 0, 0);
    return result.error ? -EIO : 0;
}

static int publish(void *context)
{
    struct prodock_dma_pages *p = context;
    int ret;
    if (p->published || (sd_dma_read(p->dma, 1, 0x34) & 3))
        return -EBUSY;
    ret = prodock_dma_cache_sync_all();
    if (!ret)
        p->published = 1;
    return ret;
}

static int acquire(void *context)
{
    struct prodock_dma_pages *p = context;
    int ret;
    if (!p->published)
        return -EINVAL;
    if (sd_dma_read(p->dma, 1, 0x34) & 3)
        return -EBUSY;
    ret = prodock_dma_cache_sync_all();
    if (!ret)
        p->published = 0;
    return ret;
}

int prodock_dma_pages_create(struct prodock_dma_pages *p, struct sd_dma *dma)
{
    struct sbiret result;
    phys_addr_t physical;
    if (!p || !dma || num_online_cpus() != 1 || PAGE_SIZE < 4096)
        return -EINVAL;
    result = sbi_ecall(0x0900031e, 0x101, 0, 0, 0, 0, 0, 0);
    if (result.error || result.value != 0x50444301)
        return -ENODEV;
    memset(p, 0, sizeof(*p));
    p->allocation = __get_free_pages(GFP_KERNEL | __GFP_ZERO, 1);
    if (!p->allocation)
        return -ENOMEM;
    physical = virt_to_phys((void *)p->allocation);
    /* Both board profiles reserve Linux's DDR at 0x08000000..0x1fffffff. */
    if (physical < 0x08000000ULL || physical > 0x20000000ULL - 2 * PAGE_SIZE) {
        free_pages(p->allocation, 1);
        p->allocation = 0;
        return -ERANGE;
    }
    p->dma = dma;
    p->memory.tx_cpu = (unsigned char *)p->allocation + 64;
    p->memory.rx_cpu = (unsigned char *)p->allocation + PAGE_SIZE + 64;
    p->memory.tx_bus = (unsigned int)physical + 64;
    p->memory.rx_bus = (unsigned int)physical + PAGE_SIZE + 64;
    p->memory.capacity = 512;
    p->memory.context = p;
    p->memory.publish = publish;
    p->memory.acquire = acquire;
    p->memory.ready = 1; /* ABI, single CPU, private allocation and DDR range checked. */
    return 0;
}

int prodock_dma_pages_release(struct prodock_dma_pages *p)
{
    if (!p || !p->allocation)
        return -EINVAL;
    if (p->published || p->dma->poisoned || sd_dma_read(p->dma, 1, 0x34))
        return -EBUSY;
    free_pages(p->allocation, 1);
    memset(p, 0, sizeof(*p));
    return 0;
}
