// Run the Quest pose against a synthetic LS3D skeleton. No assets required.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "win32hle.h"
#include "../native/body.h"
#include "../native/costume.h"

static uint8_t guest[0x7000],before[sizeof guest];
ptrdiff_t g_mem_base;
uint32_t g_ecx;
enum { PLAYER=0x100, SKIN=0x1000, LIST=0x1400, BONES=0x2000 };
enum { L_FOOT=6, L_HAND=10, R_FOOT=13, R_HAND=17 };
static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static float actor[16],base[16],eye[16],left[16],right[16];
static BodyMotion motion;
static BodyInput input;
static BodyPose pose;
static unsigned bindings;
static uint32_t joint(int i) { return BONES+0x400*i; }

uint32_t hle_call_guest(uint32_t addr,int count,const uint32_t *args) {
    assert(!count && !args);
    if (addr==0x10054c20) {
        assert(g_ecx==SKIN && !MEM32(SKIN+0x220) && !MEM32(SKIN+0x21c));
        ++bindings;
        if (MEM32(joint(BACK1)+0x110)!=10) {
            g_ecx=0;
            return 0;
        }
        MEM32(SKIN+0x21c)=BODY_JOINTS;
        MEM32(SKIN+0x220)=LIST;
        for (int i=0;i<BODY_JOINTS;++i) MEM32(joint(i)+0x208)=SKIN;
    } else if (addr==0x1001c7d0) {
        assert(g_ecx==SKIN);
        MEM32(SKIN+0xac)|=0x20;
    } else {
        assert(addr==0x10056ba0 && g_ecx>=BONES);
        MEM32(g_ecx+0x204)|=0x10;
    }
    g_ecx=0;
    return 0;
}

static void fixture(void) {
    static const char *names[]={"back1","back2","back3","neck",
        "l_thigh","l_shin","l_foot","l_shoulder","l_arm","l_elbow","l_hand",
        "r_thigh","r_shin","r_foot","r_shoulder","r_arm","r_elbow","r_hand"};
    static const int parent[]={-1,0,1,2,-1,4,5,2,7,8,9,-1,11,12,2,14,15,16};
    memset(guest,0,sizeof guest);
    g_ecx=PLAYER;
    MEM32(PLAYER+0xab4)=SKIN;
    MEM32(SKIN+0x110)=1;
    MEM32(SKIN+0xac)=1;
    MEM32(SKIN+0x1d4)=0x524d4d53;
    MEM32(SKIN+0x21c)=BODY_JOINTS;
    MEM32(SKIN+0x220)=LIST;
    memcpy(hle_ptr(SKIN+0x10),identity,64);
    for (int i=0;i<BODY_JOINTS;++i) {
        uint32_t j=joint(i);
        MEM32(LIST+4*(BODY_JOINTS-1-i))=j;
        MEM32(j+0x100)=j+0x300;
        sprintf(hle_ptr(j+0x300),"Tommy.%s",names[i]);
        MEM32(j+0x110)=10;
        MEM32(j+0x120)=parent[i]<0 ? SKIN : joint(parent[i]);
        MEM32(j+0x208)=SKIN;
        memcpy(hle_ptr(j+0x1c4),identity,64);
        MEMF(j+0x1c4+48)=.03f*i;
    }
    memcpy(actor,identity,64);
    memcpy(eye,identity,64);
    eye[13]=1.68f;
    eye[14]=.12f;
    memcpy(base,eye,64);
    memcpy(right,identity,64);
    right[12]=.08f;
    right[13]=1.42f;
    right[14]=.39f;
    memcpy(left,right,64);
    left[12]=-.24f;
    motion=(BodyMotion){0};
    input=(BodyInput){.actor=actor,.base=base,.eye=eye,.left=left,.right=right,.tick=100};
}

static void draw(int elapsed) {
    pose=(BodyPose){0};
    input.tick+=elapsed;
    pose_body(&pose,&motion,PLAYER,&input);
    assert(pose.skin==SKIN && g_ecx==PLAYER);
    for (int i=0;i<BODY_JOINTS;++i) {
        float *m=hle_ptr(joint(i)+0x1c4);
        for (int j=0;j<16;++j) assert(isfinite(m[j]));
        for (int j=0;j<12;j+=4) {
            float n=m[j]*m[j]+m[j+1]*m[j+1]+m[j+2]*m[j+2];
            assert(fabsf(n-1)<1e-4f);
        }
    }
}

// Old Prison tower. VR can be the first view to draw this skin.
static void first_draw(void) {
    fixture();
    MEM32(SKIN+0x21c)=MEM32(SKIN+0x220)=0;
    for (int i=0;i<BODY_JOINTS;++i) MEM32(joint(i)+0x208)=0;
    MEM32(SKIN+0x124)=joint(BACK1);
    bindings=0;
    pose=(BodyPose){0};
    pose_body(&pose,&motion,PLAYER,&input);
    assert(!pose.skin && !bindings && g_ecx==PLAYER); // Mesh still loading.

    MEM32(SKIN+0x1e0)=0x1800;
    MEM32(SKIN+0x1d8)=0x10000;
    pose_body(&pose,&motion,PLAYER,&input);
    assert(!pose.skin && !bindings && g_ecx==PLAYER);
    MEM32(SKIN+0x1d8)=0;
    // LS3D found no joints yet. Retry when the skeleton becomes available.
    MEM32(joint(BACK1)+0x110)=0;
    pose_body(&pose,&motion,PLAYER,&input);
    assert(!pose.skin && bindings==1 && !motion.skin && g_ecx==PLAYER);
    MEM32(joint(BACK1)+0x110)=10;
    draw(14);
    assert(bindings==2);
    restore_body(&pose);
    draw(14);
    assert(bindings==2); // Keep the engine's table across draws.
    restore_body(&pose);
}

static float world(int i,int axis) {
    float *base=hle_ptr(SKIN+0x10), *m=hle_ptr(joint(i)+0x1c4);
    float result=base[12+axis];
    for (int j=0;j<3;++j) {
        float p=m[12+j];
        if (i==L_HAND || i==R_HAND)
            p+=(i==L_HAND ? -.0645f : .0645f)*m[j]-.017f*m[4+j]+.011f*m[8+j];
        result+=base[j*4+axis]*p;
    }
    return result;
}

static void check_palm(int i,const float target[16]) {
    for (int k=0;k<3;++k) assert(fabsf(world(i,k)-target[12+k])<.0001f);
}

// Roll in place about the controller's aim ray, also with the ray tilted.
static void key_turn(float m[16],float angle,float pitch) {
    float c=cosf(angle),s=sinf(angle),y=cosf(pitch),z=sinf(pitch);
    m[0]=c;  m[1]=s*y; m[2]=s*z;
    m[4]=-s; m[5]=c*y; m[6]=c*z;
    m[8]=0;  m[9]=-z;  m[10]=y;
}

