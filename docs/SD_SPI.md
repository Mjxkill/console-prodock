# SD, SPI and boot performance

## Observed SD boot chain

The **30 October 2026 R6 test on Pro Dock** observed the complete software chain:

```text
resident ROM bootstrap → U-Boot from SD → Linux from SD → game autostart
```

The [boot receipt](../TESTS/prodock_new_20261028/sd_update_20261030_01/boot_observation.json)
records autostart, graphics-ready and game telemetry, without CPU program
injection or UART commands to start those stages. The FPGA image SHA-256 was
`0a0ab081f12739767493bac8bac9247fe20d6a9cf83d54405f64d2a34015ed60`.
The FPGA had been loaded into SRAM by the host; the run did not program flash
or test autonomous FPGA configuration after power-on. Its UART capture has no
reliable end-to-end boot duration. **SD boot worked; its speed remained an issue.**

This is a result for that exact R6/SD package, not a claim that every later
instrumented kernel or SD image has been qualified. See
[installation](INSTALLATION.md) for preparing and selecting packages.

## Actual controller path

The maintained SD path uses the **native Andes ATCSPI200 SPI controller inside
the AE350 integration**, not a newly instantiated FPGA SD engine.
The controller base is `0xf0f00000`; GPIO chip select uses the platform adapter.
A separate FPGA SD-controller example exists in the vendor ecosystem, but its
behavior must not be used to explain this driver's measurements.

| Layer | Source / responsibility |
|---|---|
| Shared PIO engine | [`prodock-spi-pio.c`](../linux/drivers/prodock-spi-pio.c): controller configuration, synchronous FIFO exchange and explicit recovery |
| Shared DMA core | [`dma-transfer.c`](../linux/drivers/dma-transfer.c): native ATCDMAC300 channel programming, completion, bounded abort and buffer ownership |
| Shared transfer selection | [`dma-dispatch.c`](../linux/drivers/dma-dispatch.c): DMA chunks up to 512 bytes; final exchanges shorter than 16 bytes use PIO |
| Declaration-only header | [`prodock-spi-pio.h`](../linux/drivers/prodock-spi-pio.h) |
| Linux adapter | [`prodock-spi.c`](../linux/drivers/prodock-spi.c): SPI framework, GPIO CS and platform integration |
| U-Boot adapter | [`prodock_spi.c`](../linux/uboot/overlay/drivers/spi/prodock_spi.c) |
| Bare-metal adapter | [`sd_ae350.c`](../fw_console/sd_ae350.c) |
| SD command protocol | Linux `mmc_spi`, U-Boot MMC SPI, or project [`sd.c`](../fw_console/sd.c), depending on boot stage |
| Filesystem/application | FAT/ext filesystem behavior and game resource loading, outside the SPI exchange loop |

The source core is shared rather than copied into three independently maintained
drivers. Its test register seam is a model interface, not MMIO executed on the
board. Passing that model does not measure bus latency.

## Transfer contract and FIFO algorithm

`SPI_Master_send_receive(spi, tx, rx, count)` is synchronous. TX NULL sends `0xff`;
RX NULL still drains received data. Zero length performs no MMIO. Exact in-place
TX/RX is supported; arbitrary partial buffer overlaps are not.

The implementation splits longer requests into chunks of at most 512 bytes:

1. Configuration is established separately by init or explicit speed selection.
2. A chunk programs its length and primes up to four bytes in TX before start.
3. Each received byte is drained; if more TX bytes remain, the next byte is
   supplied, maintaining the outstanding-byte pipeline.
4. Requests shorter than four bytes are primed only to their actual length.
5. Completion requires all RX consumed and the controller no longer busy.
6. A failure returns a negative error; partial RX is invalid and recovery is
   required before another exchange. Recovery never replays the failed data.

Chip select belongs to the adapter and stays unchanged between internal chunks.
The function does not print progress or redraw the display in its data loop.
It does not silently lower frequency to make repeated failures look successful.
The header contains declarations and contracts, not function implementations.

## Clock policy and uncertainty

