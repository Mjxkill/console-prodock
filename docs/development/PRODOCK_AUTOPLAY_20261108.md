# Pro Dock autonomous full-tour startup — 8 November 2026

The development board started its full-tour game automatically after a
reset-only reload of its existing R6 FPGA flash. The first board was left
running unchanged. This test did not include a physical power cycle.

## Procedure and evidence

Linux, the game and its checksum were installed through SOFT-USB, independently
read back from SD, and the filesystem unmounted. Existing files were retained
as backups. U-Boot remained the previously verified DMA-enabled image.

The observer then reset the selected FPGA and only received console output.
It uploaded no FPGA image, sent no UART bytes, wrote no SD/flash data and used
no CPU debugger during startup. The observed sequence was:

1. Existing FPGA flash and resident loader.
2. U-Boot reading and accepting the Linux payload from SD.
3. Linux `6.12.112-prodock-spi-dma-r1` registering SD and GPU.
4. Autostart launching `LUMA3D.ELF --full-tour`.
5. Hardware graphics ready and three advancing game telemetry windows.

The complete observation lasted 247.17 seconds, including startup and the
telemetry observation. This is not a measured SD transfer duration or a game
frame-rate average. Loading latency remains unresolved.

- [SD installation receipt](../../TESTS/prodock_autostart_20261108/delivery_root/resume_run_01/result.json)
- [Autonomous startup receipt](../../TESTS/prodock_autostart_20261108/autoplay_boot_01/result.json)
- [Captured console bytes](../../TESTS/prodock_autostart_20261108/autoplay_boot_01/capture.bin)

| Installed file | SHA-256 |
|---|---|
| `LINUX.BIN` | `f904bd9cfd68115ff0673dca54fbe82e288419bc1b82c6c8b1e04e3dfd2b1d21` |
| `LUMA3D.ELF` | `5722134d95af4e6813840b1ab76f3dd60e2c1c9b0c4cc4cd16cc861e7d301577` |
| `GAME.SHA` | `5e019ccd28e24bb4198227a6675f206caa6788d57284701aaf73368fc502d638` |

## Current source integration

The public builder now installs one shared autostart hook with explicit board
profiles and packages the optional Linux executable/checksum. Pro Dock enables
autostart; Neo disables it. The hook reports command failures faithfully and
makes one mount attempt. The init caller continues to the terminal on failure.

The source hook was simplified after the successful hardware run to correct
masked error statuses and unnecessary mount retries. Its rootfs/profile tests,
five shell behavior groups and four package-test groups pass locally. Those
new source bytes have not been rebuilt into the installed image or tested on
the board. The hardware result above applies only to the listed image hashes.

- [Source integration record](../../TESTS/prodock_autostart_20261108/simplify/ROOT_INTEGRATION.json)
- [Error-contract test record](../../TESTS/prodock_autostart_20261108/simplify/TEST_RECORD.md)
- [Build and package instructions](../INSTALLATION.md#build-u-boot-and-an-sd-package)

Remaining checks include physical power cycling, the new hook on the target,
UART input below its FIFO trigger threshold, and complete SD-request latency.