static void wrist_roll(void) {
    for (int mode=0;mode<10;++mode) {
        fixture();
        int supported=mode>=2;
        input.holding=supported;
        input.barrel=mode>=8 ? .1876f : supported ? (mode%2 ? .517f : .819f) : 0;
        left[12]=supported ? .08f : -.20f;
        right[12]=supported ? .08f : .20f;
        left[13]=right[13]=mode==1 ? 1.04f : 1.34f;
        left[14]=supported ? .66f : mode==1 ? .25f : .58f;
        right[14]=supported ? .37f : left[14];
        if (mode>=4) {
            // At half weight the supporting hand used to turn over
            // as either controller rolled.
            BodySupport handle=body_support(BODY_HELD,input.barrel,input.item);
            BodyPoint grip=support_center(handle,input.barrel);
            left[12]=right[12]+grip.x-(handle.full+handle.radius)*.5f;
            left[13]+=grip.y;
            left[14]=right[14]+grip.z;
        }
        BodyPose prev={0};
        for (int k=0;k<=720;++k) {
            float angle=(k<=360 ? k : 720-k)*.017453293f;
            input.fingers[0].grip=input.fingers[1].grip=k>360;
            if (!supported || (mode>=6 && mode!=9)) key_turn(left,-angle,mode==1 ? .7f : 0);
            if (mode<6 || mode==9) key_turn(right,angle,mode==1 ? .7f : 0);
            draw(14);
            for (int i=0;i<2;++i) {
                int h=i ? R_HAND : L_HAND;
                const float *m=i ? right : left;
                if (i || !supported) {
                    check_palm(h,m);
                    for (int j=0;j<3;++j) {
                        assert(fabsf(pose.posed[h][8+j]-m[4+j])<.0001f);
                    }
                    // Turning a key must not turn either side of the
                    // elbow seam. Checking the pivot alone misses a
                    // sleeve that slowly winds up around a fixed joint.
                    if (k) for (int bone=h-2;bone<h;++bone)
                        for (int j=0;j<16;++j)
                            assert(fabsf(pose.posed[bone][j]-prev.posed[bone][j])<.0001f);
                    if (k) for (int j=0;j<16;++j)
                        assert(fabsf(pose.crease[i][j]-prev.crease[i][j])<.0001f);
                    // At most 30 degrees of cloth roll at the wrist.
                    float cosine=0;
                    for (int j=4;j<7;++j) cosine+=pose.cuff[i][j]*pose.posed[h-1][j];
                    assert(cosine>=.866f);
                }
                // A one-degree input must never flip either sleeve, even
                // as the supporting hand rotates with the gun.
                if (k) for (int bone=h-2;bone<=h;++bone) {
                    float trace=0;
                    for (int j=0;j<12;++j) trace+=pose.posed[bone][j]*prev.posed[bone][j];
                    assert(trace>2.992f); // Less than 5.2 degrees.
                }
            }
            prev=pose;
            restore_body(&pose);
        }
        left[12]=-.25f;
        draw(14);
        check_palm(L_HAND,left);
        assert(motion.supportRoll==0);
        restore_body(&pose);
    }
}

// With linear skinning a half turn between adjacent joints pinches
// every equally weighted vertex onto the twist axis. Check the relative
// rotation angle via trace(A^T B) = 1 + 2 cos(angle).
static void sleeve(void) {
    fixture();
    input.holding=BODY_HELD;
    input.fingers[0].grip=1;
    left[12]=.15f;
    left[13]=1.44f;
    left[14]=.67f;
    right[12]=.19f;
    right[13]=1.46f;
    right[14]=.49f;
    for (int i=0;i<3;++i) {
        input.barrel=(float[]){.441f,.517f,.819f}[i];
        for (int angle=-35;angle<=10;++angle) {
            float a=angle*.017453293f;
            right[0]=right[10]=cosf(a);
            right[8]=sinf(a);
            right[2]=-right[8];
            draw(14);
            check_palm(R_HAND,right);
            for (int hand=L_HAND;hand<=R_HAND;hand+=7) {
                float *upper=hle_ptr(joint(hand-2)+0x1c4);
                float *lower=hle_ptr(joint(hand-1)+0x1c4);
                float trace=0;
                for (int k=0;k<12;++k) trace+=upper[k]*lower[k];
                assert(trace>-.5f);
            }
            restore_body(&pose);
        }
    }
}

static void shadow(void) {
    fixture();
    // A turned character away from the origin. Include both cached and
    // stale world transforms, and a shoulder that has no shadow geometry.
    actor[0]=actor[10]=0;
    actor[2]=-1; actor[8]=1;
    actor[12]=12; actor[13]=5; actor[14]=-3;
    memcpy(base,actor,sizeof actor);
    base[13]+=1.68f;
    memcpy(eye,base,sizeof eye);
    input.right=NULL;
    memcpy(left,actor,sizeof left);
    left[12]+=.36f; left[13]+=1.42f; left[14]+=.25f;
    for (int i=0;i<BODY_JOINTS;++i) {
        uint32_t j=joint(i);
        MEM32(j+0xac)=1 | (i%2 ? 0x20 : 0) | (i==LEFT+SHOULDER ? 0 : 0x8000);
        MEM32(j+0x118)=41;
        memcpy(hle_ptr(j+0x10),identity,64);
        MEMF(j+0x40)=100+i;
    }
    memcpy(before,guest,sizeof before);
    draw(0);
    const float *hips=hle_ptr(SKIN+0x10);
    for (int i=0;i<BODY_JOINTS;++i) {
        uint32_t j=joint(i);
        if (i==LEFT+SHOULDER) {
            assert(!memcmp(before+j+0x10,hle_ptr(j+0x10),64));
            continue;
        }
        assert(MEM32(j+0xac)&0x20);
        assert(MEM32(j+0x118)==42);
        const float *m=hle_ptr(j+0x10);
        for (int col=0;col<16;col+=4)
            for (int k=0;k<4;++k) {
                float expected=0;
                for (int axis=0;axis<4;++axis)
                    expected+=hips[axis*4+k]*pose.posed[i][col+axis];
                assert(fabsf(m[col+k]-expected)<1e-5f);
            }
    }
    float wristY=MEMF(joint(L_HAND)+0x44);
    restore_body(&pose);
    for (int i=0;i<BODY_JOINTS;++i) {
        uint32_t j=joint(i);
        assert(!memcmp(before+j+0x10,hle_ptr(j+0x10),64));
        assert(!memcmp(before+j+0xac,hle_ptr(j+0xac),4));
        assert(MEM32(j+0x118)==(i==LEFT+SHOULDER ? 41 : 43));
    }
    // A new controller sample can arrive before the next game tick.
    left[13]+=.3f;
    draw(0);
    assert(fabsf(MEMF(joint(L_HAND)+0x44)-wristY-.3f)<1e-5f);
    assert(MEM32(joint(L_HAND)+0x118)==44);
    restore_body(&pose);
}

