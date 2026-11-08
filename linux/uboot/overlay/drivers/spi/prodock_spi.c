// SPDX-License-Identifier: GPL-2.0-or-later
/* U-Boot owns CS and setup; common PIO/DMA cores own data exchanges. */
#include <dm.h>
#include <spi.h>
#include <asm/io.h>
#include "prodock-spi-pio.h"
#ifdef CONFIG_PRODOCK_SPI_DMA
#include <mapmem.h>
#include <linux/ioport.h>
#include "prodock_spi_dma.h"
#endif

struct prodock_spi {
    struct atcspi200 engine;
    void __iomem *gpio;
#ifdef CONFIG_PRODOCK_SPI_DMA
    struct prodock_uboot_dma dma;
#endif
};
enum { GPIO_DIRECTION = 0x28, GPIO_CLEAR = 0x2c, GPIO_SET = 0x30 };

static int release(struct udevice *dev)
{
    struct prodock_spi *s = dev_get_priv(dev->parent);
#ifdef CONFIG_PRODOCK_SPI_DMA
    int ret = sd_dma_idle(&s->dma.dma);
    if (ret)
        return ret;
#endif
    writel(1, s->gpio + GPIO_SET);
    return 0;
}

static int recover_error(struct prodock_spi *s, int error)
{
#ifdef CONFIG_PRODOCK_SPI_DMA
    /* DMA failure is never replayed or hidden by a PIO reset. Deasserting CS
     * needs DMA-only inactivity, since SPI may itself be the failed device. */
    if (!s->dma.published && !s->dma.dma.poisoned &&
        !prodock_uboot_dma_check_idle(s->dma.dma.dma_base))
        writel(1, s->gpio + GPIO_SET);
#else
    writel(1, s->gpio + GPIO_SET);
    atcspi200_recover(&s->engine);
#endif
    return error;
}

static int speed(struct udevice *bus, uint hz)
{
    struct prodock_spi *s = dev_get_priv(bus);
    int ret;
#ifdef CONFIG_PRODOCK_SPI_DMA
    ret = sd_dma_idle(&s->dma.dma);
    if (ret)
        return ret;
#endif
    if (hz > 20000000)
        hz = 20000000;
    ret = atcspi200_set_speed(&s->engine, hz);
    if (ret && !s->engine.ready)
        return recover_error(s, ret);
    return ret;
}

static int mode(struct udevice *bus, uint value)
{
    return value == SPI_MODE_0 ? 0 : -EINVAL;
}

static int claim(struct udevice *dev)
{
    struct prodock_spi *s = dev_get_priv(dev->parent);

    if (spi_chip_select(dev))
        return -EINVAL;
    if (!s->engine.ready)
        return -EIO;
    return release(dev);
}

static int xfer(struct udevice *dev, unsigned bits, const void *out, void *in,
                unsigned long flags)
{
    struct prodock_spi *s = dev_get_priv(dev->parent);
    int ret;

    if (bits & 7) {
        release(dev);
        return -EINVAL;
    }
#ifdef CONFIG_PRODOCK_SPI_DMA
    if (!s->dma.dma.ready || s->dma.dma.poisoned || !s->engine.ready)
        return -EIO;
#endif
    if (flags & SPI_XFER_BEGIN)
        writel(1, s->gpio + GPIO_CLEAR);
#ifdef CONFIG_PRODOCK_SPI_DMA
    ret = prodock_spi_dma_transfer(&s->dma.dma, &s->engine, out, in, bits / 8);
#else
    ret = SPI_Master_send_receive(&s->engine, out, in, bits / 8);
#endif
    if (ret)
        return recover_error(s, ret);
    if (flags & SPI_XFER_END) {
        ret = release(dev);
        if (ret)
            return ret;
        /* Eight explicit PIO clocks with CS high release the card's MISO. */
        ret = SPI_Master_send_receive(&s->engine, NULL, NULL, 1);
        if (ret)
            return recover_error(s, ret);
    }
    return 0;
}

static int probe(struct udevice *dev)
{
    struct prodock_spi *s = dev_get_priv(dev);
    void *base = dev_read_addr_index_ptr(dev, 0);
    int ret;
#ifdef CONFIG_PRODOCK_SPI_DMA
    struct resource resource;
    void *dma_base;

    ret = dev_read_resource_byname(dev, "dma", &resource);
    if (ret)
        return ret;
    if (resource.start != 0xf0c00000UL || resource_size(&resource) != 0x1000)
        return -EINVAL;
    dma_base = map_physmem(resource.start, resource_size(&resource), MAP_NOCACHE);
    if (!dma_base)
        return -ENOMEM;
    ret = prodock_uboot_dma_check_idle(dma_base);
    if (ret)
        return ret;
#endif
    s->gpio = dev_read_addr_index_ptr(dev, 1);
    if (!base || !s->gpio)
        return -EINVAL;
    writel(1, s->gpio + GPIO_SET);
    writel(readl(s->gpio + GPIO_DIRECTION) | 1, s->gpio + GPIO_DIRECTION);
    ret = atcspi200_init(&s->engine, base, 80000000, 400000);
    if (ret)
        return ret;
#ifdef CONFIG_PRODOCK_SPI_DMA
    return prodock_uboot_dma_init(&s->dma, base, (unsigned long)base, dma_base);
#else
    return 0;
#endif
}

#ifdef CONFIG_PRODOCK_SPI_DMA
static int remove_device(struct udevice *dev)
{
    struct prodock_spi *s = dev_get_priv(dev);
    return prodock_uboot_dma_remove(&s->dma);
}
#endif

static const struct dm_spi_ops ops = {
    .claim_bus = claim, .release_bus = release, .xfer = xfer,
    .set_speed = speed, .set_mode = mode
};
static const struct udevice_id ids[] = {
    { .compatible = "mjx,prodock-atcspi200" }, { }
};
U_BOOT_DRIVER(prodock_spi) = {
    .name = "prodock_spi", .id = UCLASS_SPI, .of_match = ids,
    .probe = probe, .ops = &ops, .priv_auto = sizeof(struct prodock_spi)
#ifdef CONFIG_PRODOCK_SPI_DMA
    , .remove = remove_device
#endif
};
