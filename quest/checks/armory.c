#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "win32hle.h"

// Only the fields read by the Game 1.2 AI wrapper are populated.
static unsigned char guest[0x648000];
ptrdiff_t g_mem_base;
uint32_t g_ecx, g_esp;
enum { ACTOR=0x1000, FRAME=0x3000, NAME=0x4000, MISSION=0x647ba0 };
static int ticks;

void __wrap_recomp_game_00508150(void);
void __real_recomp_game_00508150(void) {
    assert(g_ecx==ACTOR && g_esp==0x5000);
    ++ticks;
}

static float tick(float x, float z, unsigned ms) {
    MEMF(ACTOR+0x24)=x;
    MEMF(ACTOR+0x28)=-1.95708f;
    MEMF(ACTOR+0x2c)=z;
    MEM32(g_esp+4)=ms;
    int before=ticks;
    __wrap_recomp_game_00508150();
    assert(ticks==before+1 && MEM32(g_esp+4)==ms);
    assert(MEMF(ACTOR+0x28)==-1.95708f && MEMF(ACTOR+0x2c)==z);
    return MEMF(ACTOR+0x24);
}

int main(void) {
    g_mem_base=(ptrdiff_t)guest;
    g_ecx=ACTOR;
    g_esp=0x5000;
    MEM32(ACTOR+0x68)=FRAME;
    MEM32(FRAME+0x100)=NAME;
    strcpy(hle_ptr(NAME),"Hoolig");
    strcpy(hle_ptr(MISSION),"mise10-saliery");
    MEM32(ACTOR+0xab8)=94;
    MEM32(ACTOR+0xabc)=93;

    // Captured stall and an ordinary approach from the gun rack.
    float wall=-1752.80737f, z=19.18501f, x=wall;
    assert(tick(-1750.9504f,19.1797f,14)==-1750.9504f);
    assert(tick(-1751.0085f,19.1071f,14)==-1751.0085f);
    assert(tick(wall,z,0)==wall);
    float step=tick(wall,z,500)-wall;
    assert(step>.049f && step<.051f);
    for (int i=0;i<72;i++) {
        float next=tick(x,z,14);
        assert(next>=x && next-x<.029f);
        x=next;
    }
    assert(x>=-1751.042f && x<=-1750.986f);
    assert(MEM32(ACTOR+0xab8)==94 && MEM32(ACTOR+0xabc)==93);

    assert(tick(wall,20.1156f,14)==wall);
    MEM32(ACTOR+0xab8)=73; // pistol
    MEM32(ACTOR+0xabc)=72;
    assert(tick(wall,z,14)==wall);
    MEM32(ACTOR+0xab8)=94;
    assert(tick(wall,z,14)==wall);
    MEM32(ACTOR+0xabc)=93;
    strcpy(hle_ptr(NAME),"Tommy");
    assert(tick(wall,z,14)==wall);
    strcpy(hle_ptr(NAME),"Hoolig");
    strcpy(hle_ptr(MISSION),"mise10-mesto");
    assert(tick(wall,z,14)==wall);
    puts("Vincenzo's counter approach checks passed");
}
