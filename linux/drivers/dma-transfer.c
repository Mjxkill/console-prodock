// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Direct-polling SPI DMA core for the Pro Dock A25.
 *
 * This file owns only transfer policy and sequencing.  It never assumes
 * coherent memory: the caller supplies publish/acquire callbacks and two
 * private pages.  The ATCDMAC300 is programmed directly, without LLPs,
 * descriptors or interrupts.
 *
 * The caller's frozen memory.ready contract replaces the removed
 * qualification flag: ready means the platform established capability,
 * address and cache ownership, never that a physical copy test ran.
 */
#ifdef __KERNEL__
#include <linux/errno.h>
#else
#include <errno.h>
#endif
#include "prodock-spi-dma.h"

/* SPI register offsets.  Only LENGTH, DATA address and CONTROL are ours. */
enum {
    SPI_FORMAT = 0x10,
    SPI_LENGTH = 0x20,
    SPI_COMMAND = 0x24,
    SPI_DATA = 0x2c,
    SPI_CONTROL = 0x30,
    SPI_STATUS = 0x34
};

/* DMA global and per-channel offsets. */
enum {
    DMA_IDREV = 0x00,
    DMA_CFG = 0x10,
    DMA_CTRL = 0x20,
    DMA_CHABORT = 0x24,
    DMA_INTSTATUS = 0x30,
    DMA_CHEN = 0x34,
    DMA_CHANNEL_BASE = 0x40,
    DMA_CHANNEL_STRIDE = 0x20,
    DMA_CH_CTRL = 0x00,
    DMA_CH_TRANSIZE = 0x04,
    DMA_CH_SRC_LO = 0x08,
    DMA_CH_DST_LO = 0x10,
    DMA_CH_LLP_LO = 0x18
};

#define SD_DMA_TX_CHANNEL       0u
#define SD_DMA_RX_CHANNEL       1u
#define SD_DMA_MAX_BLOCK        512u
#define SD_DMA_MIN_CAPACITY     512u
#define SD_DMA_ALIGNMENT        64u

#define SD_DMA_ID_MASK          0xffffff00u
#define SD_DMA_ID_EXPECTED      0x01023000u
#define SD_DMA_CFG_EXPECTED     0xc141c108u
#define SD_DMA_FORMAT_EXPECTED  0x00000700u

/* Controls mask interrupts and select AXI buses; CHEN is bit 0. */
#define SD_DMA_TX_CTRL          0xc001202eu
#define SD_DMA_RX_CTRL          0x0002830eu
#define SD_DMA_CHEN             0x00000001u

/* SPI CTRL: TX threshold 2, RX threshold 1, both request bits. */
#define SD_DMA_SPI_TX_THRESHOLD (2u << 16)
#define SD_DMA_SPI_RX_THRESHOLD (1u << 8)
#define SD_DMA_SPI_DMA_BITS     0x00000018u
#define SD_DMA_SPI_THRESHOLD_MASK 0x00ffff00u
#define SD_DMA_SPI_DMA_MASK     0x00000018u
#define SD_DMA_SPI_CONFIG       (SD_DMA_SPI_DMA_BITS | \
                                 SD_DMA_SPI_TX_THRESHOLD | \
                                 SD_DMA_SPI_RX_THRESHOLD)

#define SD_DMA_SPI_BUSY         (1u << 0)
#define SD_DMA_SPI_RX_EMPTY     (1u << 14)
#define SD_DMA_SPI_TX_EMPTY     (1u << 22)
#define SD_DMA_SPI_FIFO_EMPTY   (SD_DMA_SPI_RX_EMPTY | SD_DMA_SPI_TX_EMPTY)

#define SD_DMA_INT_ERROR        0x000000ffu
#define SD_DMA_INT_ABORT        0x0000ff00u
#define SD_DMA_INT_TC           0x00ff0000u
#define SD_DMA_INT_TC_TX        (1u << (16 + SD_DMA_TX_CHANNEL))
#define SD_DMA_INT_TC_RX        (1u << (16 + SD_DMA_RX_CHANNEL))
#define SD_DMA_OWNED_CHEN       ((1u << SD_DMA_TX_CHANNEL) | \
                                 (1u << SD_DMA_RX_CHANNEL))
#define SD_DMA_OWNED_STATUS     ((1u << SD_DMA_TX_CHANNEL) | \
                                 (1u << SD_DMA_RX_CHANNEL) | \
                                 (1u << (8 + SD_DMA_TX_CHANNEL)) | \
                                 (1u << (8 + SD_DMA_RX_CHANNEL)) | \
                                 SD_DMA_INT_TC_TX | SD_DMA_INT_TC_RX)

