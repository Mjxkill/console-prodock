#!/usr/bin/env python3
"""Exhaust all glyph/colour combinations and verify layout/memory boundaries."""
from pathlib import Path
import subprocess
import tempfile
ROOT=Path(__file__).resolve().parents[2]
source=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "prodock-text-model.h"
#include "prodock-validate.h"

/* The Neo's lower 1280x360 surface is read as contiguous palette indices.
 * The last visible row consumes only half of the 23rd glyph row. */
static void check_banner(void) {
    struct pd_text_plan plan;
    uint32_t back[8], front[8], legacy[8];
    pd_text_plan_for(&plan, 1, 0, 8, 7);
    for (unsigned bank = 0; bank < 2; ++bank) {
        unsigned begin = PD_TEXT_BASE + PD_MAP_OFFSET + bank * plan.bank_bytes;
        pd_text_layer_planned(back, &plan, bank, 2, 0, 0, 360, 1280, 360);
        pd_text_layer_planned(front, &plan, bank, 3, 0, 0, 360, 1280, 360);
        assert(back[6] == 1 && back[5] == 1280 && back[1] == (360U << 16 | 1280));
        assert(front[6] == 7 && front[0] >= begin);
        assert(front[0] + 45 * 256 * sizeof(uint16_t) <= back[0]);
        assert(back[0] + 360 * back[5] <= begin + plan.bank_bytes);
        assert(begin + plan.bank_bytes <= PD_TEXT_BASE + 0x200000);
    }
    uint16_t cells[23] = {0}, glyphs[46];
    cells[22] = 0x3f41;
    glyphs[45] = 0xabba;
    pd_text_map_sized(NULL, glyphs, cells, 1, 23, -1, 1, 1, 45);
    assert(glyphs[44] == 15 * 512 + 'A' * 2 && glyphs[45] == 0xabba);
    assert(pd_text_fill(cells[22]) == 0xf3f3f3f3U);
    pd_text_plan_for(&plan, 0, 0, 7, 6);
    for (unsigned bank = 0; bank < 2; ++bank) for (unsigned plane = 0; plane < 4; ++plane) {
        pd_text_layer_planned(front, &plan, bank, plane, 1, 0, 240, 800, 240);
        pd_text_layer_sized(legacy, bank, plane, 1, 0, 240, 800, 240, 7, 6);
        for (unsigned word = 0; word < 8; ++word) assert(front[word] == legacy[word]);
    }
}