SD identification starts at a low clock (nominally 400 kHz), then normal data
operation targets **20 MHz**. This protocol transition is different from changing
speed opportunistically after errors. The shared engine has an explicit speed
function; the adapter/framework's requests must be checked against its policy.

With an effective 80 MHz SPI source and ordinary divider mode:

```text
SCK = source / [2 × (DIV + 1)]
20 MHz → DIV = 1
```

`DIV` is the low byte of TIMING at offset `0x40`; other bits may make the complete
register value different from `1`. The `0xff` bypass behavior is a separate case.
The nominal 80 MHz follows the integration/clock setup; **SCK has not been measured
at the SD pins in the latest diagnosis**. Those pins are inaccessible to the
available instruments. A register readback is not an independent clock measurement.

The known upstream U-Boot issue of restoring an old TIMING value was investigated.
It should not be asserted as the cause here merely because a similar controller
has that historical bug. The current shared driver and actual running binary
must be inspected separately.

## Measurement boundaries

| Scope | Includes | Does not automatically establish |
|---|---|---|
| FIFO PIO loop | STATUS/DATA MMIO service during payload movement | Physical SCK or SD command response latency |
| Complete controller chunk | Preparation, PIO, completion | Complete MMC command or application read |
| MMC request | Commands, tokens, payload, CRC/busy and driver scheduling | Filesystem metadata and every application overhead |
| `pread` | Time inside the application's read call | Game decoding/upload/render time |
| Game startup | Resources, decode, uploads, initialization | SPI-only throughput |

An earlier PIO run of 411 internal **512-byte** chunks confirmed exactly 512 bytes
sent and received each. Their approximate results were:

| Population | Mean | Minimum | Maximum |
|---|---:|---:|---:|
| PIO loop, 411 chunks | 7.106 ms | See per-chunk retained report | See per-chunk retained report |
| Complete chunk, same 411 chunks | 7.394 ms | 6.194 ms | 8.795 ms |
| Application `pread(512)`, separate three samples | 20.576 ms | 19.148 ms | 22.985 ms |

The last row is **not the same population or interval** as the first two.
An older approximately 26 ms observation must not be relabeled as the current
PIO time. Subtracting unrelated means does not locate an overhead.
Cycle-based conversions assume the stated 800 MHz core clock; retain raw cycles
and conversion assumptions alongside milliseconds. Linux, U-Boot and bare-metal
timeout clocks use different facilities; their cost is not interchangeable.

## What the observations suggest, and what they do not prove

At a continuous 20 MHz clock, 512 payload bytes alone occupy 204.8 microseconds.
A much larger software interval needs to be located, not explained by quoting
the theoretical link speed.

The measured payload loop had no observed RX-empty wait. That is consistent
with the CPU/MMIO path servicing the FIFO more slowly than SPI can fill it,
but is not proof of which instruction, bridge or interruption causes the cost.
Generated code includes ordered MMIO/fences. There is no explicit cache flush
for every payload byte in the source loop. A fence is not itself a cache flush;
its observed cost depends on the system's outstanding transactions.

The following remain distinct hypotheses: MMIO/ordering latency, scheduling or
interrupt interference, source clock configuration, controller gaps, MMC token
waiting and higher-layer transactions. Logging every byte would change the
measurement and cannot be used as neutral evidence.

## DMA work

The native ATCDMAC300 is at `0xf0c00000` (ID `01023000`, configuration
`c141c108`). Diagnostic Linux builds have exercised actual SPI DMA transfers
and SD reads on Pro Dock. The maintained Linux and U-Boot drivers now use the
shared implementation with `CONFIG_PRODOCK_SPI_DMA=y` in both profiles. Both
canonical images are installed on the second Pro Dock. Normal automatic SD boot
reached `6.12.112-prodock-spi-dma-r1` and its shell; a 262,514-byte file read and
temporary write followed by unmount/read-only mount both passed full SHA checks.
The temporary file was removed and SD left read-only. Exact evidence is in the
[hardware result](../TESTS/spi_dma_production_20261107/HARDWARE_RESULT.json) and
[integration test record](../TESTS/spi_dma_production_20261107/TEST_RECORD.md).

