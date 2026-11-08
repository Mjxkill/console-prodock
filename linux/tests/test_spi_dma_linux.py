#!/usr/bin/env python3
"""Compile actual Linux DMA adapter, probe, cache backend and MMIO bridge.
Kernel APIs and the separately tested shared DMA sequencer are modeled in C.
No hardware, network, C-includes or header function bodies are used.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent

def run(drivers, headers, mutate=False):
    with tempfile.TemporaryDirectory(prefix="prodock-dma-linux-") as name:
        tmp = Path(name)
        shim = (HERE / "spi_dma_linux_shim.h").read_text()
        (tmp / "kernel.h").write_text(shim)
        names = "linux/io.h linux/module.h linux/platform_device.h linux/property.h linux/slab.h linux/spi/spi.h linux/errno.h linux/ioport.h linux/gfp.h linux/mm.h linux/smp.h linux/string.h linux/delay.h linux/ktime.h asm/sbi.h"
        for file in names.split():
            p = tmp / file
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text('#include <asm-generic/errno.h>\n' if file == 'linux/errno.h' else '#include "kernel.h"\n')
        sources = [drivers / f for f in ("prodock-spi.c", "dma-probe.c", "dma-memory-linux.c", "prodock-spi-dma.c")]
        if mutate:
            original = (drivers / "dma-probe.c").read_text()
            site = "return ctx && !prodock_dma_idle(ctx) && !ctx->pages.published;"
            assert original.count(site) == 1, "ownership mutation site changed"
            mutant = tmp / "dma-probe-mutant.c"
            mutant.write_text(original.replace(site, "return ctx && !prodock_dma_idle(ctx);"))
            sources[1] = mutant
        command = ["gcc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-DCONFIG_PRODOCK_SPI_DMA=1", "-I", str(tmp), "-I", str(headers), *map(str, sources), str(HERE / "spi_dma_linux_model.c"), "-o", str(tmp / "test")]
        subprocess.run(command, check=True, timeout=30)
        result = subprocess.run([str(tmp / "test")], capture_output=True, text=True, timeout=30)
        if mutate:
            assert result.returncode != 0 and "published memory blocks recovery" in result.stderr, result
            print("PASS mutation: removing published ownership guard is rejected")
        else:
            print(result.stdout, end="")
            if result.returncode:
                print(result.stderr, end="")
            result.check_returncode()

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--drivers", type=Path, default=HERE.parent / "drivers")
    parser.add_argument("--headers", type=Path, default=HERE.parent / "drivers")
    args = parser.parse_args()
    run(args.drivers.resolve(), args.headers.resolve())
    run(args.drivers.resolve(), args.headers.resolve(), mutate=True)
