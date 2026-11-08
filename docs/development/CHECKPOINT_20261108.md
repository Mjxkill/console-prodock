# Development checkpoint — 8 November 2026

This is a source checkpoint, not a new qualified FPGA release. The selected
public board releases remain described in [RELEASES](../RELEASES.md).

## Working features and current investigations

| Area | Observed result | Remaining work |
|---|---|---|
| Pro Dock startup | Resident FPGA, SD U-Boot/Linux and game autostart observed; USB software transfer exercised | Physical cold-power-cycle qualification and complete update workflow |
| SD SPI | Common DMA transfer engine and Linux/U-Boot adapters implemented; host error-path and ownership tests pass | Explain remaining full-request latency using per-request measurements |
| Neo | USB11 experimental route loads into SRAM, CPU JTAG examination succeeds, HDMI pattern confirmed | GPU COPY diagnosis, remaining timing violations, complete Linux/game qualification |
| Game | Shared LCD/720p profiles, packed world resources, full-tour route and expanded activities in source | Camera avoidance prototype integration, further scene polish and hardware performance work |

The Neo USB11 timing report gives setup **−1.319 ns**, hold **+0.124 ns**,
recovery **−0.068 ns**, and removal **+0.346 ns**. Displaying its internal pattern
does not qualify DDR rendering, GPU command execution or all clock crossings.
The earlier working reference is retained separately.

The latest single-block SD observation measured **14.350 ms around a userspace
512-byte read**. It is not a DMA wire-time measurement. Independent sysfs counter
reads were observed to straddle background SPI activity; aggregate deltas from
such snapshots cannot be treated as one atomic request record. A diagnostic
kernel with a per-request ledger is built but has not yet been installed.

## Validation boundaries

The Linux/SPI checkpoint passes the existing autostart, SD game package, DMA
core, Linux DMA, U-Boot DMA and autostart error tests. The core model reports
308 checks, Linux adapter 322 checks, and U-Boot adapter 140 checks. These are
host tests; they do not establish SD throughput on hardware.

The protected dual-board reference and all 877 inputs of the preceding
18-group host regression were checked unchanged before this checkpoint.
The dashboard collector passes 23 tests. Current experimental FPGA builds
and raw diagnostics remain separate from maintained source and selected releases.

The game test target passes 20 native scenarios, its world checks, 28 resource
pack cases and 13 export cases. A cancellation test previously compared whole
C structures including an uninitialized padding byte. It now compares the
defined fields and array contents; the runtime behavior was not changed to
hide that test defect.

Some existing game helper headers still contain inline function bodies.
Moving those implementations into coherent C modules remains explicit code
quality debt. This checkpoint does not claim that all historical code already
meets the current module and interface rules.
