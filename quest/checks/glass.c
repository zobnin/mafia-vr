#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "win32hle.h"

static unsigned char guest[0x638000];
ptrdiff_t g_mem_base;
uint32_t g_eax, g_ebx, g_ebp, g_esp;
enum { MISSION=0x1000, NAME=0x1100, GAME=0x2000, GLASS=GAME+0x208, LIST=0x3000,
       FRAME=0x4000, LOWER=0x5000, UPPER=0x6000, OTHER=0x7000,
       STACK=0x8000, FROM=0x8100, DIR=0x8120, HIT=0x8140, NORMAL=HIT+12 };
static int contact;

void __wrap_recomp_game_005D5910(void);
void __real_recomp_game_005D5910(void) {
    assert(A32(0)==FROM && A32(1)==DIR && A32(2)==HIT && A32(3)==NORMAL);
    if (contact) MEMF(HIT+4)=-5.787f;
    RET(contact,6);
}

static float probe(float x, float y, float z, float fallback) {
    g_esp=STACK;
    MEM32(STACK+4)=FROM;
    MEM32(STACK+8)=DIR;
    MEM32(STACK+12)=HIT;
    MEM32(STACK+16)=NORMAL;
    MEM32(STACK+20)=0xffff;
    MEMF(FROM)=MEMF(HIT)=x;
    MEMF(FROM+4)=y;
    MEMF(HIT+4)=fallback;
    MEMF(FROM+8)=MEMF(HIT+8)=z;
    MEMF(NORMAL+4)=1;
    __wrap_recomp_game_005D5910();
    assert(g_esp==STACK+28 && g_eax==(uint32_t)contact && MEMF(NORMAL+4)==1);
    return MEMF(HIT+4);
}

static void pane(uint32_t p, const char *name, float bottom, float top, float z) {
    MEM32(p+0x100)=p+0x200;
    strcpy(hle_ptr(p+0x200),name);
    MEM32(p+0x110)=1;
    MEM32(p+0x120)=FRAME;
    MEMF(p+0x40)=MEMF(p+0x184)=MEMF(p+0x190)=110.5882f;
    MEMF(p+0x48)=z;
    MEMF(p+0x188)=bottom;
    MEMF(p+0x194)=top;
    MEMF(p+0x18c)=z-.4411f;
    MEMF(p+0x198)=z+.4411f;
    MEMF(p+0x1a8)=.6515f;
}

int main(void) {
    g_mem_base=(ptrdiff_t)guest;
    MEM32(0x63788c)=MISSION;
    MEM32(MISSION+0x24)=GAME;
    MEM32(MISSION+0x68)=NAME;
    strcpy(hle_ptr(NAME),"mise11-vila");
    MEM32(GLASS+4)=LIST;
    MEM32(GLASS+8)=LIST+4;
    MEM32(LIST)=LOWER;
    MEM32(FRAME+0x124)=UPPER;
    MEM32(UPPER+0x12c)=LOWER;
    MEM32(LOWER+0x12c)=OTHER;
    const float x=110.5882f, z=155.571f, y=-5.169f;
    pane(LOWER,"sklov31",-5.6484f,-4.6896f,z);
    pane(UPPER,"sklov32",-4.6510f,-3.7049f,z);
    pane(OTHER,"sklov34",-7.f,-6.f,z+2.45f);

    // A miss seeds Y 10 km above the glass, then 10 km below each shard.
    MEMF(DIR+4)=-500;
    g_ebp=GLASS;
    float floor=probe(x,y,z,y+10000);
    assert(fabsf(floor+.05f-(-5.6854f))<.001f);
    MEM32(LIST)=UPPER;
    assert(probe(x,-4.178f,z,9995.822f)==floor);
    g_ebp=0;
    g_ebx=GLASS;
    assert(probe(x,-5.56f,z,-10005.56f)==floor);
    assert(probe(x,-5.56f,z+.62f,-10005.56f)==floor);
    assert(fabsf(MEMF(HIT+8)-(z+.4911f))<.001f);
    assert(probe(x,y,z+2.f,y+10000)==y+10000);
    assert(probe(x,-8,z,-10008)==-10008);

    contact=1;
    assert(probe(x,y,z,y+10000)==-5.787f);
    contact=0;
    assert(probe(x,y,z,0)==0);
    MEMF(DIR+4)=-1;
    assert(probe(x,y,z,y+10000)==y+10000);
    MEMF(DIR+4)=-500;
    g_ebx=0;
    assert(probe(x,y,z,y+10000)==y+10000);
    g_ebx=GLASS;
    strcpy(hle_ptr(NAME),"mise11-mesto");
    assert(probe(x,y,z,y+10000)==y+10000);
    puts("Villa glass landing checks passed");
}
