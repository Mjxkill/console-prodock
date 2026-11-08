// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Host model for the Pro Dock SPI DMA core tests.
 *
 * This file supplies only the platform seam (ordered MMIO, monotonic time,
 * pause) and the shared PIO entry point.  It simulates register state and
 * DMA memory effects from the operations the core actually performs; it does
 * not contain a copy of the transfer policy under test.
 */
#include <stdio.h>
#include <string.h>
#include "prodock-spi-dma.h"

#define MODEL_DMA_WORDS  128u
#define MODEL_SPI_WORDS   64u
#define MODEL_MAX_EVENTS 8192u

#define MODEL_READ     0
#define MODEL_WRITE    1
#define MODEL_PUBLISH  2
#define MODEL_ACQUIRE  3
#define MODEL_PIO      4
#define MODEL_PAUSE    5

#define MODEL_MODE_OK      0u
#define MODEL_MODE_ERROR   1u
#define MODEL_MODE_ABORT   2u

#define MODEL_SPI_TX_EMPTY (1u << 22)
#define MODEL_SPI_RX_EMPTY (1u << 14)
#define MODEL_SPI_IDLE     (MODEL_SPI_TX_EMPTY | MODEL_SPI_RX_EMPTY)

#define MODEL_DMA_CHABORT   0x24u
#define MODEL_DMA_INTSTATUS 0x30u
#define MODEL_DMA_CHEN      0x34u
#define MODEL_CH_BASE       0x40u
#define MODEL_CH_STRIDE     0x20u
#define MODEL_INT_TC        0x00030000u
#define MODEL_INT_ERROR     0x000000ffu
#define MODEL_INT_ABORT     0x0000ff00u

struct model_event {
    unsigned int seq;
    unsigned int kind;
    unsigned int bank;
    unsigned int offset;
    unsigned int value;
    unsigned int aux;
    unsigned long long now;
};

struct model_state {
    unsigned int dma[MODEL_DMA_WORDS];
    unsigned int spi[MODEL_SPI_WORDS];
    unsigned int id;
    unsigned int cfg;
    unsigned int format;
    unsigned int chen;
    unsigned int intstatus;
    unsigned int spi_status;
    unsigned int mode;
    unsigned int residual_tx;
    unsigned int residual_rx;
    unsigned int foreign_chen;
    unsigned int foreign_status;
    unsigned int pause_step;
    int stuck;
    int prefill_stuck;
    int pio_ret;
    unsigned int channel_req;
    int bound;
    unsigned char *tx_cpu;
    unsigned char *rx_cpu;
    unsigned int capacity;
    unsigned int tx_bus;
    unsigned int rx_bus;
    unsigned long long now;
    unsigned int event_count;
    struct model_event events[MODEL_MAX_EVENTS];
};

static struct model_state model;

static unsigned int channel_offset(unsigned int channel, unsigned int field)
{
    return MODEL_CH_BASE + channel * MODEL_CH_STRIDE + field;
}

static void log_event(unsigned int kind, unsigned int bank,
                      unsigned int offset, unsigned int value,
                      unsigned int aux)
{
    struct model_event *event;

    if (model.event_count >= MODEL_MAX_EVENTS)
        return;
    event = &model.events[model.event_count];
    event->seq = model.event_count;
    event->kind = kind;
    event->bank = bank;
    event->offset = offset;
    event->value = value;
    event->aux = aux;
    event->now = model.now;
    model.event_count++;
}

void model_reset(void)
{
    memset(&model, 0, sizeof(model));
    model.id = 0x01023000u;
    model.cfg = 0xc141c108u;
    model.format = 0x00000700u;
    model.spi_status = MODEL_SPI_IDLE;
    model.pause_step = 1000u;
}

void model_bind_memory(unsigned char *tx_cpu, unsigned char *rx_cpu,
                       unsigned int capacity, unsigned int tx_bus,
                       unsigned int rx_bus)
{
    model.tx_cpu = tx_cpu;
    model.rx_cpu = rx_cpu;
    model.capacity = capacity;
    model.tx_bus = tx_bus;
    model.rx_bus = rx_bus;
    model.bound = tx_cpu && rx_cpu && capacity;
}

void model_set_u32(const char *key, unsigned int value)
{
    if (!strcmp(key, "id"))
        model.id = value;
    else if (!strcmp(key, "cfg"))
        model.cfg = value;
    else if (!strcmp(key, "format"))
        model.format = value;
    else if (!strcmp(key, "chen"))
        model.chen = value;
    else if (!strcmp(key, "intstatus"))
        model.intstatus = value;
    else if (!strcmp(key, "spi_status"))
        model.spi_status = value;
    else if (!strcmp(key, "spi_control"))
        model.spi[0x30 / 4] = value;
    else if (!strcmp(key, "mode"))
        model.mode = value;
    else if (!strcmp(key, "residual_tx"))
        model.residual_tx = value;
    else if (!strcmp(key, "residual_rx"))
        model.residual_rx = value;
    else if (!strcmp(key, "foreign_chen"))
        model.foreign_chen = value;
    else if (!strcmp(key, "foreign_status"))
        model.foreign_status = value;
    else if (!strcmp(key, "pause_step"))
        model.pause_step = value;
    else if (!strcmp(key, "stuck"))
        model.stuck = value ? 1 : 0;
    else if (!strcmp(key, "prefill_stuck"))
        model.prefill_stuck = value ? 1 : 0;
    else if (!strcmp(key, "pio_ret"))
        model.pio_ret = (int)value;
}

unsigned int model_chen(void)
{
    return model.chen;
}