static void carrying_box(void) {
    fixture();
    input.fingers[0]=input.fingers[1]=(BodyHand){1,1};
    draw(14);
    restore_body(&pose);

    input.holding=BODY_BOX;
    // The near corners of a 55 cm crate, centred 75 cm ahead of Tommy.
    left[12]=-.293f; right[12]=.293f;
    left[13]=right[13]=1.12f;
    for (int step=0;step<80;++step) {
        actor[14]+=.018f;
        eye[14]=base[14]=actor[14]+.12f;
        left[14]=right[14]=actor[14]+.424f;
        draw(14);
        check_palm(L_HAND,left);
        check_palm(R_HAND,right);
        for (int i=0;i<2;++i) {
            assert(fabsf(motion.fingers[i].grip-.24f)<.0001f);
            assert(fabsf(motion.fingers[i].trigger-.24f)<.0001f);
        }
        restore_body(&pose);
    }
    input.holding=BODY_FREE;
    draw(60);
    assert(motion.fingers[0].grip==1 && motion.fingers[1].grip==1);
    restore_body(&pose);
}

static void hands(void) {
    fixture();
    memcpy(before,guest,sizeof before);
    draw(0);
    check_palm(R_HAND,right);
    check_palm(L_HAND,left);
    restore_body(&pose);
    before[SKIN+0xac]|=0x20;
    before[SKIN+0x224]+=2;
    for (int i=0;i<BODY_JOINTS;++i) before[joint(i)+0x204]|=0x10;
    assert(!memcmp(before,guest,sizeof before));

    input.holding=BODY_HELD;
    input.fingers[0].grip=1;
    input.barrel=.517f;
    left[12]=.04f;
    left[14]=.58f;
    draw(14);
    check_palm(R_HAND,right);
    assert(fabsf(world(L_HAND,2)-right[14]-.26836f)<.0001f);
    assert(world(L_HAND,0)>world(L_HAND-1,0));
    restore_body(&pose);
    input.barrel=.819f;
    left[14]=.68f;
    draw(14);
    check_palm(R_HAND,right);
    assert(fabsf(world(L_HAND,2)-right[14]-.819f*.38f)<.0001f);
    restore_body(&pose);
    left[12]=-.25f;
    draw(14);
    check_palm(L_HAND,left);
    restore_body(&pose);
    input.left=input.right=NULL;
    draw(14);
    assert(world(L_HAND,1)<1.15f && world(R_HAND,1)<1.15f);
    restore_body(&pose);
    MEM32(joint(L_HAND)+0x120)=SKIN;
    memcpy(before,guest,sizeof before);
    pose=(BodyPose){0};
    pose_body(&pose,&motion,PLAYER,&input);
    restore_body(&pose);
    assert(!pose.skin && !memcmp(before,guest,sizeof before));
}

static void two_handed(void) {
    const BodyPoint cup={-.032f,-.045f,.026f};
    const struct { uint16_t item; float barrel; BodyPoint palm, support; float curl; } weapons[]={
        {4,0,{0,0,0},{-.02748f,.10090f,.03121f},.84f}, // Bat
        {GRIP_THOMPSON,.517f,{.015f,-.007f,-.008f},{-.01997f,-.02205f,.26836f},.74f},
        {GRIP_MOSIN,.819f,{.016f,-.013f,-.051f},{-.021f,.002f,.310f},.49f},
        {GRIP_DETECTIVE,.1486f,{.013f,-.010f,-.005f},cup,.76f},
        {GRIP_1911,.1876f,{.014f,0,-.010f},cup,.76f},
        {GRIP_SW10,.1881f,{.015f,.004f,-.005f},cup,.76f},
        {GRIP_MAGNUM,.2759f,{.020f,-.003f,-.012f},cup,.76f}
    };
    for (unsigned i=0;i<sizeof weapons/sizeof *weapons;++i) {
        fixture();
        input.holding=weapons[i].barrel ? BODY_HELD : BODY_BAT;
        input.item=weapons[i].item;
        input.barrel=weapons[i].barrel;
        int pistol=handgun_barrel(input.barrel);
        float target[16],palm[16];
        memcpy(palm,right,sizeof palm);
        palm[12]+=weapons[i].palm.x;
        palm[13]+=weapons[i].palm.y;
        palm[14]+=weapons[i].palm.z;
        memcpy(target,right,sizeof target);
        target[12]+=weapons[i].support.x;
        target[13]+=weapons[i].support.y;
        target[14]+=weapons[i].support.z;
        memcpy(left,target,sizeof left);
        left[12]-=.06f;
        if (pistol) left[13]=right[13]+.07f; // Touch controllers side by side.
        for (int j=0;j<8;++j) {
            // Approach with an open hand, squeeze and release in place,
            // lose each controller, pull away with grip held, return open.
            input.fingers[0]=(BodyHand){.grip=j==1 || j==6,.trigger=j==1};
            input.fingers[1].trigger=j==5;
            input.fallbackRight=j==3;
            input.left=j==4 ? NULL : left;
            if (j==6) left[12]-=.25f;
            if (j==7) left[12]+=.25f;
            draw(60);
            check_palm(R_HAND,palm);
            if (j!=3 && j!=4 && j!=6) {
                check_palm(L_HAND,target);
                float curl=weapons[i].curl;
                assert(motion.fingers[0].grip==curl && motion.fingers[0].trigger==curl);
                if (input.item==GRIP_THOMPSON || pistol)
                    assert(fabsf(motion.fingers[1].trigger-(j==5 ? .73f : .53f))<.001f);
                if (pistol) assert(world(L_HAND,1)<world(R_HAND,1));
                if (input.item==GRIP_THOMPSON) {
                    // The Thompson's thumb side is higher and farther
                    // forward, following the slope of the wooden grip.
                    assert(pose.posed[L_HAND][10]>.38f && pose.posed[L_HAND][9]>.85f);
                }
            } else if (j==4) assert(world(L_HAND,1)<1.15f);
            else check_palm(L_HAND,left);
            restore_body(&pose);
        }
    }
}

static void extended_support(void) {
    // A reachable wrist should stay on the gun even if the palm is
    // beyond the arm length. Keep the Touch a little left of the grip.
    for (int i=0;i<3;++i) {
        fixture();
        input.holding=BODY_HELD;
        input.barrel=(float[]){.1876f,.517f,.819f}[i];
        right[12]=.155f;
        right[13]=1.455f;
        right[14]=(float[]){.67f,.52f,.42f}[i];
        BodySupport handle=body_support(input.holding,input.barrel,input.item);
        BodyPoint centre=support_center(handle,input.barrel);
        left[12]=right[12]+centre.x-.065f;
        left[13]=right[13]+centre.y;
        left[14]=right[14]+centre.z;
        draw(60);
        check_palm(R_HAND,right);
        assert(fabsf(world(L_HAND,0)-right[12]-handle.offset.x)<.0001f);
        assert(fabsf(world(L_HAND,1)-right[13]-handle.offset.y)<.0001f);
        assert(fabsf(world(L_HAND,2)-right[14]-handle.offset.z)<.0001f);
        assert(fabsf(motion.fingers[0].grip-handle.curl)<.0001f);
        restore_body(&pose);
    }
}