#define SD_DMA_TIMEOUT_US       100000ull
#define SD_DMA_ABORT_US         100000ull

static unsigned int channel_offset(unsigned int channel, unsigned int field)
{
    return DMA_CHANNEL_BASE + channel * DMA_CHANNEL_STRIDE + field;
}

static void channel_program(struct sd_dma *dma, unsigned int channel,
                            unsigned int ctrl, unsigned int src_bus,
                            unsigned int dst_bus, unsigned int count)
{
    unsigned int base = DMA_CHANNEL_BASE + channel * DMA_CHANNEL_STRIDE;

    /* CFG AddrWidth=32: the three high-address slots are reserved. */
    sd_dma_write(dma, 1, base + DMA_CH_CTRL, ctrl);
    sd_dma_write(dma, 1, base + DMA_CH_TRANSIZE, count);
    sd_dma_write(dma, 1, base + DMA_CH_SRC_LO, src_bus);
    sd_dma_write(dma, 1, base + DMA_CH_DST_LO, dst_bus);
    sd_dma_write(dma, 1, base + DMA_CH_LLP_LO, 0);
}

static void spi_requests(struct sd_dma *dma, int enable)
{
    unsigned int control = sd_dma_read(dma, 0, SPI_CONTROL);

    if (enable) {
        control &= ~(SD_DMA_SPI_THRESHOLD_MASK | SD_DMA_SPI_DMA_MASK);
        control |= SD_DMA_SPI_CONFIG;
    } else {
        control &= ~SD_DMA_SPI_DMA_MASK;
    }
    sd_dma_write(dma, 0, SPI_CONTROL, control);
}

static int memory_contract_ok(const struct sd_dma_memory *memory)
{
    unsigned long tx, rx, cap, max;

    if (!memory || !memory->tx_cpu || !memory->rx_cpu)
        return 0;
    if (!memory->ready || !memory->publish || !memory->acquire)
        return 0;
    if (memory->capacity < SD_DMA_MIN_CAPACITY)
        return 0;
    if (!memory->tx_bus || !memory->rx_bus)
        return 0;
    if ((memory->tx_bus & (SD_DMA_ALIGNMENT - 1)) ||
        (memory->rx_bus & (SD_DMA_ALIGNMENT - 1)))
        return 0;

    tx = (unsigned long)memory->tx_cpu;
    rx = (unsigned long)memory->rx_cpu;
    cap = memory->capacity;
    if (memory->tx_bus > 0xffffffffUL - cap ||
        memory->rx_bus > 0xffffffffUL - cap)
        return 0;
    if (memory->tx_bus < memory->rx_bus + cap &&
        memory->rx_bus < memory->tx_bus + cap)
        return 0;
    if ((tx & (SD_DMA_ALIGNMENT - 1)) || (rx & (SD_DMA_ALIGNMENT - 1)))
        return 0;
    max = ~0UL;
    if (tx > max - cap || rx > max - cap)
        return 0;
    if (tx < rx + cap && rx < tx + cap)
        return 0;
    return 1;
}

static void save_diagnosis(struct sd_dma *dma, unsigned int status)
{
    dma->last_status = status;
    dma->last_tx_left = sd_dma_read(dma, 1,
                         channel_offset(SD_DMA_TX_CHANNEL, DMA_CH_TRANSIZE));
    dma->last_rx_left = sd_dma_read(dma, 1,
                         channel_offset(SD_DMA_RX_CHANNEL, DMA_CH_TRANSIZE));
}

static void clear_observed_status(struct sd_dma *dma, unsigned int status)
{
    unsigned int observed = status & SD_DMA_OWNED_STATUS;

    /* A zero write would be a needless ACK; never write all ones. */
    if (observed)
        sd_dma_write(dma, 1, DMA_INTSTATUS, observed);
}

static int wait_prefill(struct sd_dma *dma, unsigned long long start)
{
    for (;;) {
        unsigned int status = sd_dma_read(dma, 0, SPI_STATUS);

        if (!(status & SD_DMA_SPI_TX_EMPTY))
            return 0;
        if (sd_dma_time_us(dma) - start >= SD_DMA_TIMEOUT_US)
            return -ETIMEDOUT;
        sd_dma_pause(dma);
    }
}

