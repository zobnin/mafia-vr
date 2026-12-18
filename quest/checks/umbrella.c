#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "win32hle.h"

static unsigned char guest[0x638000];
ptrdiff_t g_mem_base;
uint32_t g_ecx;
enum { PED=0x1000, FRAME=0x2000, MISSION=0x3000, GAME=0x4000, LIST=0x5000, BODY=0x6000 };
static int attach;

void fam_native_drop_umbrella(void);
void recomp_game_00459A50_orig(void) {
    // The real registration clears spin and releases the pedestrian's reference.
    MEM32(BODY+0x68)=attach ? MEM32(PED+0x4c) : FRAME+0x400;
    MEMF(BODY+0x22c)=MEMF(BODY+0x234)=0;
    MEM32(PED+0x4c)=0;
}

int main(void) {
    g_mem_base=(ptrdiff_t)guest;
    g_ecx=PED;
    MEM32(0x63788c)=MISSION;
    MEM32(MISSION+0x24)=GAME;
    MEM32(GAME+0x124)=LIST;
    MEM32(GAME+0x128)=LIST+4;
    MEM32(LIST)=BODY;
    MEM32(BODY)=0x6248f8;
    MEM32(PED+0x4c)=FRAME;
    MEMF(FRAME+0x10)=.6f;
    MEMF(FRAME+0x18)=-.8f;
    MEM32(BODY+0x310)=0x11223344;
    fam_native_drop_umbrella();
    assert(MEMF(BODY+0x22c)==0 && MEMF(BODY+0x26c)==0);

    attach=1;
    MEM32(PED+0x4c)=FRAME;
    fam_native_drop_umbrella();
    assert(MEM32(BODY+0x310)==0x11223344);
    assert(fabsf(MEMF(BODY+0x22c)-1.32f)<.001f && fabsf(MEMF(BODY+0x234)+1.76f)<.001f);
    assert(MEMF(BODY+0x230)==0);
    float points[14][3];
    memcpy(points,hle_ptr(BODY+0x268),sizeof points);
    assert(points[0][0]==0 && points[0][1]<-.4f && points[0][2]==0);
    for (int i=1;i<14;i++) assert(points[i][1]>.29f);
    // The handle and canopy edge can touch a street together at a tilt.
    float slope=(points[1][1]-points[0][1])/points[1][0];
    for (int i=1;i<14;i++)
        assert(points[i][1]-slope*points[i][0]>=points[0][1]-.001f);
    puts("Dropped umbrella contact and release checks passed");
}
