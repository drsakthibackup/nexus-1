// SPDX-License-Identifier: GPL-3.0-only
// Host checks of the exact module built by hbmod. No audio device or file output.
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "guru600.c"

static void rect(int32_t x,int32_t y,int32_t w,int32_t h,uint16_t c) {
    (void)c;
    assert(y>=HB_TOP && h>0 && x>=0 && w>=0 && x+w<=240 && y+h<=240);
}
static void label(int32_t x,int32_t y,int32_t w,uint32_t big,const char *s,uint16_t c,uint32_t center) {
    (void)c; (void)big; (void)center;
    assert(s && strlen(s)<40 && y>=HB_TOP && x>=0 && x+w<=240);
}
static int tick(unsigned n) {
    int32_t buf[2*67+1]={0};
    buf[2*n]=12345;
    hb_module.render(buf,n);
    assert(buf[2*n]==12345);
    int active=0;
    for (unsigned i=0;i<2*n;i+=2) {
        assert(buf[i]==buf[i+1] && buf[i]>=-32767 && buf[i]<=32767);
        active|=buf[i]!=0;
    }
    return active;
}
int main(void) {
    hb_host_t h={.abi=1,.fill=rect,.text=label};
    assert(hb_module.init(&h)!=0);
    h.abi=HB_ABI;
    assert(hb_module.init(&h)==0 && !strcmp(hb_module.name,"GURU-600"));
    assert(!tick(32));
    unsigned responsive=0;
    for (unsigned i=0;i<P600_NFIX;++i) {
        hb_module.cc(0,0,i/128);
        hb_module.midi(0xc0,i%128,0);
        assert(patch==i);
        hb_module.note(0,60,110);
        int signal=0;
        for (unsigned b=0;b<64;b++) signal|=tick(32);
        if (!signal) {
            for (unsigned b=0;b<4096 && !signal;b++) signal|=tick(32);
            printf("Extended check %s response %d\n", P600_PRESETS[i].name,signal);
        }
        responsive+=signal;
        hb_module.note(0,60,0);
        tick(67);
        assert(!trk->v[0].gate);
        hb_module.draw(0);
    }
    assert(responsive==P600_NFIX);
    hb_module.ui(HB_EV_ENC|HB_ENC_PRESETS,1);
    assert(!patch);
    for (unsigned i=0;i<NELEM(pages);i++) {
        for (unsigned j=0;j<4;j++) {
            hb_module.ui(HB_EV_ENC|(HB_ENC_KNOB1+j),127);
            hb_module.draw(1); tick(1);
            hb_module.ui(HB_EV_ENC|(HB_ENC_KNOB1+j),-127);
        }
        hb_module.ui(HB_EV_ENC|HB_ENC_SELECT,1);
        hb_module.draw(0); tick(32);
    }
    assert(!page);
    hb_module.ui(HB_EV_ENC|HB_ENC_PRESETS,1);
    hb_module.midi(0x90,64,127);
    hb_module.cc(0,64,127);
    hb_module.midi(0x80,64,0); tick(64);
    assert(trk->v[0].gate);
    hb_module.cc(0,64,0); tick(32); assert(!trk->v[0].gate);
    for (int i=0;i<100;i++) hb_module.note(0,59,112);
    assert(!tick(32));
    hb_module.release();
    assert(!tick(32));
    printf("%u programs, %u responded, %u pages, release OK\n",P600_NFIX,responsive,(unsigned)NELEM(pages));
}