static int abort_owned(struct sd_dma *dma, unsigned int active)
{
    unsigned long long start;
    unsigned int chen;

    if (!active)
        return 0;
    sd_dma_write(dma, 1, DMA_CHABORT, active);
    start = sd_dma_time_us(dma);
    for (;;) {
        chen = sd_dma_read(dma, 1, DMA_CHEN);
        if (!(chen & active))
            break;
        if (sd_dma_time_us(dma) - start >= SD_DMA_ABORT_US)
            return -ETIMEDOUT;
        sd_dma_pause(dma);
    }
    return 0;
}

static int finish_failure(struct sd_dma *dma, int original)
{
    unsigned int status, chen, active;
    int abort_ret, acquire_ret;

    /* Observe the hardware before any W1C can erase the diagnosis. */
    status = sd_dma_read(dma, 1, DMA_INTSTATUS);
    save_diagnosis(dma, status);
    spi_requests(dma, 0);

    chen = sd_dma_read(dma, 1, DMA_CHEN);
    active = chen & SD_DMA_OWNED_CHEN;
    abort_ret = abort_owned(dma, active);
    chen = sd_dma_read(dma, 1, DMA_CHEN);
    if (abort_ret || (chen & SD_DMA_OWNED_CHEN) ||
        (chen & ~SD_DMA_OWNED_CHEN))
        dma->poisoned = 1;
    if (!dma->poisoned) {
        /* Abort can latch a new completion/abort status after the original
         * error. ACK only our final observed events after channels are idle;
         * keep last_status and residual counts as the original diagnosis. */
        status = sd_dma_read(dma, 1, DMA_INTSTATUS);
        clear_observed_status(dma, status);
        /* Abort completion returns buffer ownership, never transfer success.
         * No application RX bytes are copied on this path. */
        acquire_ret = dma->memory.acquire(dma->memory.context);
        if (acquire_ret)
            dma->poisoned = 1;
    }
    return original;
}

int sd_dma_init(struct sd_dma *dma, void *spi_base, unsigned int spi_bus,
                void *dma_base, const struct sd_dma_memory *memory)
{
    unsigned int id, cfg, format, chen;

    if (!dma || !spi_base || !dma_base || !spi_bus)
        return -EINVAL;
    if (!memory_contract_ok(memory))
        return -EINVAL;

    dma->ready = 0;
    dma->poisoned = 0;
    dma->last_status = 0;
    dma->last_tx_left = 0;
    dma->last_rx_left = 0;
    dma->spi_base = spi_base;
    dma->dma_base = dma_base;
    dma->spi_bus = spi_bus;
    dma->memory = *memory;

    id = sd_dma_read(dma, 1, DMA_IDREV);
    if ((id & SD_DMA_ID_MASK) != SD_DMA_ID_EXPECTED)
        return -ENODEV;
    cfg = sd_dma_read(dma, 1, DMA_CFG);
    if (cfg != SD_DMA_CFG_EXPECTED)
        return -ENODEV;

    /* Existing SPI init owns format and speed.  Check, never rewrite them. */
    format = sd_dma_read(dma, 0, SPI_FORMAT);
    if (format != SD_DMA_FORMAT_EXPECTED)
        return -EINVAL;

    chen = sd_dma_read(dma, 1, DMA_CHEN);
    if (chen)
        return -EBUSY;
    if (sd_dma_read(dma, 1, DMA_INTSTATUS))
        return -EIO;

    dma->ready = 1;
    return 0;
}