// Roll and pitch the model, including the support target. A wrist placed
// on the old gun1 pivot runs straight through a rifle's stock.
static void stock_grips(void) {
    const struct { unsigned item; float barrel, rear, front; } stocks[]={
        {14,.81854f,-.051f,.310f}, {13,.81854f,-.041f,.310f},
        {11,.89786f,-.041f,.340f}, {34,.89786f,-.041f,.340f},
        {12,.44074f,-.024f,.205f}
    };
    fixture();
    input.holding=BODY_HELD;
    for (unsigned i=0;i<sizeof stocks/sizeof *stocks;++i) {
        input.item=stocks[i].item;
        input.barrel=stocks[i].barrel;
        for (int k=0;k<=36;++k) {
            key_turn(right,k*.17453293f,.28f);
            memcpy(left,right,sizeof left);
            for (int j=0;j<3;++j)
                left[12+j]+=stocks[i].front*right[8+j]-.06f*right[j];
            input.fallbackRight=k==36;
            input.fingers[1].trigger=k%2;
            draw(60);
            float rear=0,front=0,wrist=0;
            for (int j=0;j<3;++j) {
                float palm=world(R_HAND,j)-right[12+j];
                rear+=palm*right[8+j];
                front+=(world(L_HAND,j)-right[12+j])*right[8+j];
                wrist+=(palm-.0645f*pose.posed[R_HAND][j])*right[j];
            }
            assert(wrist>.035f && fabsf(rear-stocks[i].rear)<.0001f);
            assert(motion.fingers[1].trigger<(k%2 ? .55f : .37f));
            assert(motion.fingers[1].trigger>(k%2 ? .51f : .33f));
            if (input.fallbackRight) check_palm(L_HAND,left);
            else {
                assert(fabsf(front-stocks[i].front)<.0001f);
                assert(motion.fingers[0].grip<.51f);
            }
            restore_body(&pose);
        }
    }
}

static void wide_grips(void) {
    fixture();
    input.holding=BODY_HELD;
    input.fingers[1]=(BodyHand){1,1};
    for (int i=0;i<3;++i) {
        input.item=(uint16_t[]){GRIP_MOLOTOV,GRIP_GRENADE,GRIP_BOTTLE}[i];
        draw(60);
        // The lit bottle, grenade and inverted bottle neck are all
        // wider than a knife handle. A trigger press must not close the fist.
        BodyHand hand=motion.fingers[1];
        assert(hand.grip==hand.trigger && hand.grip<.70f);
        assert(world(R_HAND,2)<right[14]-.015f);
        check_palm(L_HAND,left);
        restore_body(&pose);
    }
    input.holding=BODY_BAT;
    input.item=GRIP_PLANK;
    left[12]=right[12]-.12f;
    left[13]=right[13]+.10f;
    draw(60);
    assert(world(R_HAND,0)>right[12]+.056f && world(L_HAND,0)<right[12]-.076f);
    assert(motion.fingers[0].grip<.5f && motion.fingers[1].grip<.5f);
    restore_body(&pose);
}

static void fingers(void) {
    fixture();
    input.fingers[0]=(BodyHand){.4f,.7f};
    draw(0);
    BodyHand partial=motion.fingers[0], relaxed=motion.fingers[1];
    assert(partial.grip>.5f && partial.grip<.6f && partial.trigger>.7f);
    assert(relaxed.grip>.2f && relaxed.grip<.32f && relaxed.trigger<relaxed.grip);
    restore_body(&pose);
    input.holding=1;
    input.barrel=.517f;
    input.fingers[0].grip=1;
    left[12]=.04f;
    left[14]=.58f;
    draw(14);
    assert(motion.fingers[1].grip>relaxed.grip && motion.fingers[1].grip<.92f);
    restore_body(&pose);
    draw(60);
    assert(motion.fingers[0].grip==.74f);
    assert(motion.fingers[1].grip==.92f && motion.fingers[1].trigger==.48f);
    restore_body(&pose);
    input.fingers[1].trigger=1;
    input.fingers[0].grip=.4f;
    left[12]=-.25f;
    draw(60);
    assert(fabsf(motion.fingers[0].grip-partial.grip)<.001f && motion.fingers[1].trigger>.91f);
    check_palm(R_HAND,right);
    restore_body(&pose);
    input.holding=BODY_BAT;
    input.barrel=0;
    draw(60);
    assert(motion.fingers[1].grip==.84f && motion.fingers[1].trigger==.84f);
    check_palm(R_HAND,right);
    restore_body(&pose);
    input.holding=BODY_KNUCKLES;
    draw(14);
    assert(motion.fingers[1].grip==1 && motion.fingers[1].trigger==1);
    check_palm(R_HAND,right);
    restore_body(&pose);
    input.holding=BODY_FREE;
    input.left=NULL;
    draw(60);
    assert(motion.fingers[0].grip==.32f && fabsf(motion.fingers[1].grip-relaxed.grip)<.001f);
    restore_body(&pose);
}

static void turn_with_item(void) {
    fixture();
    input.holding=BODY_HELD;
    input.item=GRIP_THOMPSON;
    input.fingers[0].grip=1;
    input.barrel=.517f;
    left[12]=.04f;
    left[14]=.58f;
    draw(0);
    BodyHand held[2]={motion.fingers[0],motion.fingers[1]};
    restore_body(&pose);
    // Snap the entire tracking space, including both hands. The feet
    // need new anchors but the grip on the Thompson has not changed.
    for (int i=0;i<8;i++) {
        float *matrices[]={base,eye,left,right};
        for (int j=0;j<4;j++) {
            float *m=matrices[j];
            for (int k=0;k<16;k+=4) {
                float x=m[k];
                m[k]=m[k+2];
                m[k+2]=-x;
            }
        }
        draw(i%2 ? 14 : 0);
        for (int side=0;side<2;side++) {
            assert(fabsf(motion.fingers[side].grip-held[side].grip)<.0001f);
            assert(fabsf(motion.fingers[side].trigger-held[side].trigger)<.0001f);
        }
        restore_body(&pose);
    }
}

static float elbow_angle(int hand) {
    float *a=pose.posed[hand-2], *b=pose.posed[hand-1];
    return acosf(a[0]*b[0]+a[1]*b[1]+a[2]*b[2])*57.29578f;
}

static void relaxed_arms(void) {
    fixture();
    input.left=input.right=NULL;
    draw(0);
    assert(elbow_angle(L_HAND)>45 && elbow_angle(R_HAND)>45);
    restore_body(&pose);
    fixture();
    left[14]=right[14]=.65f;
    draw(0);
    float rest=elbow_angle(R_HAND);
    assert(rest>35 && elbow_angle(L_HAND)>35);
    check_palm(R_HAND,right);
    check_palm(L_HAND,left);
    restore_body(&pose);
    left[14]=right[14]=.84f;
    draw(14);
    assert(elbow_angle(R_HAND)>5 && elbow_angle(R_HAND)<rest);
    check_palm(R_HAND,right);
    restore_body(&pose);
}

