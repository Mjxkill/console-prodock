# Neo revision B · 720p Linux console

On 4 December 2026 the Tang Mega Neo 138K revision B displayed the Linux console and its live lower dashboard over HDMI. The display remained stable through 3,923 frames and 356 text updates over 65.32 seconds. The FPGA counted zero late scanlines. The observer confirmed the result on the connected display.

Download the [hardware-tested FPGA and Linux bundle](neo-b-hdmi-linux.tar.gz). It contains the FPGA image, U-Boot and the exact Linux package identified in RAM on the board. The Neo-specific display driver reads contiguous palette indices for the lower background and retains the glyph layer.

| Archive member | Purpose |
|---|---|
| `fpga/console_neo_b.fs` | Gowin FPGA image in the board's startup flash during the test |
| `sd/PRODOCK/UBOOT.BIN` | Bootloader verified on the Neo SD card |
| `sd/PRODOCK/LINUX.BIN` | Linux 6.12.112, OpenSBI, Neo device tree and root filesystem with the corrected driver |
| `SHA256SUMS` | SHA-256 digests of the three uncompressed board files |

Verify the downloaded archive from this directory. Extract to an empty directory on the development machine.

```sh
sha256sum -c SHA256SUMS
mkdir neo-b-restored
tar -xzf neo-b-hdmi-linux.tar.gz -C neo-b-restored
(cd neo-b-restored && sha256sum -c SHA256SUMS)
```

The corrected Linux package was loaded into RAM for the physical test. The on-board SD card still held the earlier Linux image at this checkpoint. Booting the corrected package directly from SD is a separate qualification. The archived FPGA still has negative timing margins. Its worst setup slack is −3.874 ns, and its worst hold slack is −2.601 ns.

The [FPGA source archive](fpga-inputs.tar.gz) contains 48 project-owned synthesis inputs and three routing inputs. Its provenance file records the hashes of 41 external dependencies.

[Counter readings](measurements.json) include both endpoints for all three physical measurements. The [manifest](manifest.json) identifies the kernel, device tree, source files and physical measurements. The original component licenses apply. [License scope](../../LICENSE_SCOPE.md)
