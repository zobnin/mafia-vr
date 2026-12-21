// Mock the Game 1.2 driver and LS3D skin cache without game assets.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "win32hle.h"
#include "../native/grip.h"

static uint8_t guest[0x6000], original[sizeof guest];
ptrdiff_t g_mem_base;
uint32_t g_ecx;
enum { PLAYER=0x100, SKIN=0x1000, LIST=0x1400, JOINT=0x2000 };
static unsigned calls;

uint32_t hle_call_guest(uint32_t va, int count, const uint32_t *args) {
    assert(va==0x10056ba0 && !count && !args);
    assert(g_ecx>=JOINT && !(MEM32(g_ecx+0x204)&0x10));
    MEM32(g_ecx+0x204)|=0x10;
    g_ecx=0;
    ++calls;
    return 0;
}

static void joint(int index, const char *name, float x, float y, float z) {
    uint32_t j=JOINT+index*0x400;
    MEM32(LIST+4*(5-index))=j;
    MEM32(j+0x110)=10;
    MEM32(j+0x120)=index%3 ? j-0x400 : SKIN;
    MEM32(j+0x208)=SKIN;
    MEM32(j+0x100)=j+0x300;
    strcpy(hle_ptr(j+0x300),name);
    float m[16]={1,0,0,0, 0,1,0,0, 0,0,1,0, x,y,z,1};
    memcpy(hle_ptr(j+0x1c4),m,sizeof m);
}

// Driver faces +X. SWHEEL is tilted and the grip plane is behind the
// node origin. Use unequal radii so the current steering angle matters.
static const float actor[16]={0,0,-1,0, 0,1,0,0, 1,0,0,0, 31,2,15,1};
static const float rim[16]={.16f,0,0,0, 0,.17f,0,0, 0,0,.17f,0, 0,0,-.25f,1};

static void fixture(int race) {
    memset(guest,0,sizeof guest);
    MEM32(PLAYER+0xab4)=SKIN;
    MEM32(PLAYER+0x70)=0x200|(race ? 0xfa : 0xf9);
    MEM32(PLAYER+0x5e4)=1;
    MEM32(SKIN+0x110)=1;
    MEM32(SKIN+0xac)=0x21;
    MEM32(SKIN+0x1d4)=0x524d4d53;
    MEM32(SKIN+0x21c)=6;
    MEM32(SKIN+0x220)=LIST;
    memcpy(hle_ptr(SKIN+0x10),actor,sizeof actor);
    MEMF(SKIN+0x10+13*4)+=race ? .63f : .9f;
    joint(0,"Tommy.l_arm",-.17f,.46f,-.05f);
    joint(1,"Tommy.l_elbow",-.21f,.24f,.14f);
    joint(2,"Tommy.l_hand",-.10f,.41f,.42f);
    joint(3,"r_arm",.17f,.46f,-.05f);
    joint(4,"r_elbow",.21f,.24f,.14f);
    joint(5,"r_hand",.10f,.41f,.42f);
    g_ecx=PLAYER;
    calls=0;
}

static void steering(int race) {
    fixture(race);
    float z=race ? .37f : .49f, y=race ? .99f : 1.34f;
    for (int step=-10; step<=10; ++step) {
        float c=cosf(step*.157f), s=sinf(step*.157f);
        float wheel[16]={.28f*s,.96f*s,-c,0, .28f*c,.96f*c,s,0, .96f,-.28f,0,0,
                         31+z+.24f,2+y-.07f,15.02f,1};
        DriverGrip grip={0};
        memcpy(original,guest,sizeof guest);
        driver_grip(&grip,PLAYER,actor,wheel,rim);
        assert(grip.skin==SKIN && calls==6 && g_ecx==PLAYER);
        assert(MEM32(SKIN+0x224)==(unsigned)(step+10)*2+1);
        for (int i=0; i<2; ++i) {
            float *hand=hle_ptr(grip.joint[i][2]+0x1c4);
            float dx=hand[12]+(i ? .070f : -.070f)+.02f;
            float dy=hand[13]-.020f+(race ? .63f : .9f)-y;
            float dz=hand[14]+.012f-z;
            float up=.96f*dy+.28f*dz;
            assert(fabsf(.96f*dz-.28f*dy)<1e-5f);
            assert(fabsf(hypotf((c*dx+s*up)/.16f,(c*up-s*dx)/.17f)-1)<1e-4f);
            assert((i ? dx : -dx)>.1f);
            assert(!memcmp(hand,grip.saved[i][2],12*sizeof(float)));
            assert(!memcmp(hle_ptr(grip.joint[i][0]+0x1c4+48),grip.saved[i][0]+12,12));
            assert(memcmp(hle_ptr(grip.joint[i][1]+0x1c4),grip.saved[i][1],64));
        }
        restore_grip(&grip);
        // Only cache validity and the vertex version may persist.
        for (int j=0; j<6; ++j) original[JOINT+0x400*j+0x204]=0x10;
        original[SKIN+0x224]+=2;
        assert(!memcmp(original,guest,sizeof guest));
    }
}

static void unchanged(uint32_t field, uint32_t value) {
    fixture(0);
    MEM32(field)=value;
    memcpy(original,guest,sizeof guest);
    DriverGrip grip={0};
    float wheel[16];
    memcpy(wheel,actor,sizeof wheel);
    wheel[13]+=1.24f;
    wheel[12]+=.73f;
    driver_grip(&grip,PLAYER,actor,wheel,rim);
    restore_grip(&grip);
    assert(!grip.skin && !calls && !memcmp(original,guest,sizeof guest));
}

int main(void) {
    g_mem_base=(ptrdiff_t)guest;
    steering(0);
    steering(1);
    unchanged(PLAYER+0xac,1);      // passenger
    unchanged(PLAYER+0x5e4,2);     // firing from the car
    unchanged(PLAYER+0x70,0x10f);  // climbing in
    unchanged(SKIN+0x220,0);
    unchanged(SKIN+0x1d4,0);
    unchanged(JOINT+0x800+0x120,SKIN); // unexpected skeleton
    puts("Cockpit grip checks passed");
}