static void punches(void) {
    fixture();
    // Even while the game animates a punch, both palms follow Touch.
    for (int i=0;i<2;++i) {
        float *hand=i ? right : left;
        float *native=hle_ptr(joint(i ? R_HAND : L_HAND)+0x1c4);
        input.fingers[i].grip=.85f;
        for (int j=0;j<12;++j) {
            hand[14]=.4f+.05f*fminf(j,11-j);
            native[14]=.70f-hand[14];
            draw(14);
            if (j>3) {
                assert(motion.fingers[i].grip>.99f && motion.fingers[i].trigger>.99f);
                assert(motion.fingers[!i].grip<.32f);
            }
            check_palm(L_HAND,left);
            check_palm(R_HAND,right);
            restore_body(&pose);
            assert(native[14]==.70f-hand[14]);
        }
        input.fingers[i]=(BodyHand){.trigger=1};
        draw(60);
        assert(motion.fingers[i].grip<.32f && motion.fingers[i].trigger>.99f);
        check_palm(L_HAND,left);
        check_palm(R_HAND,right);
        restore_body(&pose);
    }
}

static void travel(float dx,float dz,int running) {
    fixture();
    input.left=input.right=NULL;
    int lifts[2]={0}, planted[2]={0}, flight=0;
    float last[2][3]={{0}};
    for (int tick=0;tick<180;++tick) {
        if (tick<110) {
            actor[12]+=dx; actor[14]+=dz;
            eye[12]=base[12]=actor[12];
            eye[14]=base[14]=actor[14]+.12f;
        }
        draw(14);
        int raised=0;
        for (int i=0;i<2;++i) {
            int j=i ? R_FOOT : L_FOOT;
            float y=world(j,1);
            int flat=motion.running ? motion.stride[i].release<0 && !motion.stride[i].roll : y<=.0921f;
            if (y>.0921f) {
                raised++;
                lifts[i]++;
            }
            if (flat && planted[i]) {
                assert(fabsf(world(j,0)-last[i][0])<.0001f);
                assert(fabsf(world(j,2)-last[i][2])<.0001f);
            }
            planted[i]=flat;
            for (int k=0;k<3;++k) last[i][k]=world(j,k);
            assert(hypotf(last[i][0]-actor[12],last[i][2]-actor[14])<.8f);
        }
        if (raised==2) {
            assert(running && motion.running);
            ++flight;
        }
        assert(world(R_FOOT,0)-world(L_FOOT,0)>.045f);
        restore_body(&pose);
    }
    assert(lifts[0]>12 && lifts[1]>12 && !motion.duration && !motion.running);
    assert(!running || flight>10);
    eye[12]=base[12]=actor[12]+=50; // warp without a loading frame
    draw(14);
    assert(fabsf(world(L_FOOT,0)-actor[12]+.13f)<.0001f);
    restore_body(&pose);
}

// Feed world displacement, not a run button or an animation index. Check
// actual contact spacing and sole clearance independently of the gait clock.
static void run_cycle(int hz,float speed) {
    fixture();
    input.holding=1;
    int last=0, contacts=0, lastFoot=-1, flight=0, grounded[2]={0};
    float start=0, end=0, lift=0, knee=0, low=2, high=0, roll=0;
    for (int tick=0;tick<=hz*7;++tick) {
        int now=(tick*1000+hz/2)/hz;
        actor[14]=now*.001f*speed;
        eye[14]=base[14]=actor[14]+.12f;
        right[14]=actor[14]+.39f;
        left[14]=actor[14]+.33f;
        draw(now-last);
        last=now;
        check_palm(R_HAND,right);
        check_palm(L_HAND,left);
        if (tick>hz) {
            assert(motion.running && !motion.flight && !motion.landing);
            low=fminf(low,MEMF(SKIN+0x44));
            high=fmaxf(high,MEMF(SKIN+0x44));
            for (int j=0;j<2;++j) {
                int foot=j ? R_FOOT : L_FOOT;
                float y=world(foot,1);
                float toe=y-.092f*pose.posed[foot][5]+.207f*pose.posed[foot][9];
                assert(toe>-.001f);
                float reach=0;
                for (int a=0;a<3;++a) {
                    float d=world(foot,a)-world(foot-2,a);
                    reach+=d*d;
                }
                assert(reach<.913f*.913f);
                int down=toe<.001f || y<.093f;
                if (down && !grounded[j]) {
                    assert(lastFoot!=j);
                    if (!contacts++) start=world(foot,2);
                    lastFoot=j;
                    end=world(foot,2);
                }
                grounded[j]=down;
                lift=fmaxf(lift,y-.092f);
                knee=fmaxf(knee,world(foot-1,2)-world(foot-2,2));
                roll=fminf(roll,pose.posed[foot][9]);
            }
            if (!grounded[0] && !grounded[1]) ++flight;
        }
        restore_body(&pose);
    }
    assert(contacts>=16 && contacts<=21 && flight>hz && flight<hz*4);
    float step=(end-start)/(contacts-1);
    assert(fabsf(step-(speed==3 ? 1.05f : 1.54f))<.055f);
    assert(lift>.26f && knee>.35f && roll<-.8f);
    assert(high-low>.045f && high-low<.10f);
}

static void slow_down(float x,float z,float speed) {
    fixture();
    input.left=input.right=NULL;
    for (int tick=0;tick<240;++tick) {
        int dt=tick%17==7 ? 42 : 14;
        float distance=dt*.001f*(tick<100 ? 5.f : speed);
        actor[12]+=distance*x;
        actor[14]+=distance*z;
        eye[12]=base[12]=actor[12];
        eye[14]=base[14]=actor[14]+.12f;
        draw(dt);
        if (tick==99) assert(motion.running);
        if (tick>160) {
            assert(!motion.running);
            assert(fminf(world(L_FOOT,1),world(R_FOOT,1))<.0921f);
        }
        // A second draw of the same game tick must reproduce the
        // same pose, including the first and last running contacts.
        float hips=MEMF(SKIN+0x44), feet[2][3];
        for (int j=0;j<2;++j) {
            int foot=j ? R_FOOT : L_FOOT;
            float reach=0;
            for (int a=0;a<3;++a) {
                feet[j][a]=world(foot,a);
                float d=feet[j][a]-world(foot-2,a);
                reach+=d*d;
            }
            assert(reach<.913f*.913f);
        }
        restore_body(&pose);
        draw(0);
        assert(fabsf(MEMF(SKIN+0x44)-hips)<.0001f);
        for (int j=0;j<2;++j)
            for (int a=0;a<3;++a) assert(fabsf(world(j ? R_FOOT : L_FOOT,a)-feet[j][a])<.0001f);
        restore_body(&pose);
    }
}