int sd_dma_exchange(struct sd_dma *dma, const unsigned char *tx,
                    unsigned char *rx, unsigned int n)
{
    unsigned int status, chen, spi_status, count;
    unsigned long long start;
    int ret;

    if (!dma)
        return -EINVAL;
    if (n > SD_DMA_MAX_BLOCK)
        return -EINVAL;

    if (dma->poisoned)
        return -EIO;
    if (n == 0)
        return 0;
    if (!dma->ready)
        return -EIO;

    /* Dirty bus state is an error; never reset or retry to hide it. */
    status = sd_dma_read(dma, 0, SPI_STATUS);
    if ((status & SD_DMA_SPI_BUSY) ||
        ((status & SD_DMA_SPI_FIFO_EMPTY) != SD_DMA_SPI_FIFO_EMPTY))
        return -EIO;
    /* FIFO reset or request enables indicate unfinished external work. */
    if (sd_dma_read(dma, 0, SPI_CONTROL) & 0x1fu)
        return -EBUSY;
    chen = sd_dma_read(dma, 1, DMA_CHEN);
    if (chen)
        return -EBUSY;
    status = sd_dma_read(dma, 1, DMA_INTSTATUS);
    if (status)
        return -EIO;

    for (count = 0; count < n; ++count)
        dma->memory.tx_cpu[count] = tx ? tx[count] : 0xff;

    /* One deadline includes cache publication, prefill and wire completion. */
    start = sd_dma_time_us(dma);

    ret = dma->memory.publish(dma->memory.context);
    if (ret)
        return ret;

    sd_dma_write(dma, 0, SPI_LENGTH, ((n - 1) << 12) | (n - 1));
    channel_program(dma, SD_DMA_RX_CHANNEL, SD_DMA_RX_CTRL,
                    dma->spi_bus + SPI_DATA, dma->memory.rx_bus, n);
    channel_program(dma, SD_DMA_TX_CHANNEL, SD_DMA_TX_CTRL,
                    dma->memory.tx_bus, dma->spi_bus + SPI_DATA, n);

    spi_requests(dma, 1);
    sd_dma_write(dma, 1,
                 channel_offset(SD_DMA_RX_CHANNEL, DMA_CH_CTRL),
                 SD_DMA_RX_CTRL | SD_DMA_CHEN);
    sd_dma_write(dma, 1,
                 channel_offset(SD_DMA_TX_CHANNEL, DMA_CH_CTRL),
                 SD_DMA_TX_CTRL | SD_DMA_CHEN);

    ret = wait_prefill(dma, start);
    if (ret) {
        ret = finish_failure(dma, ret);
        return ret;
    }

    /* CMD is issued exactly once and no SPI DATA byte is written by the CPU. */
    sd_dma_write(dma, 0, SPI_COMMAND, 0);

    for (;;) {
        status = sd_dma_read(dma, 1, DMA_INTSTATUS);
        chen = sd_dma_read(dma, 1, DMA_CHEN);
        if ((status & ~SD_DMA_OWNED_STATUS) ||
            (chen & ~SD_DMA_OWNED_CHEN)) {
            ret = -EIO;             /* another owner's channel is visible */
            break;
        }
        if (status & (SD_DMA_INT_ERROR | SD_DMA_INT_ABORT)) {
            ret = -EIO;
            break;
        }
        if ((status & (SD_DMA_INT_TC_TX | SD_DMA_INT_TC_RX)) ==
            (SD_DMA_INT_TC_TX | SD_DMA_INT_TC_RX)) {
            unsigned int left_tx = sd_dma_read(dma, 1,
                channel_offset(SD_DMA_TX_CHANNEL, DMA_CH_TRANSIZE));
            unsigned int left_rx = sd_dma_read(dma, 1,
                channel_offset(SD_DMA_RX_CHANNEL, DMA_CH_TRANSIZE));

            chen = sd_dma_read(dma, 1, DMA_CHEN);
            spi_status = sd_dma_read(dma, 0, SPI_STATUS);
            if (!chen && !left_tx && !left_rx &&
                !(spi_status & SD_DMA_SPI_BUSY) &&
                (spi_status & SD_DMA_SPI_FIFO_EMPTY) == SD_DMA_SPI_FIFO_EMPTY) {
                dma->last_status = status;
                dma->last_tx_left = left_tx;
                dma->last_rx_left = left_rx;
                ret = 0;
                break;
            }
        }
        if (sd_dma_time_us(dma) - start >= SD_DMA_TIMEOUT_US) {
            ret = -ETIMEDOUT;
            break;
        }
        sd_dma_pause(dma);
    }

    if (ret) {
        ret = finish_failure(dma, ret);
        return ret;
    }

    spi_requests(dma, 0);
    clear_observed_status(dma, dma->last_status);

    ret = dma->memory.acquire(dma->memory.context);
    if (ret) {
        dma->poisoned = 1;
        return ret;
    }

    if (rx) {
        for (count = 0; count < n; ++count)
            rx[count] = dma->memory.rx_cpu[count];
    }

    return 0;
}

int sd_dma_idle(struct sd_dma *dma)
{
    unsigned int status, chen;

    if (!dma)
        return -EINVAL;
    if (dma->poisoned)
        return -EIO;
    if (!dma->ready)
        return -EIO;

    chen = sd_dma_read(dma, 1, DMA_CHEN);
    status = sd_dma_read(dma, 0, SPI_STATUS);
    if (chen || (status & SD_DMA_SPI_BUSY) ||
        ((status & SD_DMA_SPI_FIFO_EMPTY) != SD_DMA_SPI_FIFO_EMPTY) ||
        sd_dma_read(dma, 1, DMA_INTSTATUS))
        return -EBUSY;

    return 0;
}

int sd_dma_stop(struct sd_dma *dma)
{
    int ret = sd_dma_idle(dma);

    if (!ret)
        dma->ready = 0;
    return ret;
}
