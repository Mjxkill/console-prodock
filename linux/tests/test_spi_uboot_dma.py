#!/usr/bin/env python3
"""Real U-Boot adapter/backend native tests; common DMA sequencing modeled."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]


def run(driver,backend,headers):
    files=[driver,backend,HERE/'spi_uboot_dma_model.c',HERE/'spi_uboot_dma_shim.h',
           headers/'prodock-spi-dma.h',headers/'prodock-spi-pio.h',
           driver.parent/'prodock_spi_dma.h']
    report=dict(passed=False,hardware=False,common_core='modeled; separate core regression required',
        inputs={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in files},commands=[])
    with tempfile.TemporaryDirectory(prefix='uboot-dma-native-') as temp:
        temp=Path(temp)
        for name in ['dm.h','spi.h','asm/io.h','asm/csr.h','malloc.h','mapmem.h','time.h',
                     'linux/ioport.h','linux/compiler.h','linux/errno.h','linux/string.h']:
            p=temp/name;p.parent.mkdir(parents=True,exist_ok=True)
            p.write_text('#include <asm-generic/errno.h>\n' if name=='linux/errno.h' else '#include "spi_uboot_dma_shim.h"\n')
        flags=['gcc','-std=gnu11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
               '-fsanitize=undefined','-fno-sanitize-recover=all','-DCONFIG_PRODOCK_SPI_DMA',
               '-DCONFIG_RISCV_MMODE','-DCONFIG_TARGET_PRODOCK_CONSOLE',
               '-I'+str(temp),'-I'+str(HERE),'-I'+str(headers),'-I'+str(driver.parent)]
        sources=[driver,backend,HERE/'spi_uboot_dma_model.c']
        def execute(argv):
            r=subprocess.run([str(a) for a in argv],capture_output=True,text=True,timeout=30)
            report['commands'].append(dict(argv=[str(a) for a in argv],returncode=r.returncode,stdout=r.stdout,stderr=r.stderr))
            return r
        objects=[]
        for i,source in enumerate(sources):
            obj=temp/f'{i}.o'
            if execute(flags+['-c',source,'-o',obj]).returncode:return report
            objects.append(obj)
        binary=temp/'test'
        if execute(flags+objects+['-o',binary]).returncode:return report
        result=execute([binary])
        if result.returncode or 'UBOOT DMA PASS' not in result.stdout:return report
        report['native_stdout']=result.stdout
        # Remove real cache command in a temporary source: behavior must fail.
        mutant=temp/'mutant.c';text=backend.read_text()
        marker='csr_write(CACHE_COMMAND, 6);'
        if marker not in text:raise ValueError('Mutation anchor changed; review test')
        mutant.write_text(text.replace(marker,'; /* test mutation */'))
        obj=temp/'mutant.o'
        if execute(flags+['-c',mutant,'-o',obj]).returncode:return report
        if execute(flags+[objects[0],obj,objects[2],'-o',binary]).returncode:return report
        result=execute([binary])
        report['mutation_rejected']=result.returncode!=0 and 'FAIL:' in result.stderr
        report['passed']=report['mutation_rejected']
    return report


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--driver',type=Path,default=ROOT/'linux/uboot/overlay/drivers/spi/prodock_spi.c')
    ap.add_argument('--backend',type=Path,default=ROOT/'linux/uboot/overlay/drivers/spi/prodock_spi_dma.c')
    ap.add_argument('--headers',type=Path,default=ROOT/'linux/drivers')
    ap.add_argument('--out',type=Path)
    args=ap.parse_args();report=run(args.driver.resolve(),args.backend.resolve(),args.headers.resolve())
    if args.out:args.out.parent.mkdir(parents=True,exist_ok=True);args.out.write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(report,indent=2));return 0 if report['passed'] else 1


if __name__=='__main__':raise SystemExit(main())