static void run_transitions(void) {
    // Reverse, jump, go back to running, then crouch and stop.
    fixture();
    input.left=input.right=NULL;
    float last[2]={0}, pitch[2]={0};
    for (int i=0;i<450;++i) {
        float dz=i<54 ? .022f : i<158 ? .07f : i<200 ? -.07f : i<310 ? .07f : i<350 ? .02f : 0;
        input.airborne=i>=249 && i<292;
        input.crouch=fminf(1,fmaxf(0,(i-310)*.07f));
        actor[14]+=dz;
        eye[14]=base[14]=actor[14]+.12f;
        draw(14);
        if (i==50 || i==349 || i==449) assert(!motion.running);
        if (i==130 || i==199 || i==248 || i==309) assert(motion.running);
        if (input.airborne) assert(!motion.running && motion.flight>0);
        if (i==292) assert(motion.landing>0 && !motion.flight);
        for (int j=0;j<2;++j) {
            int foot=j ? R_FOOT : L_FOOT;
            float offset=world(foot,2)-actor[14];
            if (i>=158 && i<200) assert(fabsf(offset-last[j])<.15f);
            if (i==249) {
                assert(fabsf(offset-last[j])<.02f);
                assert(fabsf(pose.posed[foot][9]-pitch[j])<.05f);
            }
            last[j]=offset;
            pitch[j]=pose.posed[foot][9];
            if (i==449) assert(fabsf(world(foot,1)-.092f)<.001f);
        }
        restore_body(&pose);
    }
}

static void jacket(void) {
    fixture();
    enum { LOD=0x1500, MESH=0x1600, SHAPE=0x1700, DATA=0x1800, WEIGHTS=0x1900 };
    MEM32(SKIN+0x1e4)=LOD;
    MEM32(LOD+0x14)=55;
    MEM32(LOD+0x18)=18;
    MEM32(LOD+0x30)=DATA;
    MEM32(SKIN+0x1e0)=MESH;
    MEM32(MESH+0xc)=SHAPE;
    MEM32(SHAPE+8)=7;
    MEM32(DATA+8)=WEIGHTS;
    // Reversed joint order. A sleeve, three neck vertices and three chest vertices.
    MEM32(WEIGHTS+0x40)=1;
    unsigned neck=WEIGHTS+(BODY_JOINTS-1-3)*0x68;
    MEM32(neck+0x40)=2;
    MEM32(neck+0x44)=1;
    MEM32(neck+0x68+0x40)=3;
    BodyCut cut;
    assert(!body_cut(&cut,0,55,18,7));
    assert(!body_cut(&cut,SKIN,56,18,7));
    assert(!body_cut(&cut,SKIN,55,19,7));
    assert(!body_cut(&cut,SKIN,55,18,6));
    assert(body_cut(&cut,SKIN,55,18,7));
    assert(cut.neck==1 && cut.neckEnd==4 && cut.chest==4 && cut.chestEnd==7);
    cut.eyeY=.62f;
    cut.eyeZ=.155f;
    MEM32(neck+0x44)=UINT32_MAX;
    BodyCut unused;
    assert(!body_cut(&unused,SKIN,55,18,7));

    static BodySurface result;
    const uint16_t head[]={1,2,3, 4,1,2};
    const uint16_t seam[]={4,1,5, 4,6,1, 1,6,5};
    const uint16_t coat[]={0,4,5};
    const uint16_t bad[]={1,2,7};
    for (unsigned stride=24;stride<=32;stride+=8) {
        float v[7*8]={0}, saved[7*8];
        for (unsigned i=0;i<7;++i) {
            float *p=v+i*stride/4;
            p[0]=.04f*(i-5.f);
            p[1]=i>=1 && i<=3 ? .3f : .1f;
            p[2]=i==5 ? .08f : .01f;
            memset(p+3,180,stride-12);
        }
        memcpy(saved,v,sizeof v);
        assert(body_surface(&result,&cut,v,stride,7,head,6) && !result.count && !result.used);
        assert(body_surface(&result,&cut,v,stride,7,coat,3) && result.count==3);
        assert(!memcmp(result.vertex,v,stride));
        float front=((float *)(result.vertex+2*stride))[2];
        BodyCut low=cut;
        low.eyeY=.11f;
        low.eyeZ=.10f;
        assert(body_surface(&result,&low,v,stride,7,coat,3));
        assert(((float *)(result.vertex+2*stride))[2]<front);
        assert(!memcmp(result.vertex,v,stride));
        assert(body_surface(&result,&cut,v,stride,7,seam,9) && result.count==27);
        for (unsigned i=0;i<result.count;++i) {
            unsigned index=result.index[i];
            assert(index<result.used);
            const float *p=(const float *)(result.vertex+index*stride);
            assert(p[1]<.08f && isfinite(p[0]+p[1]+p[2]));
        }
        for (int i=0;i<3;++i) {
            const uint16_t *ix=result.index+i*9;
            const uint16_t *next=result.index+((i+1)%3)*9;
            assert(!memcmp(result.vertex+ix[1]*stride,result.vertex+next[0]*stride,12));
            assert(!memcmp(result.vertex+ix[5]*stride,result.vertex+next[2]*stride,12));
            const uint8_t *bottom=result.vertex+ix[8]*stride;
            assert(!memcmp(bottom,result.vertex+result.index[8]*stride,12));
            assert(bottom[12]<result.vertex[ix[0]*stride+12]);
        }
        assert(!memcmp(saved,v,sizeof v));
        assert(!body_surface(&result,&cut,v,stride,7,bad,3));
        assert(!body_surface(&result,&cut,v,stride,7,coat,2));
    }
}

static void seated(void) {
    fixture();
    draw(0);
    float hips=MEMF(SKIN+0x44);
    float belt=MEMF(SKIN+0x48), shoulders=world(2,2);
    restore_body(&pose);
    // Sitting lower or looking down after recentering is not a stance change.
    for (int i=0;i<3;++i) {
        eye[13]=base[13]-(float[]){.45f,.08f,0}[i];
        float tilt=i==1 ? 1.45f : 0;
        eye[5]=eye[10]=cosf(tilt);
        eye[6]=sinf(tilt);
        eye[9]=-eye[6];
        draw(14);
        assert(fabsf(MEMF(SKIN+0x44)-hips)<.0001f);
        assert(fabsf(MEMF(SKIN+0x48)-belt)<.0001f);
        assert(fabsf(world(L_FOOT,2)-belt)<.02f);
        if (tilt) assert(world(2,2)>shoulders+.02f && world(2,2)<shoulders+.04f);
        check_palm(R_HAND,right);
        check_palm(L_HAND,left);
        for (int foot=L_FOOT;foot<=R_FOOT;foot+=7) {
            assert(fabsf(world(foot,1)-.092f)<.0001f);
            // The knee should be nearly straight at rest (less than 15 degrees).
            float *thigh=hle_ptr(joint(foot-2)+0x1c4), *shin=hle_ptr(joint(foot-1)+0x1c4);
            assert(thigh[4]*shin[4]+thigh[5]*shin[5]+thigh[6]*shin[6]>.966f);
        }
        restore_body(&pose);
    }
    // The crouch command still lowers the hips through the full transition while seated.
    for (int i=0;i<=4;++i) {
        input.crouch=1-.5f*fabsf(i-2.f);
        base[13]=1.68f-.65f*input.crouch;
        eye[13]=base[13]-.4f;
        draw(14);
        assert(fabsf(MEMF(SKIN+0x44)-(hips-input.crouch*(hips-.492f)))<.0001f);
        assert(fabsf(world(R_FOOT,1)-.092f)<.0001f);
        restore_body(&pose);
    }
}

