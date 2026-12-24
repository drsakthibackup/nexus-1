// SPDX-License-Identifier: GPL-3.0-only
// GURU-600 for NEXUS OS. P600 voice and factory bank by Marc Massé,
// Felucca-Engines by Leo Kuroshita. See tools/prepare_guru.py.
#include "hb_module.h"
#define NPART 1u
#define NVOICE 4u
#include "../fmini/fmini/felucca_engine.h"
#include "../fmini/fmini/fmini_tables.h"
#include "../fmini/fmini/dsp.c"

enum {
    P_E0,P_E1,P_E2,P_E3,P_E4,P_E5,P_E6,P_E7, P_ATK,P_DEC,P_SUS,P_REL,
    P_FM1_ATK,P_FM1_DEC,P_FM1_SUS,P_FM1_REL,P_FM1_LEVEL,
    P_FM2_ATK,P_FM2_DEC,P_FM2_SUS,P_FM2_REL,P_FM2_LEVEL,
    P_FM3_ATK,P_FM3_DEC,P_FM3_SUS,P_FM3_REL,P_FM3_LEVEL,
    P_FM4_ATK,P_FM4_DEC,P_FM4_SUS,P_FM4_REL,P_FM4_LEVEL,
    P_ED_FX,P_FTYPE,P_LN0,P_LN1,P_LRATE,P_LWAVE,P_LD_PIT,P_LD_FLT,
    P_LD_AMP,P_LD_SHP,P_M3AMT,P_M4AMT,P_GLIDE,P_VOICE,P_DETUNE,P_ED_FLT,P_COUNT
};
enum { V_UNISON = 1 };
typedef struct track { int16_t p[P_COUNT]; voice_t v[NVOICE]; } track_t;
static track_t trk[NPART];
#define ENG_MEM_FITS(name, bytes) _Static_assert((bytes) <= 256, name)
static uint32_t part_memory[64];
#define ENG_MEM(i) (&part_memory[(i)*64u])
#include "p600_voice.inc"
_Static_assert(NELEM(P600_PRESETS) == P600_NFIX, "preset bank");

static const hb_host_t *host;
static const struct {
    const char *title, *labels[4];
    uint8_t param[4], maximum[4];
} pages[] = {
    {"FILTER", {"Cutoff","Resonance","Mix","Envelope"}, {P_E4,P_E5,P_E6,P_E7}, {127,127,127,127}},
    {"OSCILLATORS", {"A wave","A tune","B wave","B tune"}, {P_E0,P_E1,P_E2,P_E3}, {7,48,7,48}},
    {"AMPLIFIER", {"Attack","Decay","Sustain","Release"}, {P_ATK,P_DEC,P_SUS,P_REL}, {127,127,127,127}},
    {"FILTER ENV", {"Attack","Decay","Sustain","Release"}, {P6_FATK,P6_FDEC,P6_FSUS,P6_FREL}, {127,127,127,127}},
    {"PULSE / SYNC", {"A width","B width","B fine","Sync"}, {P6_APW,P6_BPW,P6_BFIN,P6_SYNC}, {127,127,127,1}},
    {"POLY MOD", {"Env","Osc B","Route","Route 2"}, {P6_PMENV,P6_PMB,P6_PMDST,P6_PMD2}, {127,127,7,7}},
    {"LFO B", {"Rate","Depth","Target","Vintage"}, {P6_L2RATE,P6_L2AMT,P6_L2DST,P6_VINT}, {127,127,5,127}},
    {"EXTRA", {"High pass","Sub","Noise","12 dB"}, {P6_HPF,P6_SUB,P6_NOIS,P6_SLOPE}, {127,127,127,1}},
    {"SHAPE", {"A shape","B shape","Tracking","Glide"}, {P6_ASHP,P6_BSHP,P6_KBD,P_GLIDE}, {127,127,2,127}}
};
static uint32_t page, patch, dirty, age, phase_a, midi_bank;
static int32_t bend, wheel;
static int16_t panel[P_COUNT];
static uint8_t sustain, held[NVOICE];