The initial U-Boot banner is absent, so the original aggregate capture remains
`passed=false` despite the observed Linux boot. The pre-existing FAT dirty-volume
warning and UART missing-IRQ message remain documented; no filesystem repair was
performed, and the one-byte UART RX configuration is a separate diagnostic.
These tests used the existing R6 FPGA image reloaded into SRAM. They do not
establish a physical power-cycle boot, measured throughput improvement or new
DMA-related filesystem corruption. Filesystem inspection remains outstanding.

On 8 November, the same R6 bitstream was programmed into persistent FPGA flash
and verified by a complete 16 MiB readback. Its subsequent flash reload started
U-Boot and this DMA-enabled Linux automatically. The new passive capture includes
the U-Boot banner and all startup checks passed. This does not change the earlier
incomplete capture verdict. Game autostart was disabled; no physical power cycle
was performed. See the [flash startup record](development/PRODOCK_FLASH_20261108.md).

The DMA path uses channel 0 for TX and channel 1 for RX. RX is armed before TX;
SPI starts after TX has supplied its FIFO. Both channels must complete with zero
residual counts, no error, and an idle SPI with empty FIFOs before success.
The driver copies received bytes to the caller only after acquiring its private
RX buffer. DMA errors are returned, not retried through PIO. An unsuccessful
abort retains the buffers and blocks further transfers rather than allowing DMA
to write freed memory.

Linux uses private pages and the platform SBI cache service. U-Boot runs in
M-mode and needs the equivalent A25 cache operation; the generic U-Boot cache
stubs are not sufficient on this configuration. Publication and acquisition
are explicit ownership boundaries. This is a direct, synchronously polled DMA
driver, not an interrupt-driven Linux DMAengine provider.

The ROM bootstrap remains PIO. Linux and U-Boot keep PIO for short command,
token and CRC exchanges. No DMA memory benchmark or diagnostic timing ring is
required at normal probe or in the production transfer loop.

The r5 experiment collected 16 samples per mode at each of ten sizes. For
512 bytes, the medians were:

| Interval | Median |
|---|---:|
| PIO transfer into cacheable CPU memory | 451.387 µs |
| PIO through subsequent whole-L1D cache-service return | 607.358 µs |
| DMA transfer completion | 595.661 µs |
| DMA through CPU buffer acquisition | 753.201 µs |
| DMA publication before the transfer, measured separately | 118.963 µs |

These are SPI primitive intervals, not complete SD reads. Whole-cache service
return is not a physical DDR timestamp, nor does it establish equal memory
traffic between PIO and DMA. At nominal 20 MHz the 512-byte wire payload alone
would take 204.8 µs. No speedup is inferred by comparing intervals with different
endpoints. Raw samples, extremes and scope are retained in the
[r5 hardware test record](../TESTS/spi_memory_completion_20261107/HARDWARE_TEST_RECORD.md).

## Tests and next discriminating checks

The publication regression runs seven separate local suites:

```sh
python3 linux/tests/test_spi_pio.py --out /tmp/spi_pio.json
python3 linux/tests/test_spi_linux.py --out /tmp/spi_linux.json
python3 linux/tests/test_spi_uboot.py --out /tmp/spi_uboot.json
python3 linux/tests/test_mmc_spi_init.py --out /tmp/mmc_spi_init.json
python3 linux/tests/test_spi_dma_core.py
python3 linux/tests/test_spi_dma_linux.py
python3 linux/tests/test_spi_uboot_dma.py
```

These model FIFO ordering, boundaries, errors, adapter behavior and initialization.
They are not SD throughput tests. Hardware work should retain raw intervals,
lengths, min/max and the exact running image, then isolate one variable at a time.
Measurements are stored in RAM and printed after transfers. Full-screen game
mode suppresses dashboard redraw/SD collection, but other system traffic must
still be accounted for.

Boot functionality and storage performance are separate results: the R6 SD
startup chain works in the recorded test, while the long transfer times remain
under investigation.