static void jump(void) {
    fixture();
    draw(0);
    float hips=MEMF(SKIN+0x44);
    restore_body(&pose);
    input.airborne=1;
    for (int i=1;i<=8;++i) {
        actor[13]=.05f*i*(8-i);
        base[13]=eye[13]=actor[13]+1.68f;
        right[13]=actor[13]+1.42f;
        draw(100);
        check_palm(R_HAND,right);
        if (i==4) {
            assert(world(L_FOOT,1)>actor[13]+.25f);
            assert(world(R_FOOT,1)>actor[13]+.19f);
        }
        restore_body(&pose);
    }
    input.airborne=0;
    for (int i=0;i<=2;++i) {
        draw(120);
        assert(fabsf(world(L_FOOT,1)-.092f)<.0001f);
        assert(i==1 ? MEMF(SKIN+0x44)<hips-.07f : fabsf(MEMF(SKIN+0x44)-hips)<.001f);
        restore_body(&pose);
    }
    input.crouch=1;
    base[13]=eye[13]=1.03f;
    draw(14);
    assert(MEMF(SKIN+0x44)<hips-.5f && world(R_FOOT,1)<.1f);
    assert(world(R_FOOT-1,2)>world(R_FOOT,2));
    restore_body(&pose);
    fixture();
    draw(0);
    restore_body(&pose);
    input.ledge=.6f;
    for (int i=0;i<3;++i) {
        draw(100);
        if (i==2) {
            assert(world(L_FOOT,1)>.47f && world(L_FOOT,2)>.15f);
            assert(world(R_FOOT,1)<.25f);
        }
        restore_body(&pose);
    }
}

static Costume suit;
static CostumeLit lit[BODY_VERTICES];

static void hand_shapes(void) {
    BodyCut cut={.neck=364,.neckEnd=552};
    assert(costume_match(778,&cut)==SUIT && !costume_match(779,&cut));
    cut.neck++;
    assert(!costume_match(778,&cut));
    assert(!costume_decode(&suit,SUIT,"4DS",3));
    suit.hand[1]=1;
    suit.hand[0]=1+HAND_POINTS;
    suit.bone[BACK1]=(CostumeBone){.end=1,.parent=BODY_JOINTS};
    memcpy(suit.bone[BACK1].inverse,identity,64);
    suit.weight[0]=.75f;
    BodyPose p={0};
    for (int i=0;i<BODY_JOINTS;++i) memcpy(p.posed[i],identity,64);
    p.posed[BACK1][13]=.4f;
    p.posed[R_HAND][12]=.1f;
    for (int i=0;i<2;++i) {
        CostumePoint *shape=suit.shape[1][i];
        shape[1].p[0]=.19f;
        shape[1].p[2]=i ? .03f : .01f;
        shape[2].p[0]=.06f;
    }
    BodyHand state[2]={{0},{1,0}};
    float light[3]={80,120,255};
    costume_pose(lit,&suit,&p,state,light);
    assert(fabsf(lit[0].p[1]-.3f)<1e-5f && lit[0].color[3]==255);
    assert(lit[1].p[0]<.16f && lit[2].p[0]>.28f);
    state[1].trigger=1;
    costume_pose(lit,&suit,&p,state,light);
    assert(lit[1].p[0]==lit[2].p[0]);
}

static float separation(const float a[3],const float b[3]) {
    float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];
    return sqrtf(x*x+y*y+z*z);
}

// Free Ride on Quest: left palm up, Thompson in the other hand.
// Check the skinned geometry in both directions, in a tight bend and
// at longer reach. Each elbow has two rings and a few crease vertices.
static void elbow_mesh(void) {
    float light[3]={110,90,100};
    static CostumeLit rest[BODY_VERTICES];
    for (int bend=0;bend<3;++bend) {
        fixture();
        input.holding=1;
        input.barrel=.517f;
        left[12]=-.128f;
        left[13]=1.29f;
        left[14]=(float[]){.56f,.35f,.72f}[bend];
        right[12]=.27f;
        right[13]=1.20f;
        right[14]=.32f;
        eye[9]=-.78f;
        eye[10]=eye[5]=sqrtf(1-eye[9]*eye[9]);
        eye[6]=-eye[9];
        for (int angle=0;angle<=360;angle+=5) {
            key_turn(left,-angle*.017453293f,.12f);
            key_turn(right,angle*.017453293f,.23f);
            draw(14);
            costume_pose(lit,&suit,&pose,motion.fingers,light);
            if (!angle) memcpy(rest,lit,suit.count*sizeof *lit);
            for (int side=0;side<2;++side) {
                const CostumeBone *joint=&suit.bone[(side ? RIGHT : LEFT)+ELBOW];
                assert(joint->end>joint->first);
                const float *axis=joint->inverse;
                float scale=sqrtf(axis[0]*axis[0]+axis[1]*axis[1]+axis[2]*axis[2]);
                for (unsigned i=joint->first;i<joint->end;++i) {
                    assert(separation(lit[i].p,rest[i].p)<.0001f);
                    for (unsigned j=joint->first;j<i;++j) {
                        float original=separation(suit.bind[i].p,suit.bind[j].p);
                        float width=separation(lit[i].p,lit[j].p);
                        assert(fabsf(width-scale*original)<.0001f);
                    }
                }
            }
            restore_body(&pose);
        }
    }
}

