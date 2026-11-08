# Pro Dock R6 flash startup — 8 November 2026

**R6 was programmed into persistent FPGA flash, verified, and successfully
reloaded from flash. U-Boot then loaded Linux from SD automatically.**

| Check | Observed result |
|---|---|
| Hardware | Tang Mega Pro Dock 138K, GW5AST-138, Winbond W25Q128 external flash |
| Original flash backup | Two independent 16 MiB reads were identical |
| Programming | One write with openFPGALoader 1.1.1 and successful internal verification |
| Complete readback | All 16 MiB matched the intended image, including preserved bytes outside the R6 payload |
| FPGA startup | R6 reloaded from flash after the programmer's final reset |
| SOFT-USB | Fresh USB 2.0 High-Speed enumeration |
| Software startup | U-Boot banner, SD Linux image read, accepted image CRC, expected kernel and shell |
| Linux | `6.12.112-prodock-spi-dma-r1`; MMC and GPU drivers registered |
| Console intervention | Zero transmitted bytes during boot |
| Game startup | Disabled in this diagnostic Linux image; no game launch claimed for this run |
| Physical power cycle | Not performed in this run |

The FPGA's resident bootstrap still reads U-Boot through PIO. The installed
U-Boot and Linux use the maintained SPI DMA drivers for block transfers; short
protocol transfers use PIO. This startup test is not a new throughput benchmark.

## Exact identities

| Artifact | SHA-256 |
|---|---|
| R6 `.fs` | `0a0ab081f12739767493bac8bac9247fe20d6a9cf83d54405f64d2a34015ed60` |
| Complete programmed flash | `f180653dc06acd276529919a8ad726b741a10f65373a9c8b48f933d400617ba5` |
| SD `UBOOT.BIN` | `e87cab851a77779a32055e1619e261f26ccdb53e893b90b220421f8ebc25f246` |
| SD `LINUX.BIN` | `e88e2d657b3fa06a5a6ec5222c4ca5a01bd4c9d685957905f5e5b7e50fbb8b42` |
| Passive boot log | `2287e4aaececf7eb0f82344372537b44c37a98758d110521728999ce5ba55e15` |

The full flash hash includes preserved pre-existing bytes and is specific to
this installation; the R6 file hash identifies the reusable release image.
The newer DMA software is identified separately from the historical SD release.

The engineering record is retained under `TESTS/prodock_flash_20261108/`, with
independent backups, write/readback logs and the passive boot capture. The
separate working Pro Dock was not programmed and retained its USB generation.

See [release and flashing instructions](../RELEASES.md) and
[SPI/DMA integration status](../SD_SPI.md#dma-work).
