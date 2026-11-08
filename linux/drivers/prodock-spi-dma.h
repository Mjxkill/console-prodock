/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Shared ATCDMAC300/ATCSPI200 contract for Linux and U-Boot.
 * Function bodies belong to .c files. Platform adapters provide ordered MMIO,
 * monotonic microseconds and cache ownership; the core contains no OS calls,
 * probe benchmark, phase recorder, GPIO selection or clock configuration.
 */
#ifndef PRODOCK_SPI_DMA_H
#define PRODOCK_SPI_DMA_H

struct atcspi200;

/* Two private, 64-byte-aligned, non-overlapping CPU and 32-bit bus buffers.
 * capacity >= 512. ready means the platform validated its cache ABI,
 * addresses and exclusive ownership, NOT that a boot-time copy test ran.
 * publish transfers ownership CPU -> DMA only on success; acquire transfers
 * it back only after the caller proves DMA inactive. CPU aliases/shared dirty
 * lines and CPU writes while published are forbidden. Cache operations may
 * cover the whole L1D; no buffer-size latency guarantee is implied.
 */
struct sd_dma_memory {
    unsigned char *tx_cpu;
    unsigned char *rx_cpu;
    unsigned int tx_bus, rx_bus, capacity;
    void *context;
    int ready;
    int (*publish)(void *context);
    int (*acquire)(void *context);
};

/* Channels 0 (TX) and 1 (RX) are exclusively reserved by the platform.
 * Foreign active channels/status are errors, never cleared or aborted.
 * poisoned retains ownership/resources when safe inactivity cannot be proved.
 */
struct sd_dma {
    void *spi_base, *dma_base;
    unsigned int spi_bus;
    struct sd_dma_memory memory;
    unsigned int ready, poisoned;
    unsigned int last_status, last_tx_left, last_rx_left;
};

/* Platform .c implementations. dma_registers selects DMA (1) or SPI (0).
 * Time must advance during polling and abort; no interrupt dependency.
 */
unsigned int sd_dma_read(struct sd_dma *dma, int dma_registers,
                         unsigned int offset);
void sd_dma_write(struct sd_dma *dma, int dma_registers,
                  unsigned int offset, unsigned int value);
unsigned long long sd_dma_time_us(struct sd_dma *dma);
void sd_dma_pause(struct sd_dma *dma);

/* SPI must already be initialized with CS inactive and eight-bit mode 0.
 * Validate memory, exact native DMA ID/CFG and idle ownership; no reset,
 * clock change, physical qualification test or hidden fallback.
 */
int sd_dma_init(struct sd_dma *dma, void *spi_base, unsigned int spi_bus,
                void *dma_base, const struct sd_dma_memory *memory);

/* One native DMA block, 1..512 bytes. A valid handle with n==0 does no MMIO.
 * TX NULL sends FF; RX NULL discards after safely acquiring private RX.
 * Success copies RX after both channels are complete and inactive. Failure
 * preserves its errno, does not publish partial RX, and bounds owned abort
 * to 100 ms. No reset, retry or fallback to PIO. Inspect poisoned before freeing.
 */
int sd_dma_exchange(struct sd_dma *dma, const unsigned char *tx,
                    unsigned char *rx, unsigned int n);

/* Pure proof: ready, not poisoned, channels/SPI/FIFOs/status idle.
 * No state mutation, acknowledgement, abort or reset. Safe to repeat. */
int sd_dma_idle(struct sd_dma *dma);

/* Teardown only: prove idle as above, then clear ready on success. */
int sd_dma_stop(struct sd_dma *dma);

/* Common policy: chunks up to 512 bytes while remaining >= 16 use native DMA;
 * final remainder < 16 uses the shared PIO engine. No change of speed/format/CS.
 * A DMA error returns immediately; an unready/poisoned handle rejects all
 * nonzero work, including a short PIO tail. Count 0 performs no MMIO.
 */
int prodock_spi_dma_transfer(struct sd_dma *dma, struct atcspi200 *pio,
                             const unsigned char *tx, unsigned char *rx,
                             unsigned int len);

#endif