// The four corners at each end of the distal index segment are shared
// by all five cutscene outfits. Intersect its centreline with the gun's
// symmetry plane and check the opening in the corresponding 4DS guard.
static void trigger_guards(void) {
    const struct { unsigned item; float barrel,y,z; } guns[]={
        {6,.14865f,.014f,.064f}, {7,.27592f,.022f,.058f},
        {8,.18806f,.029f,.065f}, {9,.18756f,.025f,.060f},
        {10,.51693f,.018f,.062f}, {33,.51693f,.018f,.062f},
        {11,.89786f,-.015f,.037f}, {34,.89786f,-.015f,.037f},
        {12,.44074f,-.034f,.052f}, {13,.81854f,-.015f,.036f},
        {14,.81854f,-.020f,.025f}
    };
    float light[3]={110,90,100};
    fixture();
    input.holding=BODY_HELD;
    for (unsigned i=0;i<sizeof guns/sizeof *guns;++i) {
        input.item=guns[i].item;
        input.barrel=guns[i].barrel;
        float rest=0;
        for (int pressed=0;pressed<2;++pressed) {
            input.fingers[1].trigger=pressed;
            draw(60);
            costume_pose(lit,&suit,&pose,motion.fingers,light);
            float end[2][3]={{0}};
            for (int k=0;k<8;++k) for (int j=0;j<3;++j)
                end[k/4][j]+=.25f*(lit[suit.hand[1]+37+k].p[j]+MEMF(SKIN+0x40+4*j)-right[12+j]);
            assert(end[0][0]<0 && end[1][0]>0);
            float t=end[0][0]/(end[0][0]-end[1][0]);
            float y=end[0][1]+t*(end[1][1]-end[0][1]);
            float z=end[0][2]+t*(end[1][2]-end[0][2]);
            assert(fabsf(y-guns[i].y)<.009f && fabsf(z-guns[i].z)<.017f);
            if (pressed) assert(z<rest-.004f);
            else rest=z;
            restore_body(&pose);
        }
    }
}

// Optional: pass an Outfit number and feed the corresponding unmodified
// 4DS on stdin. The normal host checks require no game data.
static void outfit(enum Outfit id) {
    static uint8_t data[256*1024];
    size_t size=fread(data,1,sizeof data,stdin);
    assert(size && feof(stdin));
    for (size_t end=0;end<size/2;end+=997)
        assert(!costume_decode(&suit,id,data,end));
    assert(costume_decode(&suit,id,data,size));
    assert(suit.hand[1]+HAND_POINTS==suit.hand[0] && suit.hand[0]+HAND_POINTS==suit.count);
    float light[3]={110,90,100};
    fixture();
    unsigned triangles=0;
    for (int step=0;step<94;++step) {
        input.crouch=step<=20 ? fmaxf(0,(step-10)*.1f) : 0;
        eye[13]=base[13]=1.68f-.65f*input.crouch;
        left[13]=right[13]=eye[13]-.26f;
        input.holding=step>=5 && step<16;
        input.barrel=input.holding ? .517f : 0;
        if (step<=20) {
            input.fingers[1].trigger=step*.05f;
            input.fingers[0].grip=1-step*.05f;
        } else {
            input.fingers[0]=(BodyHand){.grip=step>=23 && step<=26};
            input.fingers[1]=(BodyHand){.grip=step>=22 && step<=25};
            right[14]=step==24 ? .74f : .38f;
            left[14]=step==25 ? .74f : .38f;
        }
        if (step>=30) {
            actor[14]+=.07f;
            eye[14]=base[14]=actor[14]+.12f;
            right[14]=actor[14]+.38f;
            left[14]=actor[14]+.38f;
        }
        draw(step>=30 ? 14 : 60);
        costume_pose(lit,&suit,&pose,motion.fingers,light);
        if (step>=30) for (int j=0;j<2;++j) {
            const CostumeBone *shoe=&suit.bone[j ? R_FOOT : L_FOOT];
            for (unsigned i=shoe->first;i<shoe->end;++i)
                assert(lit[i].p[1]+MEMF(SKIN+0x44)>=actor[13]-.001f);
        }
        BodyCut cut=suit.cut;
        memcpy(cut.top,pose.posed[BACK3],64);
        cut.eyeY=eye[13]-MEMF(SKIN+0x44);
        cut.eyeZ=eye[14]-MEMF(SKIN+0x48);
        for (unsigned i=cut.neck;i<cut.neckEnd;++i) lit[i].p[0]=NAN;
        unsigned total=0;
        for (unsigned i=0;i<suit.groups;++i) {
            static BodySurface surface;
            const CostumeGroup *g=&suit.group[i];
            assert(body_surface(&surface,&cut,lit,sizeof *lit,suit.count,suit.index+g->first,g->count));
            assert(surface.count && surface.count%3==0);
            total+=surface.count/3;
            for (unsigned j=0;j<surface.count;++j) {
                assert(surface.index[j]<surface.used);
                const float *p=(const float *)(surface.vertex+sizeof *lit*surface.index[j]);
                for (int k=0;k<3;++k) assert(fabsf(p[k])<1.5f);
            }
        }
        for (int h=0;h<2;++h) {
            const float *wrist=pose.posed[h ? R_HAND : L_HAND]+12;
            for (unsigned i=0;i<HAND_POINTS;++i)
                for (int k=0;k<3;++k)
                    assert(fabsf(lit[suit.hand[h]+i].p[k]-wrist[k])<.21f);
        }
        assert(total>700 && (!step || total==triangles));
        triangles=total;
        restore_body(&pose);
    }
    // A twisted blend between hand and forearm can collapse the shirt
    // cuff. Its edge distances must survive even a full turn of the hand.
    fixture();
    float span[BODY_VERTICES];
    for (int angle=0;angle<=360;angle+=5) {
        key_turn(left,-angle*.017453293f,0);
        key_turn(right,angle*.017453293f,0);
        draw(14);
        costume_pose(lit,&suit,&pose,motion.fingers,light);
        for (int side=0;side<2;++side) {
            const CostumeBone *cuff=&suit.bone[side ? R_HAND : L_HAND];
            for (unsigned i=cuff->first+1;i<cuff->end;++i) {
                float posed=0;
                for (int a=0;a<3;++a) {
                    float y=lit[i].p[a]-lit[i-1].p[a];
                    posed+=y*y;
                }
                if (!angle) span[i]=posed;
                else assert(fabsf(span[i]-posed)<.000001f);
            }
        }
        restore_body(&pose);
    }
    elbow_mesh();
    trigger_guards();
    printf("Outfit %d, %u triangles, %u groups, pose, running and sleeve checks passed\n",id,triangles,suit.groups);
}

int main(int argc,char **argv) {
    g_mem_base=(ptrdiff_t)guest;
    if (argc==2) {
        outfit(atoi(argv[1]));
        return 0;
    }
    first_draw();
    hand_shapes();
    fingers();
    turn_with_item();
    relaxed_arms();
    punches();
    shadow();
    hands();
    carrying_box();
    two_handed();
    extended_support();
    stock_grips();
    wide_grips();
    wrist_roll();
    sleeve();
    jacket();
    travel(0,.022f,0);
    travel(.019f,0,0);
    travel(0,-.07f,1);
    travel(.04f,0,1);
    travel(-.046f,.046f,1);
    travel(.054f,.045f,1);
    for (int i=0;i<3;++i) {
        int hz=(int[]){72,90,120}[i];
        run_cycle(hz,3);
        run_cycle(hz,5);
    }
    slow_down(0,1,2);
    slow_down(1,0,1.55f);
    slow_down(-.8f,.6f,1.8f);
    run_transitions();
    seated();
    jump();
    puts("First-person body checks passed");
    return 0;
}