// Main-loop producer, interrupt consumer. Only the interrupt mutates voices.
// On overflow discard queued notes and silence voices, so key-ups cannot stick.
enum { KEY, CONTROL, PROGRAM, BEND, CHANGE };
typedef struct { uint8_t kind, a, b; } event_t;
static event_t events[64];
static volatile uint32_t head, tail, overflow;
#define BARRIER() __asm__ volatile("" ::: "memory")
static void send_event(uint8_t k, uint8_t a, uint8_t b) {
    uint32_t next = (head + 1) & 63u;
    if (next == tail) { overflow = 1; return; }
    events[head] = (event_t){k,a,b};
    BARRIER();
    head = next;
}
static void factory(int16_t *p, unsigned i) {
    const preset_t *f = &P600_PRESETS[i];
    for (unsigned j=0;j<P_COUNT;j++) p[j]=0;
    for (unsigned j=0;j<8;j++) p[P_E0+j]=f->e[j];
    for (unsigned j=0;j<4;j++) p[P_ATK+j]=f->env[j];
    factory_ext(p,i);
}
static void choose(int32_t index) {
    patch = (index + P600_NFIX) % P600_NFIX;
    factory(panel,patch);
    send_event(PROGRAM,patch,0);
    dirty=1;
}
static void change(unsigned p, int value) {
    panel[p]=value;
    send_event(CHANGE,p,value);
    dirty=1;
}
static void note(uint32_t ch, uint32_t key, uint32_t vel) {
    (void)ch;
    if (key<128 && vel<128) send_event(KEY,key,vel);
}
static void cc(uint32_t ch, uint32_t n, uint32_t val) {
    (void)ch;
    if (n>=128 || val>=128) return;
    if (n==0) midi_bank=val & 1u;
    else if (n==74 || n==71) change(n==74 ? P_E4 : P_E5,val);
    else send_event(CONTROL,n,val);
}
static void midi(uint32_t st,uint32_t a,uint32_t b) {
    if (a>=128 || b>=128) return;
    switch (st&240) {
    case 0x80: note(st&15,a,0); break;
    case 0x90: note(st&15,a,b); break;
    case 0xb0: cc(st&15,a,b); break;
    case 0xc0: if (midi_bank*128+a<P600_NFIX) choose(midi_bank*128+a); break;
    case 0xe0: send_event(BEND,a,b); break;
    }
}
static void clear_voices(void) {
    for (unsigned i=0;i<NVOICE;i++) {
        trk->v[i]=(voice_t){0};
        held[i]=0;
    }
    for (unsigned i=0;i<NELEM(part_memory);i++) part_memory[i]=0;
    phase_a=0;
}
static void keypress(uint32_t k,uint32_t vel) {
    unsigned pick=0;
    uint32_t best=0xffffffffu;
    for (unsigned i=0;i<NVOICE;i++) {
        voice_t *v=&trk->v[i];
        if (!vel) {
            if (v->note==k) { held[i]=0; if (!sustain) v->gate=0; }
            continue;
        }
        uint32_t rank= v->active && v->note==k ? 0 : !v->active ? 1 :
            !v->gate ? 2u+(unsigned)(v->env>>8) : 0x100000u+(v->age&0xffffffu);
        if (rank<best) { best=rank; pick=i; }
    }
    if (!vel) return;
    int stack=trk->p[P_VOICE]==V_UNISON;
    for (unsigned i=0;i<NVOICE;i++) {
        if (!stack && i!=pick) continue;
        voice_t *v=&trk->v[i];
        if (!v->active) *v=(voice_t){0};
        v->note=k; v->vel=vel; v->age=++age;
        held[i]=v->gate=v->active=v->stage=1;
        v->pitch16=(int32_t)k*16;
        if (!trk->p[P_GLIDE] || !v->pitch_cur) v->pitch_cur=v->pitch16;
        v->fine=stack ? ((int32_t)i*2-3)*trk->p[P_DETUNE]/2 : 0;
        p600_note_on(trk,v);
    }
}
static void drain(void) {
    if (overflow) {
        tail=head; clear_voices(); sustain=0;
        for (unsigned i=0;i<P_COUNT;i++) trk->p[i]=panel[i];
        overflow=0;
    }
    while (tail!=head) {
        BARRIER();
        event_t e=events[tail];
        tail=(tail+1)&63u;
        switch (e.kind) {
        case KEY: keypress(e.a,e.b); break;
        case PROGRAM: clear_voices(); factory(trk->p,e.a); break;
        case CHANGE: trk->p[e.a]=e.b; break;
        case BEND: bend=((int32_t)e.a+128*(int32_t)e.b-8192)/256; break;
        case CONTROL:
            if (e.a==1) wheel=e.b;
            if (e.a==120) clear_voices();
            if (e.a==64 || e.a==123 || e.a==121) {
                sustain=e.a==64 && e.b>=64;
                if (e.a==121) bend=wheel=0;
                for (unsigned j=0;j<NVOICE;j++) {
                    if (e.a==123) held[j]=0;
                    if (!held[j] && !sustain) trk->v[j].gate=0;
                }
            }
            break;
        }
    }
}
static int32_t env_tick(voice_t *v,const int16_t *p) {
    int32_t e=v->env;
    if (!v->gate) v->stage=3;
    if (v->stage==1) {
        e+=(int32_t)ENV_LIN[p[P_ATK]&127];
        if (e>=(1<<24)) { v->stage=2; e=1<<24; }
    } else if (v->stage==2) {
        e+=mulq16((p[P_SUS]<<17)-e,ENV_EXP[p[P_DEC]&127]);
    } else {
        e-=mulq16(e,ENV_EXP[p[P_REL]&127]);
        if (e<4096) { e=0; v->active=v->stage=0; }
    }
    v->env=e;
    return ((e>>9)*(int32_t)v->vel)>>7;
}
static void render(int32_t *out,uint32_t n) {
    drain();
    const int16_t *p=trk->p;
    while (n) {
        unsigned len=n<CTL?n:CTL;
        int32_t block[CTL]={0};
        p600_block(trk);
        phase_a+=LFO_INC[p[P_LRATE]&127];
        int32_t lfo=osc_sine(phase_a);
        if (p[P_LWAVE]==1) lfo=osc_tri(phase_a);
        if (p[P_LWAVE]==2) lfo=(int32_t)(phase_a>>16)-32768;
        if (p[P_LWAVE]==3) lfo=phase_a>>31 ? -32767 : 32767;
        int amount=clamp(p[P_M4AMT],0,127);
        lfo=(lfo*(127-amount+wheel*amount/127))>>7;
        for (unsigned i=0;i<NVOICE;i++) {
            voice_t *v=&trk->v[i];
            if (!v->active) continue;
            int step=p[P_GLIDE] ? 1+(127-p[P_GLIDE])/10 : 2048;
            v->pitch_cur+=clamp(v->pitch16-v->pitch_cur,-step,step);
            vmod_t mod={0};
            mod.pitch16=v->pitch_cur+bend+((lfo*p[P_LD_PIT])>>14);
            mod.fine=v->fine;
            mod.amp0=v->env_out;
            int32_t level=env_tick(v,p);
            mod.amp1=v->env_out=clamp(level+mulq15(level,(lfo*p[P_LD_AMP])>>7),0,32767);
            mod.cutoff=((lfo*p[P_LD_FLT])>>7)+(v->vel-64)*p[P_M3AMT];
            mod.shape=(lfo*p[P_LD_SHP])>>7;
            p600_render(trk,v,block,len,&mod);
        }
        for (unsigned i=0;i<len;i++) {
            int32_t s=clamp(soft_knee(block[i]>>2,20000),-32767,32767);
            *out+++=s; *out+++=s;
        }
        n-=len;
    }
}
static int inverted(unsigned p) {
    return p==P6_ASHP || p==P6_BSHP || p==P6_SUB || p==P6_L2AMT;
}
static void ui(uint32_t ev,int32_t arg) {
    uint32_t id=HB_EV_ID(ev);
    if (HB_EV_KIND(ev)==HB_EV_BTN_DOWN) {
        if (id==HB_BTN_ENV) page=2;
        if (id==HB_BTN_EDIT) page=1;
        if (id==HB_BTN_LFO) page=6;
        if (id==HB_BTN_SEL) page=0;
        dirty=1;
    }
    if (HB_EV_KIND(ev)!=HB_EV_ENC) return;
    int32_t delta=clamp(arg,-127,127);
    if (id==HB_ENC_PRESETS) choose((int32_t)patch+delta);
    if (id==HB_ENC_SELECT || id==HB_ENC_ALGORITHM) {
        int32_t count=(int32_t)NELEM(pages);
        page=((int32_t)page+delta%count+count)%count;
    }
    if (id>=HB_ENC_KNOB1 && id<=HB_ENC_KNOB4) {
        unsigned k=id-HB_ENC_KNOB1,p=pages[page].param[k];
        change(p,clamp(panel[p]+(inverted(p)?-delta:delta),0,pages[page].maximum[k]));
    }
    dirty=1;
}
static void draw(uint32_t full) {
    if (!dirty && !full) return;
    dirty=0;
    uint16_t accent=HB_RGB(60,226,193);
    host->fill(0,HB_TOP,240,240-HB_TOP,0);
    host->text(0,32,240,0,P600_PRESETS[patch].name,0xffff,1);
    host->text(0,62,240,0,pages[page].title,accent,1);
    for (unsigned i=0;i<4;i++) {
        unsigned p=pages[page].param[i];
        int val=inverted(p)?127-panel[p]:panel[p];
        char num[4]={(char)('0'+val/100),(char)('0'+val/10%10),(char)('0'+val%10),0};
        const char *label=(p==P_E0 || p==P_E2)?N_P6_WAVE[val&7]:
            p==P6_PMDST?N_P6_PMDST[val&7]:p==P6_KBD?N_P6_KBD[clamp(val,0,2)]:num;
        int y=93+31*(int)i;
        host->text(10,y,122,0,pages[page].labels[i],0xffff,0);
        host->text(135,y,100,0,label,accent,1);
        host->fill(10,y+19,220*clamp(val,0,pages[page].maximum[i])/pages[page].maximum[i],2,accent);
    }
    host->text(0,219,240,0,"PRESETS   /   SELECT",0x94b2,1);
}
static void release(void) {
    head=tail=overflow=age=page=patch=midi_bank=sustain=0;
    bend=wheel=0; clear_voices();
}
static int init(const hb_host_t *h) {
    if (!h || h->abi!=HB_ABI) return 1;
    host=h;
    release();
    p6_tables();
    choose(0);
    return 0;
}
HB_DESC = {.abi=HB_ABI,.name="GURU-600",.init=init,.release=release,.note=note,
           .cc=cc,.render=render,.ui=ui,.draw=draw,.midi=midi};
