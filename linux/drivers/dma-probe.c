// SPDX-License-Identifier: GPL-2.0-or-later
/* Exclusive native DMA ownership and fail-closed lifetime. The reservation is
 * not devm: a failed probe must never release memory still reachable by DMA. */
#include <linux/errno.h>
#include <linux/ioport.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include "dma-probe.h"

int prodock_dma_claim(struct prodock_dma_ctx *ctx, struct platform_device *pdev)
{
    struct resource *res;
    void __iomem *map;

    if (!ctx || !pdev)
        return -EINVAL;
    res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "dma");
    if (!res)
        return -ENODEV;
    if (res->start != PRODOCK_DMA_BASE || resource_size(res) != PRODOCK_DMA_SIZE)
        return -EINVAL;
    if (!request_mem_region(res->start, resource_size(res), PRODOCK_DMA_NAME))
        return -EBUSY;
    map = ioremap(res->start, resource_size(res));
    if (!map) {
        release_mem_region(res->start, resource_size(res));
        return -ENOMEM;
    }
    ctx->region = res;
    ctx->map = map;
    ctx->dma.dma_base = (void *)map;
    ctx->claimed = 1;
    return 0;
}

int prodock_dma_prepare(struct prodock_dma_ctx *ctx, void __iomem *spi_base,
                        unsigned int spi_bus)
{
    int ret;

    if (!ctx || !ctx->claimed || !ctx->map || !spi_base || !spi_bus)
        return -EINVAL;
    ctx->dma.spi_base = (void *)spi_base;
    ctx->dma.spi_bus = spi_bus;
    ret = prodock_dma_pages_create(&ctx->pages, &ctx->dma);
    if (ret)
        return ret;
    return sd_dma_init(&ctx->dma, (void *)spi_base, spi_bus, (void *)ctx->map,
                       &ctx->pages.memory);
}

int prodock_dma_idle(struct prodock_dma_ctx *ctx)
{
    if (!ctx || !ctx->claimed || !ctx->map)
        return -EINVAL;
    if (ctx->dma.poisoned)
        return -EIO;
    if (sd_dma_read(&ctx->dma, 1, 0x34))
        return -EBUSY;
    return 0;
}

int prodock_dma_recover_allowed(struct prodock_dma_ctx *ctx)
{
    return ctx && !prodock_dma_idle(ctx) && !ctx->pages.published;
}

int prodock_dma_release_idle(struct prodock_dma_ctx *ctx)
{
    int ret;

    if (!ctx)
        return 0;
    if (!prodock_dma_recover_allowed(ctx)) {
        ctx->retained = 1;
        return -EBUSY;
    }
    if (ctx->pages.allocation) {
        ret = prodock_dma_pages_release(&ctx->pages);
        if (ret) {
            ctx->retained = 1;
            return ret;
        }
    }
    iounmap(ctx->map);
    release_mem_region(ctx->region->start, resource_size(ctx->region));
    kfree(ctx);
    return 0;
}