void model_note_publish(int ret)
{
    log_event(MODEL_PUBLISH, 2u, 0u, (unsigned int)ret, model.chen);
}

void model_note_acquire(int ret)
{
    log_event(MODEL_ACQUIRE, 2u, 0u, (unsigned int)ret, model.chen);
}

void model_clear_events(void)
{
    model.event_count = 0;
}

void model_dump(void)
{
    unsigned int i;

    for (i = 0; i < model.event_count; i++) {
        const struct model_event *event = &model.events[i];

        printf("EV %u %u %u %u %u %u %llu\n", event->seq, event->kind,
               event->bank, event->offset, event->value, event->aux,
               event->now);
    }
}

static void run_dma(void)
{
    unsigned int n = (model.spi[0x20 / 4] & 0xfffu) + 1u;
    unsigned int i;

    if ((model.channel_req & 0x3u) != 0x3u)
        return;
    model.channel_req = 0;
    if (model.mode == MODEL_MODE_OK && model.bound) {
        if (n > model.capacity)
            n = model.capacity;
        if (model.rx_cpu != model.tx_cpu) {
            for (i = 0; i < n; i++)
                model.rx_cpu[i] = model.tx_cpu[i];
        }
    }

    model.dma[channel_offset(0u, 4u) / 4] = model.residual_tx;
    model.dma[channel_offset(1u, 4u) / 4] = model.residual_rx;
    model.spi_status = MODEL_SPI_IDLE;

    if (model.mode == MODEL_MODE_ERROR) {
        model.intstatus = MODEL_INT_ERROR | MODEL_INT_TC |
                          model.foreign_status;
        model.chen = 0x3u | model.foreign_chen;
    } else if (model.mode == MODEL_MODE_ABORT) {
        model.intstatus = MODEL_INT_ABORT | MODEL_INT_TC |
                          model.foreign_status;
        model.chen = 0x3u | model.foreign_chen;
    } else {
        model.intstatus = MODEL_INT_TC | model.foreign_status;
        model.chen = model.foreign_chen;
    }
}

unsigned int sd_dma_read(struct sd_dma *dma, int dma_registers,
                         unsigned int offset)
{
    unsigned int value;

    (void)dma;
    if (dma_registers) {
        if (offset == 0x00u)
            value = model.id;
        else if (offset == 0x10u)
            value = model.cfg;
        else if (offset == MODEL_DMA_CHEN)
            value = model.chen;
        else if (offset == MODEL_DMA_INTSTATUS)
            value = model.intstatus;
        else
            value = offset / 4u < MODEL_DMA_WORDS ?
                    model.dma[offset / 4u] : 0u;
    } else {
        if (offset == 0x10u)
            value = model.format;
        else if (offset == 0x34u)
            value = model.spi_status;
        else
            value = offset / 4u < MODEL_SPI_WORDS ?
                    model.spi[offset / 4u] : 0u;
    }
    log_event(MODEL_READ, dma_registers ? 1u : 0u, offset, value, 0u);
    return value;
}

void sd_dma_write(struct sd_dma *dma, int dma_registers, unsigned int offset,
                  unsigned int value)
{
    (void)dma;
    log_event(MODEL_WRITE, dma_registers ? 1u : 0u, offset, value, 0u);

    if (dma_registers) {
        if (offset == MODEL_DMA_CHEN) {
            model.chen = value;
        } else if (offset == MODEL_DMA_INTSTATUS) {
            model.intstatus &= ~value;
        } else if (offset == MODEL_DMA_CHABORT) {
            if (!model.stuck)
                model.chen &= ~value;
        } else if (offset >= MODEL_CH_BASE && offset < 0x80u &&
                   ((offset - MODEL_CH_BASE) % MODEL_CH_STRIDE) == 0u) {
            unsigned int channel = (offset - MODEL_CH_BASE) /
                                   MODEL_CH_STRIDE;
            model.dma[offset / 4u] = value;
            if (value & 1u) {
                model.channel_req |= 1u << channel;
                model.chen |= 1u << channel;
            }
        } else if (offset / 4u < MODEL_DMA_WORDS) {
            model.dma[offset / 4u] = value;
        }
    } else {
        if (offset == 0x30u) {
            model.spi[offset / 4u] = value;
            if (value & 0x18u)
                model.spi_status = model.prefill_stuck ?
                                   MODEL_SPI_TX_EMPTY : 0u;
            else
                model.spi_status = MODEL_SPI_IDLE;
        } else if (offset == 0x24u) {
            model.spi[offset / 4u] = value;
            run_dma();
        } else if (offset / 4u < MODEL_SPI_WORDS) {
            model.spi[offset / 4u] = value;
        }
    }
}

unsigned long long sd_dma_time_us(struct sd_dma *dma)
{
    (void)dma;
    return model.now;
}

void sd_dma_pause(struct sd_dma *dma)
{
    (void)dma;
    model.now += model.pause_step;
    log_event(MODEL_PAUSE, 2u, 0u, (unsigned int)model.now, model.chen);
}

int SPI_Master_send_receive(struct atcspi200 *spi, const unsigned char *tx,
                            unsigned char *rx, unsigned int count)
{
    unsigned int i;

    (void)spi;
    log_event(MODEL_PIO, 2u, (unsigned int)model.pio_ret, count, model.chen);
    if (model.pio_ret)
        return model.pio_ret;
    if (rx && tx != rx) {
        for (i = 0; i < count; i++)
            rx[i] = tx ? tx[i] : 0xffu;
    }
    return 0;
}
