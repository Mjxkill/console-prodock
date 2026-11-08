#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "prodock-spi-dma.h"
#include "prodock-spi-pio.h"

void model_reset(void);
void model_bind_memory(unsigned char *tx_cpu, unsigned char *rx_cpu,
                       unsigned int capacity, unsigned int tx_bus,
                       unsigned int rx_bus);
void model_set_u32(const char *key, unsigned int value);
void model_note_publish(int ret);
void model_note_acquire(int ret);
void model_clear_events(void);
void model_dump(void);
unsigned int model_chen(void);

static unsigned char appbuf[4096] __attribute__((aligned(64)));
static unsigned char rxapp[4096] __attribute__((aligned(64)));
static unsigned char memtx[4096] __attribute__((aligned(64)));
static unsigned char memrx[4096] __attribute__((aligned(64)));

static struct sd_dma dma;
static struct sd_dma_memory mem;
static struct atcspi200 pio;

static int pub_ret;
static int acq_ret;
static int pub_count;
static int acq_count;
static int init_ret = 999;
static int exch_ret = 999;
static int exch2_ret = 999;
static int stop_ret = 999;
static int disp_ret = 999;
static unsigned int report_len;
static unsigned char *report_ptr;

static int cb_publish(void *ctx)
{
    (void)ctx;
    pub_count++;
    model_note_publish(pub_ret);
    return pub_ret;
}

static int cb_acquire(void *ctx)
{
    (void)ctx;
    acq_count++;
    model_note_acquire(acq_ret);
    return acq_ret;
}

static void base_setup(void)
{
    model_reset();
    memset(&dma, 0, sizeof(dma));
    memset(&mem, 0, sizeof(mem));
    memset(&pio, 0, sizeof(pio));
    pio.ready = 1;
    memset(appbuf, 0, sizeof(appbuf));
    memset(rxapp, 0, sizeof(rxapp));
    memset(memtx, 0, sizeof(memtx));
    memset(memrx, 0, sizeof(memrx));
    model_bind_memory(memtx, memrx, 2048u, 0x10000000u, 0x10002000u);
    mem.tx_cpu = memtx;
    mem.rx_cpu = memrx;
    mem.tx_bus = 0x10000000u;
    mem.rx_bus = 0x10002000u;
    mem.capacity = 2048u;
    mem.context = 0;
    mem.ready = 1;
    mem.publish = cb_publish;
    mem.acquire = cb_acquire;
    pub_ret = 0;
    acq_ret = 0;
    pub_count = 0;
    acq_count = 0;
    report_len = 0;
    report_ptr = rxapp;
}

static int do_init(void)
{
    return sd_dma_init(&dma, (void *)(uintptr_t)0x1000u, 0x20000000u,
                       (void *)(uintptr_t)0x2000u, &mem);
}

static void fill_pattern(void)
{
    size_t i;

    for (i = 0; i < sizeof(appbuf); i++)
        appbuf[i] = (unsigned char)((i * 37u + 11u) & 0xffu);
    memset(rxapp, 0x5a, sizeof(rxapp));
    memset(memtx, 0, sizeof(memtx));
    memset(memrx, 0, sizeof(memrx));
}

static void begin_exchange(unsigned int check_len)
{
    model_clear_events();
    pub_count = 0;
    acq_count = 0;
    fill_pattern();
    report_len = check_len;
    report_ptr = rxapp;
}

static void print_report(void)
{
    unsigned int i;

    printf("INIT_RET %d\n", init_ret);
    printf("EXCH_RET %d\n", exch_ret);
    printf("EXCH2_RET %d\n", exch2_ret);
    printf("STOP_RET %d\n", stop_ret);
    printf("DISP_RET %d\n", disp_ret);
    printf("READY %u\n", dma.ready);
    printf("POISONED %u\n", dma.poisoned);
    printf("PUB %d\n", pub_count);
    printf("ACQ %d\n", acq_count);
    printf("LAST_STATUS %u\n", dma.last_status);
    printf("LAST_TX_LEFT %u\n", dma.last_tx_left);
    printf("LAST_RX_LEFT %u\n", dma.last_rx_left);
    printf("MODEL_CHEN %u\n", model_chen());
    printf("RXHEX %u ", report_len);
    for (i = 0; i < report_len; i++)
        printf("%02x", report_ptr[i]);
    printf("\n");
    model_dump();
}