int main(void) {
    check_banner();
    uint8_t font[4096];
    uint8_t *atlas=malloc(PD_ATLAS_BYTES);
    uint16_t cells[3000],*b=malloc(PD_MAP_BYTES),*f=malloc(PD_MAP_BYTES);
    for(unsigned i=0;i<4096;++i)font[i]=(i*73+(i>>4)*11)^0x95;
    pd_text_atlas(atlas,font);
    unsigned pixels=0;
    for(unsigned ch=1;ch<256;++ch)for(unsigned fg=0;fg<16;++fg)for(unsigned bg=0;bg<16;++bg) {
        cells[0]=ch|(fg<<8)|(bg<<12);
        pd_text_map(b,f,cells,1,1,-1);
        for(unsigned y=0;y<16;++y)for(unsigned x=0;x<8;++x) {
            unsigned off=(y%8)*8+x;
            unsigned front=atlas[f[(y/8)*128]*64+off];
            unsigned actual=front?front:atlas[b[(y/8)*128]*64+off];
            unsigned expected=240+((font[ch*16+y]&(128>>x))?fg:bg);
            assert(actual==expected);++pixels;
        }
    }
    for(unsigned i=0;i<3000;++i)cells[i]=0x1720;
    pd_text_map(b,f,cells,100,30,2999);
    assert(b[59*128+99]==7*512+1);
    assert(f[59*128+99]==1*512+32*2+1);
    assert(f[60*128]==32*2);assert(f[63*128+127]==32*2);
    pd_text_map(b,f,cells,50,15,-1);
    assert(f[29*128+49]==7*512+32*2+1);
    assert(f[29*128+50]==32*2);assert(f[30*128]==32*2);
    /* Differential pair encoder against the independently built full map,
     * both terminal sizes, changing cursor, null glyphs and all colours. */
    for(unsigned trial=0;trial<32;++trial) {
        unsigned width=trial%2?100:50,height=trial%2?30:15;
        int cursor=(trial*97)%3000;
        for(unsigned i=0;i<3000;++i)cells[i]=(i*137+trial*7919)&65535;
        pd_text_map(b,f,cells,width,height,cursor);
        for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;x+=2) {
            unsigned index=y*100+x;
            uint16_t a=pd_text_cell(cells[index],(int)index==cursor);
            uint16_t z=pd_text_cell(cells[index+1],(int)(index+1)==cursor);
            for(unsigned half=0;half<2;++half) {
                unsigned off=(y*2+half)*128+x;
                assert(pd_text_pair(a,z,half,0)==(b[off]|((uint32_t)b[off+1]<<16)));
                assert(pd_text_pair(a,z,half,1)==(f[off]|((uint32_t)f[off+1]<<16)));
            }
        }
    }
    /* Neo: 160x45 characters, 256x128 maps and the final high-address cell. */
    free(b);free(f);b=malloc(65536);f=malloc(65536);
    uint16_t *wide=malloc(160*45*2);
    for(unsigned i=0;i<160*45;++i)wide[i]=0x1f41;
    pd_text_map_sized(b,f,wide,160,45,7199,160,256,128);
    assert(f[89*256+159]==1*512+65*2+1);
    assert(b[89*256+159]==15*512+1);
    assert(f[90*256]==32*2 && f[127*256+255]==32*2);
    pd_text_map_sized(b,f,wide,80,22,-1,160,256,128);
    assert(f[43*256+79]==15*512+65*2+1 && f[43*256+80]==32*2);
    free(wide);
    uint32_t l[8];
    for(unsigned bank=0;bank<2;++bank)for(unsigned plane=0;plane<4;++plane){
        pd_text_layer_sized(l,bank,plane,1,0,360,1280,360,8,7);
        assert(l[0]>=PD_TEXT_BASE+PD_MAP_OFFSET && l[0]+65536<=PD_TEXT_BASE+0x200000);
        assert(l[2]==(360U<<16) && l[3]==(360U<<16|1280));
        assert(l[5]==0x78);
    }
    struct prodock_scene scene={.base=0x800000,.stride=2560,.format=7};
    assert(!prodock_scene_valid_for(&scene,1280,720));
    scene.stride=1280;assert(!prodock_scene_valid_for(&scene,1280,720));
    scene.format=3;assert(prodock_scene_valid_for(&scene,1280,720)==-ERANGE);
    scene.stride=2560;assert(!prodock_scene_valid_for(&scene,1280,720));
    scene.base=PRODOCK_GPU_BASE+PRODOCK_GPU_BYTES-32;
    assert(prodock_scene_valid_for(&scene,1280,720)==-ERANGE);

    for(unsigned bank=0;bank<2;++bank)for(unsigned plane=0;plane<4;++plane)for(unsigned a=0;a<2;++a){
        pd_text_layer(l,bank,plane,a,400,0,400,240);
        assert(l[0]>=PD_TEXT_BASE+PD_MAP_OFFSET);
        assert(l[0]+PD_MAP_BYTES<=PD_TEXT_BASE+0x200000);
        assert(l[1]+PD_ATLAS_BYTES<=PD_TEXT_BASE+PD_MAP_OFFSET);
        assert(l[2]==400 && l[3]==(240U<<16|400));
        assert(l[5]==0x67 && l[6]==(plane%2?7:5));
        assert(!prodock_range(l[0],32));
    }
    uint32_t cmd[8]={22U<<24,PD_TEXT_BASE,0xa00000,(400U<<16)|240,(1600U<<16)|1600};
    assert(prodock_command(cmd)==-ERANGE);
    free(atlas);free(b);free(f);
    printf("PASS: %u independent text pixels, all foreground/background colours, cursor, clipping and DDR boundaries\n",pixels);
}
'''
with tempfile.TemporaryDirectory(prefix='prodock-text-') as tmp:
    p=Path(tmp);(p/'test.c').write_text(source)
    subprocess.run(['cc','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-I',str(ROOT/'linux/drivers'),str(p/'test.c'),'-o',str(p/'test')],check=True)
    subprocess.run([str(p/'test')],check=True)