int main(int argc, char **argv)
{
    const char *sc;
    const char *kind;
    unsigned int n;
    unsigned char *app_rx;

    (void)argc;
    if (argc < 2)
        return 2;
    sc = argv[1];
    base_setup();

    if (!strcmp(sc, "init_ok")) {
        init_ret = do_init();
    } else if (!strcmp(sc, "init_bad_id")) {
        model_set_u32("id", 0x02023000u);
        init_ret = do_init();
    } else if (!strcmp(sc, "init_id_masked")) {
        model_set_u32("id", 0x010230ffu);
        init_ret = do_init();
    } else if (!strcmp(sc, "init_bad_cfg")) {
        model_set_u32("cfg", 0u);
        init_ret = do_init();
    } else if (!strcmp(sc, "init_bad_format")) {
        model_set_u32("format", 0x00000600u);
        init_ret = do_init();
    } else if (!strcmp(sc, "init_ready0")) {
        mem.ready = 0;
        init_ret = do_init();
    } else if (!strcmp(sc, "init_cap511")) {
        mem.capacity = 511u;
        init_ret = do_init();
    } else if (!strcmp(sc, "init_align_bus")) {
        mem.tx_bus += 1u;
        init_ret = do_init();
    } else if (!strcmp(sc, "init_align_cpu")) {
        mem.tx_cpu = memtx + 1;
        init_ret = do_init();
    } else if (!strcmp(sc, "init_overlap")) {
        mem.rx_bus = mem.tx_bus + 64u;
        init_ret = do_init();
    } else if (!strcmp(sc, "init_foreign_chen")) {
        model_set_u32("chen", 4u);
        init_ret = do_init();
    } else if (!strcmp(sc, "init_foreign_status")) {
        model_set_u32("intstatus", 1u << 24);
        init_ret = do_init();
    } else if (!strcmp(sc, "exchange")) {
        n = (unsigned int)strtoul(argv[2], 0, 0);
        kind = argv[3];
        init_ret = do_init();
        begin_exchange(n ? n : 16u);
        if (!strcmp(kind, "inplace")) {
            report_ptr = appbuf;
            exch_ret = sd_dma_exchange(&dma, appbuf, appbuf, n);
        } else if (!strcmp(kind, "txonly")) {
            exch_ret = sd_dma_exchange(&dma, appbuf, 0, n);
        } else if (!strcmp(kind, "rxonly")) {
            exch_ret = sd_dma_exchange(&dma, 0, rxapp, n);
        } else {
            exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, n);
        }
    } else if (!strcmp(sc, "exchange_dirty_chen")) {
        init_ret = do_init();
        model_set_u32("chen", 4u);
        begin_exchange(8u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 8u);
    } else if (!strcmp(sc, "exchange_dirty_status")) {
        init_ret = do_init();
        model_set_u32("intstatus", 1u << 24);
        begin_exchange(8u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 8u);
    } else if (!strcmp(sc, "exchange_dirty_spi")) {
        init_ret = do_init();
        model_set_u32("spi_status", 0u);
        begin_exchange(8u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 8u);
    } else if (!strcmp(sc, "exchange_dirty_control")) {
        init_ret = do_init();
        model_set_u32("spi_control", 0x18u);
        begin_exchange(8u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 8u);
    } else if (!strcmp(sc, "publish_error")) {
        init_ret = do_init();
        begin_exchange(64u);
        pub_ret = -EIO;
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 64u);
    } else if (!strcmp(sc, "prefill_timeout")) {
        init_ret = do_init();
        model_set_u32("prefill_stuck", 1u);
        begin_exchange(64u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 64u);
    } else if (!strcmp(sc, "tc_error")) {
        init_ret = do_init();
        model_set_u32("mode", 1u);
        begin_exchange(64u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 64u);
    } else if (!strcmp(sc, "tc_abort")) {
        init_ret = do_init();
        model_set_u32("mode", 2u);
        begin_exchange(64u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 64u);
    } else if (!strcmp(sc, "residual_tx")) {
        init_ret = do_init();
        model_set_u32("residual_tx", 1u);
        begin_exchange(64u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 64u);
    } else if (!strcmp(sc, "residual_rx")) {
        init_ret = do_init();
        model_set_u32("residual_rx", 1u);
        begin_exchange(64u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 64u);
    } else if (!strcmp(sc, "stuck_channel")) {
        init_ret = do_init();
        model_set_u32("mode", 1u);
        model_set_u32("stuck", 1u);
        begin_exchange(64u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 64u);
    } else if (!strcmp(sc, "acquire_fail")) {
        init_ret = do_init();
        begin_exchange(64u);
        acq_ret = -EIO;
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 64u);
    } else if (!strcmp(sc, "foreign_abort")) {
        init_ret = do_init();
        model_set_u32("mode", 1u);
        model_set_u32("foreign_chen", 4u);
        begin_exchange(64u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 64u);
    } else if (!strcmp(sc, "foreign_status")) {
        init_ret = do_init();
        model_set_u32("foreign_status", 1u << 24);
        begin_exchange(64u);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 64u);
    } else if (!strcmp(sc, "poisoned_reject")) {
        init_ret = do_init();
        begin_exchange(32u);
        acq_ret = -EIO;
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 8u);
        model_clear_events();
        pub_count = 0;
        acq_count = 0;
        acq_ret = 0;
        exch2_ret = sd_dma_exchange(&dma, appbuf, rxapp, 8u);
    } else if (!strcmp(sc, "unready_reject")) {
        init_ret = do_init();
        begin_exchange(32u);
        dma.ready = 0;
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 8u);
    } else if (!strcmp(sc, "stop_ok")) {
        init_ret = do_init();
        model_clear_events();
        stop_ret = sd_dma_stop(&dma);
    } else if (!strcmp(sc, "stop_busy")) {
        init_ret = do_init();
        model_set_u32("chen", 4u);
        model_clear_events();
        stop_ret = sd_dma_stop(&dma);
    } else if (!strcmp(sc, "stop_status")) {
        init_ret = do_init();
        model_set_u32("intstatus", 1u << 24);
        model_clear_events();
        stop_ret = sd_dma_stop(&dma);
    } else if (!strcmp(sc, "stop_poisoned")) {
        init_ret = do_init();
        dma.poisoned = 1;
        model_clear_events();
        stop_ret = sd_dma_stop(&dma);
    } else if (!strcmp(sc, "stop_unready")) {
        init_ret = do_init();
        dma.ready = 0;
        model_clear_events();
        stop_ret = sd_dma_stop(&dma);
    } else if (!strcmp(sc, "dispatch")) {
        n = (unsigned int)strtoul(argv[2], 0, 0);
        kind = argv[3];
        init_ret = do_init();
        begin_exchange(n ? n : 16u);
        if (!strcmp(kind, "inplace")) {
            report_ptr = appbuf;
            disp_ret = prodock_spi_dma_transfer(&dma, &pio, appbuf, appbuf,
                                                n);
        } else if (!strcmp(kind, "txonly")) {
            disp_ret = prodock_spi_dma_transfer(&dma, &pio, appbuf, 0, n);
        } else if (!strcmp(kind, "rxonly")) {
            disp_ret = prodock_spi_dma_transfer(&dma, &pio, 0, rxapp, n);
        } else {
            disp_ret = prodock_spi_dma_transfer(&dma, &pio, appbuf, rxapp,
                                                n);
        }
    } else if (!strcmp(sc, "idle_then_transfer")) {
        init_ret = do_init();
        begin_exchange(16u);
        stop_ret = sd_dma_idle(&dma);
        if (!stop_ret) stop_ret = sd_dma_idle(&dma);
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 16u);
    } else if (!strcmp(sc, "stop_then_transfer")) {
        init_ret = do_init();
        begin_exchange(16u);
        stop_ret = sd_dma_stop(&dma);
        model_clear_events();
        exch_ret = sd_dma_exchange(&dma, appbuf, rxapp, 16u);
    } else if (!strcmp(sc, "dispatch_dma_fail")) {
        init_ret = do_init();
        model_set_u32("mode", 1u);
        begin_exchange(1024u);
        disp_ret = prodock_spi_dma_transfer(&dma, &pio, appbuf, rxapp,
                                            1024u);
    } else if (!strcmp(sc, "dispatch_poisoned")) {
        init_ret = do_init();
        dma.poisoned = 1;
        begin_exchange(16u);
        disp_ret = prodock_spi_dma_transfer(&dma, &pio, appbuf, rxapp, 15u);
    } else if (!strcmp(sc, "dispatch_unready")) {
        init_ret = do_init();
        dma.ready = 0;
        begin_exchange(32u);
        disp_ret = prodock_spi_dma_transfer(&dma, &pio, appbuf, rxapp, 32u);
    } else if (!strcmp(sc, "dispatch_spi_unready")) {
        init_ret = do_init();
        pio.ready = 0;
        n = (unsigned int)strtoul(argv[2], 0, 0);
        begin_exchange(16u);
        disp_ret = prodock_spi_dma_transfer(&dma, &pio, appbuf, rxapp, n);
    } else if (!strcmp(sc, "dispatch_invalid_dma")) {
        begin_exchange(16u);
        disp_ret = prodock_spi_dma_transfer(0, &pio, appbuf, rxapp, 1u);
    } else if (!strcmp(sc, "dispatch_invalid_pio")) {
        init_ret = do_init();
        begin_exchange(32u);
        disp_ret = prodock_spi_dma_transfer(&dma, 0, appbuf, rxapp, 32u);
    } else if (!strcmp(sc, "dispatch_zero_invalid")) {
        begin_exchange(16u);
        disp_ret = prodock_spi_dma_transfer(0, 0, 0, 0, 0u);
    } else if (!strcmp(sc, "dispatch_pio_fail")) {
        init_ret = do_init();
        model_set_u32("pio_ret", (unsigned int)(-EIO));
        begin_exchange(16u);
        disp_ret = prodock_spi_dma_transfer(&dma, &pio, appbuf, rxapp, 15u);
    } else {
        (void)app_rx;
        return 3;
    }

    print_report();
    return 0;
}
