/* Exercise the Quest input and player tick wrappers with a mock guest on
 * Linux. No game files or headset needed. */
#include <assert.h>
#include <pthread.h>
#include "d3d8_internal.h"
const char *SDL_AndroidGetExternalStoragePath(void);
void *SDL_AndroidGetJNIEnv(void);
void *SDL_AndroidGetActivity(void);
#include "../native/quest.c"
#include "../../runtime/pad_controls.c"

// The scene wrapper also accesses LS3D's LOD factor at 0x100bfcf0.
// Keep this in zero-initialized storage so Linux only backs touched pages.
static uint8_t guest[0x100c0000];
ptrdiff_t g_mem_base;
uint32_t g_eax, g_ecx, g_esi, g_esp;
enum { MISSION = 0x1000, GAME = 0x2000, PLAYER = 0x6000, CAM = 0x8000, MODEL = 0xa000 };
enum { CARGO_MESH = 0x1d000 };

static unsigned jumps, changes, doubleTap, glassHits;
static unsigned jumpPose, jumpSelector, starts;
static unsigned motionMs, modelMs;
static int switchItem;
static uint8_t hitFlag;
static float healthLoss;
static float meleeDamage;
static unsigned sprays;
void __real_recomp_game_00412140(void) { sprays++; g_esp += 0x18; }
void __real_recomp_game_00444D20(void) { starts++; g_esp += 8; }
void __real_recomp_game_0040F1B0(void) {
    motionMs += MEM32(g_esp + 4);
    g_esp += 8;
}
void __real_recomp_game_005762A0(void) {
    hitFlag = MEM8(g_ecx + 0x720);
    meleeDamage = MEMF(g_esp+0x14);
    MEMF(g_ecx + 0x644) -= healthLoss;
    MEM8(g_ecx + 0x1e5) = 0; // A hit lowers the weapon even without a flinch.
    g_ecx = 0;
    g_esp += 0x24;
}
void __real_recomp_game_00586190(void) {
    jumps++;
    jumpSelector = MEM32(g_ecx + 0x70) & 0x1ff;
    if (jumpPose) {
        MEM32(g_ecx + 0x70) = jumpPose;
        MEM32(g_ecx + 0x40c) = jumpPose == 0x61 ? 11 : 4;
        if (jumpPose == 0x61) MEMF(g_ecx + 0x424) = 6.f;
        g_ecx = 0;
    }
    g_esp += 4;
}
static float tickCamera[16], tickGun[16];
static uint8_t tickFreeAngle;
void __real_recomp_game_005937B0(void) {
    doubleTap = MEM32(g_ecx + 0xae4);
    tickFreeAngle = MEM8(g_ecx + 0x1ed);
    memcpy(tickCamera,hle_ptr(CAM+0x10),sizeof tickCamera);
    uint32_t gun = MEM32(PLAYER+0x564);
    if (gun) memcpy(tickGun,hle_ptr(gun+0x10),sizeof tickGun);
    if (switchItem) {
        MEM8(g_ecx + 0x230) = 1;
        MEM32(g_ecx + 0x1f0) = 0x6368e8;
        g_ecx = 0; // The guest does not preserve thiscall's receiver.
    }
}
void __real_recomp_game_004F0620(void) {}

static int profile_applied;
void recomp_game_00607A60_orig(void) {
    uint32_t table=g_ecx+0x1f4;
    assert(MEM16(BIND(table,C_FIRE)+4)==DEV_NONE);
    assert(MEM16(BIND(table,C_FIRE+SECOND)+6)==BTN(B_RT));
    assert(MEM16(BIND(table,C_SNIPER)+6)==BTN(B_LT));
    assert(MEM16(BIND(table,C_ACTION)+4)==2);
    assert(MEM16(BIND(table,C_ACTION+SECOND)+6)==BTN(B_Y));
    assert(default_axis(table,C_ACCELERATE,AX_RT,HALF_POS));
    assert(default_axis(table,C_BRAKE,AX_LT,HALF_POS));
    profile_applied++;
}

static void touch_profile(void) {
    g_ecx=0x13000;
    uint32_t table=g_ecx+0x1f4;
    set(table,&(pad_bind){C_FIRE,BTN(B_B),0});
    set(table,&(pad_bind){C_FIRE+SECOND,BTN(B_Y),0});
    set(table,&(pad_bind){C_ACCELERATE+SECOND,AX_LY,HALF_NEG});
    MEM16(BIND(table,C_ACTION)+4)=2;
    uint8_t saved[NUM*12];
    memcpy(saved,hle_ptr(table),sizeof saved);
    fam_native_apply_controls();
    assert(profile_applied==1 && !memcmp(saved,hle_ptr(table),sizeof saved));
}

static void contact_loop(void);
static unsigned contactTicks;
uint32_t hle_call_guest(uint32_t addr, int n, const uint32_t *args) {
    if (addr==0x1001c7d0 && g_ecx==CARGO_MESH) {
        // Resolve Box02 only when requested, using the current crate pose.
        const float *root=hle_ptr(MEM32(g_ecx+0x120)+0x10), *local=hle_ptr(g_ecx+0x50);
        float *world=hle_ptr(g_ecx+0x10);
        for (int col=0;col<16;col+=4) for (int j=0;j<4;++j)
            world[col+j]=root[j]*local[col]+root[4+j]*local[col+1]+
                         root[8+j]*local[col+2]+root[12+j]*local[col+3];
        MEM32(g_ecx+0xac)|=0x20;
        return 0;
    }
    if (addr==0x570c6d) {
        assert(n==43 && g_esi==PLAYER && MEM8(PLAYER+0x5e0)==1);
        if (!swing.strike.side && swing.kind!=ITEM_FISTS) {
            assert(!MEM16(PLAYER+0x4a0) && MEM32(PLAYER+0x59c)==2);
            assert(MEM32(PLAYER+0x5a0)==MEM32(PLAYER+0x570));
            assert(MEM32(PLAYER+0x5a4)==MEM32(PLAYER+0x56c));
        }
        uint32_t sp=g_esp, ecx=g_ecx, eax=g_eax, esi=g_esi;
        g_esp-=4*(n+1);
        memcpy(hle_ptr(g_esp+4),args,n*4);
        contactTicks++;
        contact_loop();
        assert(g_esp==sp);
        g_ecx=ecx;
        g_eax=eax;
        g_esi=esi;
        return 0;
    }
    if (addr == 0x5d5920) {
        assert(n==6);
        // A curved sweep uses a nested call with the same output buffers.
        uint32_t esp=g_esp, eax=g_eax;
        g_esp-=28;
        memcpy(hle_ptr(g_esp+4),args,24);
        __wrap_recomp_game_005D5920();
        assert(g_esp==esp);
        uint32_t result=g_eax;
        g_eax=eax;
        return result;
    } else if (addr == 0x10123450) {
        assert(n == 2 && args[0] == MODEL && args[1]);
        modelMs += args[1];
    } else if (addr == 0x40e890) {
        assert(g_ecx == PLAYER + 0xbc && n == 2);
        MEM32(args[0]) = 0;
        MEM32(args[1]) = jumpPose == 0x68 ? 1000 : 1600;
    } else if (addr == 0x57ec20) {
        assert(g_ecx == PLAYER && n == 0 && MEM8(PLAYER + 0x230));
        changes++;
        MEM8(PLAYER + 0x230) = MEM8(PLAYER + 0x1e5) = 0;
        MEM32(PLAYER + 0x1e8) = switchItem;
    } else if (addr == 0x57f830) {
        assert(g_ecx == PLAYER && n == 1);
        MEM8(PLAYER + 0x1e5) = args[0];
    } else if (addr == 0x4d6670) {
        assert(g_ecx == MEM32(GAME+0x58)+0x70 && n == 2 && args[0] == 1);
        assert(MEMF(args[1]) == -1);
        uint32_t part = MEM32(g_ecx+0x218) + args[0]*0x34;
        assert(MEM8(part+0xe)&2);
        if (!MEMF(part+0x20)) MEM8(part+0xe) |= 1;
        glassHits++;
    }
    return 0;
}
static enum TouchMode mode = TOUCH_FOOT;
enum TouchMode fam_touch_mode(void) { return mode; }
int fam_cutscene_playing(void) { return 0; }

static unsigned drawnFlare;
void __real_recomp_ls3df_10009890(void) {
    drawnFlare = quest_flare_count();
    g_esp += 12;
}

static unsigned draw_flare(unsigned count) {
    const uint32_t node = 0x18000;
    MEM32(node+0x264) = count;
    g_esp = 0x4000;
    MEM32(g_esp+4) = node;
    drawnFlare = 0;
    __wrap_recomp_ls3df_10009890();
    assert(g_esp == 0x400c && !quest_flare_count());
    return drawnFlare;
}

static void lens_flares(void) {
    // The sun uses eight sprites. A lamp has only one local glow.
    display.lens_flare = 1;
    assert(draw_flare(8) == 8 && draw_flare(1) == 1);
    display_reset(&display);
    assert(draw_flare(8) == 0 && draw_flare(1) == 1);
}

enum { BOX = 0x15000, PAGE = 0x16000, PAGE_MODEL = 0x16200,
       PAGE_TWO = 0x16400, PAGE_THREE = 0x16800,
       ROOM_CHAIR = 0x17000, PROP_CHAIR = 0x17400,
       PICKUP_PROP = 0x25000, WEAPON = 0x25400, GRIP = 0x25800, SECONDARY = 0x25c00 };
static const char *boxName, *pageName;
static const char *propName, *pickupName;
uint32_t fam_find_frame(const char *name) {
    if (pickupName && !strcmp(name,pickupName)) return PICKUP_PROP;
    if (!strcmp(name,"@zidle02")) return ROOM_CHAIR;
    if (propName && !strcmp(name,propName)) return PROP_CHAIR;
    if (boxName && !strcmp(name,boxName)) return BOX;
    if (pageName && !strcmp(name,pageName)) return PAGE;
    if (!strcmp(name,"FMVnoviny_slozene4.Base")) return PAGE_TWO;
    if (!strcmp(name,"FMVnoviny_slozene2.Base")) return PAGE_THREE;
    return 0;
}

static uint32_t roomFlags, propFlags, actorFlags;
static uint32_t drawnWeapon, drawnSecondary, drawnItem, drawnProp, drawnBody;
static float drawnPosition[3];
void __real_recomp_ls3df_10062030(void) {
    actorFlags = MEM32(MODEL+0xac);
    // LS3D clears the in-view and clip flags even on skipped frames.
    MEM32(MODEL+0xac) &= ~0x210000u;
    roomFlags = MEM32(ROOM_CHAIR+0xac);
    propFlags = MEM32(PROP_CHAIR+0xac);
    drawnWeapon = MEM32(WEAPON+0xac);
    drawnSecondary = MEM32(SECONDARY+0xac);
    drawnItem = quest_held_model();
    drawnBody = quest_body_visual();
    drawnProp = MEM32(PICKUP_PROP+0xac);
    memcpy(drawnPosition,hle_ptr(PICKUP_PROP+0x40),sizeof drawnPosition);
}

static void actor_shadow(void) {
    uint32_t saved = MEM32(MODEL+0xac);
    mode = TOUCH_FOOT;
    // Only the camera traversal skips the actor. Preserve a pre-existing
    // skip flag and never switch on an actor that the game turned off.
    const uint32_t flags[] = {0x21, 0x08000021, 0x20, 0x210021};
    for (unsigned i=0; i<SDL_arraysize(flags); ++i) {
        MEM32(MODEL+0xac) = flags[i];
        render_hidden_actor(MODEL);
        assert(actorFlags == (flags[i] | 0x08000000));
        assert(MEM32(MODEL+0xac) == (flags[i] & ~0x210000u));
    }
    mode = TOUCH_CAR;
    MEM32(MODEL+0xac) = saved;
    render_hidden_actor(MODEL);
    assert(actorFlags == (saved & ~1u) && MEM32(MODEL+0xac) == saved);
    mode = TOUCH_FOOT;
}

static void armory_chair(void) {
    float camera[16];
    fam_mat_identity(camera);
    // In 15c the animated chair is offset from the room chair. 03b
    // uses a different prop with an uppercase prefix.
    MEMF(ROOM_CHAIR+0x40) = -1751.159f;
    MEMF(PROP_CHAIR+0x40) = -1750.893f;
    const char *names[] = {"fmv@zidle02", "FMV@zidle02", NULL};
    for (unsigned i=0; i<3; ++i) {
        propName = names[i];
        for (unsigned flags=0; flags<4; ++flags) {
            uint32_t room = 0x6000017c | (flags & 1);
            uint32_t prop = 0x2000017c | (flags >> 1);
            MEM32(ROOM_CHAIR+0xac) = room;
            MEM32(PROP_CHAIR+0xac) = prop;
            render_cutscene(camera);
            assert(roomFlags == (i==0 && (prop&1) ? room & ~1u : room));
            assert(propFlags == prop);
            assert(MEM32(ROOM_CHAIR+0xac) == room);
        }
    }
}

// Capture what the renderer sends to the IK solver, tested in body.c.
static enum BodyGrip bodyGrip;
static float bodyBase[16], palms[2][16];
void pose_body(BodyPose *body, BodyMotion *motion, uint32_t player, const BodyInput *input) {
    assert(player==PLAYER && motion==&bodyMotion);
    body->skin=MEM32(player+0xab4);
    bodyGrip=input->holding;
    memcpy(bodyBase,input->base,sizeof bodyBase);
    memset(palms,0,sizeof palms);
    if (input->left) memcpy(palms[0],input->left,sizeof palms[0]);
    if (input->right) memcpy(palms[1],input->right,sizeof palms[1]);
}
void restore_body(const BodyPose *body) { assert(body->skin==drawnBody); }
const float *quest_select_wheel(const char *family, uint32_t node) { abort(); }
void driver_grip(DriverGrip *grip, uint32_t player, const float actor[16],
                 const float wheel[16], const float rim[16]) { abort(); }
void restore_grip(const DriverGrip *grip) { assert(!grip->skin); }

// Exercise the scene wrapper too. It used to skip walking_body entirely
// while hiding the original actor and submitting the crate on its own.
static void cargo_draw(const float actor[16], uint32_t expectedItem) {
    const uint32_t scene=0x30000, skin=0x31000;
    g_esp=0x4000;
    MEM32(g_esp+8)=scene;
    MEM32(scene+0x17c)=CAM;
    MEM32(CAM+0x110)=3;
    MEM32(PLAYER+0xab4)=skin;
    memcpy(hle_ptr(MODEL+0x10),actor,16*sizeof(float));
    memcpy(hle_ptr(PLAYER+0x30),actor+8,3*sizeof(float));
    tracked=yaw_origin(identity,-bodyYaw);
    __wrap_recomp_ls3df_10062030();
    assert(drawnBody==(thirdPerson ? 0 : skin) && drawnItem==expectedItem);
    assert(!!(actorFlags&0x08000000)==!thirdPerson);
    assert(!quest_body_visual() && !quest_held_model());
    MEM32(PLAYER+0xab4)=MEM32(CAM+0x110)=0;
}

static void port_cargo(void) {
    const uint32_t handNode=0x1b000, crate=0x1c000, mesh=CARGO_MESH;
    const uint32_t slot=GAME+0x2ea0, list=0x1e000, dest=0x1e100, truck=0x1e400;
    for (int i=0; i<2; ++i) {
        views[i].pose=identity;
        views[i].pose.position.x=i ? .032f : -.032f;
        views[i].fov=(XrFovf){-.8f,.8f,.8f,-.8f};
    }
    float actor[16], camera[16], original[16];
    fam_mat_identity(actor);
    fam_mat_identity(camera);
    camera[13]=1.68f;
    camera[14]=.12f;
    fam_mat_identity(original);
    original[12]=.33f; original[13]=1.16f; original[14]=.35f;
    memcpy(hle_ptr(crate+0x10),original,sizeof original);
    MEM32(PLAYER+0x56c)=handNode;
    MEM32(PLAYER+0x6f8)=crate;
    MEM32(crate+0x120)=handNode;
    MEM32(crate+0xac)=MEM32(mesh+0xac)=0x121;
    MEM32(crate+0x124)=mesh;
    MEM32(mesh+0x120)=crate;
    MEMF(crate+0xc8)=-.34f;
    MEMF(crate+0xcc)=.265f;
    MEMF(crate+0xd0)=-.047f;
    assert(carried_box(PLAYER)==crate);
    HeldModel box=place_box(crate,actor,camera[13]);
    assert(box.root==crate && !box.barrel && !(MEM32(mesh+0xac)&0x120));
    assert(fabsf(MEMF(crate+0x40)-.34f)<.001f);
    assert(fabsf(MEMF(crate+0x44)-.855f)<.001f);
    assert(fabsf(MEMF(crate+0x48)-.797f)<.001f);
    float neutral[16];
    memcpy(neutral,hle_ptr(crate+0x10),sizeof neutral);
    restore_item(box);
    assert(!memcmp(hle_ptr(crate+0x10),original,sizeof original));
    cargo_draw(actor,crate);
    assert(bodyGrip==BODY_FREE); // Still draw while the mesh loads.

    // The game rotates both Tommy and the attached mesh with physical
    // yaw. Only walking and stick turning should move the rendered load.
    MEM32(mesh+0x110)=1;
    const float bounds[]={-.601235f,-.018406f,-.184190f,-.061235f,.521594f,.365983f};
    memcpy(hle_ptr(mesh+0xb0),bounds,sizeof bounds);
    hand=leftHand=identity;
    leftHand.position.x=-.2f;
    hand.position.x=.3f;
    const float turns[][2]={{1.2f,0},{-.6f,0},{.8f,.785398f},{-2.9f,-.3f}};
    for (unsigned n=0; n<SDL_arraysize(turns); ++n) {
        bodyYaw=turns[n][0];
        float stick=turns[n][1], walking[16], native[16], expected[16];
        memcpy(walking,actor,sizeof walking);
        walking[12]=6; walking[13]=-4; walking[14]=-7;
        memcpy(native,original,sizeof native);
        memcpy(expected,neutral,sizeof expected);
        for (int i=0; i<16; i+=4) {
            if (i<12) turn_player(walking+i,bodyYaw+stick);
            turn_player(native+i,bodyYaw+stick);
            turn_player(expected+i,stick);
        }
        for (int i=12; i<15; ++i) {
            native[i]+=walking[i];
            expected[i]+=walking[i];
        }
        memcpy(hle_ptr(crate+0x10),native,sizeof native);
        box=place_box(crate,walking,camera[13]);
        for (int i=0; i<16; ++i)
            assert(fabsf(MEMF(crate+0x10+4*i)-expected[i])<.0001f);
        restore_item(box);

        // Box02 has its own axes, scale and off-centre pivot.
        float scale=n%2 ? .97f : 1.02f;
        float *local=hle_ptr(mesh+0x50);
        fam_mat_identity(local);
        for (int i=0;i<12;i+=4) turn_player(local+i,.05f);
        for (int i=0;i<12;++i) local[i]*=scale;
        MEM32(mesh+0xac)|=0x60;
        leftTracked=handTracked=n%2;
        cargo_draw(walking,crate);
        assert(bodyGrip==BODY_BOX);
        const float *visual=hle_ptr(mesh+0x10);
        float axes[12];
        memcpy(axes,expected,sizeof axes);
        for (int i=0;i<12;i+=4) turn_player(axes+i,.05f);
        for (int i=0;i<12;++i) {
            assert(fabsf(bodyBase[i]-expected[i])<.0001f);
            for (int side=0;side<2;++side) assert(fabsf(palms[side][i]-axes[i])<.0001f);
        }
        for (int side=0;side<2;++side) {
            float delta[3];
            for (int i=0;i<3;++i) delta[i]=palms[side][12+i]-expected[12+i];
            float x=scale*bounds[3*side]+(side ? .018f : -.018f);
            assert(fabsf(dot3(delta,axes)-x)<.0001f);
            assert(fabsf(dot3(delta,axes+4)-scale*.251594f)<.0001f);
            assert(fabsf(dot3(delta,axes+8)-scale*bounds[2]+.051f)<.0001f);
        }
        for (int i=12;i<15;++i) assert(fabsf(visual[i]-expected[i])<.0001f);
        assert(!(MEM32(mesh+0xac)&0x20));
        assert(!memcmp(hle_ptr(crate+0x10),native,sizeof native));
    }
    bodyYaw=0;
    thirdPerson=1;
    cargo_draw(actor,0); // The original actor hierarchy owns both in third person.
    thirdPerson=0;
    MEM32(crate+0x120)=slot;
    assert(!carried_box(PLAYER)); // Reparented before the carry pointer clears.
    leftTracked=handTracked=1;
    cargo_draw(actor,0);
    assert(bodyGrip==BODY_FREE);
    assert(palms[0][12]==leftHand.position.x && palms[1][12]==hand.position.x);
    leftTracked=handTracked=0;
    hand=leftHand=identity;
    MEM32(PLAYER+0x56c)=MEM32(PLAYER+0x6f8)=0;
    assert(!carried_box(PLAYER));

    tracked=identity;
    MEM32(GAME+0x29f0)=list;
    MEM32(GAME+0x29f4)=list+4;
    MEM32(slot+0x2c)=2011;
    MEMF(slot+0xc)=1;
    MEMF(slot+8)=3.75f;
    assert(cargo_hint(GAME,crate,actor,camera)==CARGO_NONE);
    MEM32(list)=slot;
    // DEST12 points at the grip. Centre the arrow where bedna8 actually
    // lands in the truck, even though the marker itself has extra roll.
    MEM32(slot+0x18)=dest;
    MEM32(dest+0x120)=truck;
    MEM32(truck+0xac)=0x21;
    float *bed=hle_ptr(truck+0x10);
    fam_mat_identity(bed);
    MEMF(dest+0x70)=.025316f;
    MEMF(dest+0x74)=-.537721f;
    MEMF(dest+0x78)=.842743f;
    for (int i=0; i<3; ++i) MEMF(crate+0x90+4*i)=.95184f;
    MEMF(slot)=.32042f;
    assert(cargo_hint(GAME,crate,actor,camera)==CARGO_DOWN);
    for (int i=0; i<2; ++i) {
        float depth=3.75f+.10767f-camera[14];
        float x=cargoRect[i][0]*depth*tanf(.8f)+views[i].pose.position.x;
        assert(fabsf(x)<.001f);
    }
    // A half turn of the truck reverses the offset in world space.
    bed[0]=bed[10]=-1;
    MEMF(slot)=-.32042f;
    assert(cargo_hint(GAME,crate,actor,camera)==CARGO_DOWN);
    assert(fabsf(cargoRect[0][0]+cargoRect[1][0])<.001f);
    MEMF(slot)=-4;
    assert(cargo_hint(GAME,crate,actor,camera)==CARGO_LEFT);
    MEMF(slot)=4;
    assert(cargo_hint(GAME,crate,actor,camera)==CARGO_RIGHT);
    MEMF(slot)=0;
    MEMF(slot+8)=1.81f;
    camera[14]=.5f; // Leaning over the crate doesn't move the action probe.
    assert(cargo_hint(GAME,crate,actor,camera)==CARGO_DOWN);
    MEMF(slot+8)=1.79f;
    assert(cargo_hint(GAME,crate,actor,camera)==CARGO_PLACE);
    MEMF(slot+4)=-.7f;
    assert(cargo_hint(GAME,crate,actor,camera)!=CARGO_PLACE);
    MEM32(GAME+0x29f0)=MEM32(GAME+0x29f4)=0;
    memset(hle_ptr(slot),0,0x38);
}

static void paper_arrivals(const float camera[16]) {
    // Offsets of the waiting models from the first paper in record15a.
    float papers[2][16];
    uint32_t second = PAGE_TWO + 0x200, third = PAGE_THREE + 0x200;
    for (int i=0; i<2; ++i) {
        uint32_t page = i ? PAGE_THREE : PAGE_TWO, model = i ? third : second;
        MEM32(page+0x110) = 1;
        MEM32(page+0x120) = model;
        MEM32(page+0xac) = MEM32(model+0xac) = 0x21;
        MEMF(model+0x40) = i ? .277f : .347f;
        MEMF(model+0x48) = i ? -.407f : -.024f;
        fam_mat_identity(papers[i]);
        papers[i][12] = 11.f+i;
        memcpy(hle_ptr(page+0x10),papers[i],sizeof papers[i]);
    }
    Newspapers set = newspaper_scene(camera);
    assert(set.count == 3);
    newspapers = &set;
    assert(quest_hide_newspaper_draw(papers[0],0) && quest_hide_newspaper_draw(papers[1],0));
    // Only the model moves onto the stack. The visual can still be spinning.
    MEMF(second+0x40) = .007f;
    MEMF(second+0x48) = .001f;
    assert(!quest_hide_newspaper_draw(papers[0],0) && quest_hide_newspaper_draw(papers[1],0));
    MEMF(third+0x40) = -.002f;
    MEMF(third+0x44) = .035f;
    MEMF(third+0x48) = .003f;
    assert(!quest_hide_newspaper_draw(papers[0],0) && !quest_hide_newspaper_draw(papers[1],0));
    newspapers = NULL;
}

static void newspaper_cuts(void) {
    // Camera offsets from Box-cerny in 15a, i04 and 20x.
    static const struct {
        const char *box, *page;
        float scale, offset[3];
    } cases[] = {
        {"FMVBox-cerny", "FMVnoviny_slozene5.Base", .34121f, {-.873f,.867f,.933f}},
        {"FMV Box-cerny", "FMV nov_I4.Base", 1, {-1.884f,.781f,4.245f}},
        {"FMV Box-cerny", "FMV noviny_4.Base", 1, {-3.2f,1.84f,4.89f}}
    };
    float camera[16], room[16], page[16];
    fam_mat_identity(camera);
    fam_mat_identity(room);
    fam_mat_identity(page);
    MEM32(PAGE+0x110)=1;
    MEM32(PAGE+0x120)=PAGE_MODEL;
    for (unsigned i=0; i<sizeof cases/sizeof *cases; ++i) {
        boxName=cases[i].box;
        pageName=cases[i].page;
        MEM32(BOX+0xac)=0x21;
        MEMF(BOX+0x10)=cases[i].scale;
        memcpy(camera+12,cases[i].offset,sizeof cases[i].offset);
        if (!i) paper_arrivals(camera);
        Newspapers set=newspaper_scene(camera);
        newspapers=&set;
        assert(quest_newspaper_shot());
        // A page waiting to appear can have the sky's identity matrix.
        memcpy(hle_ptr(PAGE+0x10),room,sizeof room);
        MEM32(PAGE+0xac)=0x21;
        MEM32(PAGE_MODEL+0xac)=0;
        assert(quest_hide_newspaper_draw(room,0));
        MEM32(PAGE_MODEL+0xac)=1;
        MEM32(PAGE+0xac)=1;
        assert(quest_hide_newspaper_draw(room,0));
        // The engine updates the animated page after the camera hook.
        MEM32(PAGE+0xac)=0x21;
        MEMF(PAGE+0x40)=page[12]=10.f+i;
        assert(!quest_hide_newspaper_draw(page,0) && quest_hide_newspaper_draw(room,0));
        assert(quest_hide_newspaper_draw(page,1)); // Screen-space glow, stale world matrix.
        // The cutscene stays active while the menu takes over the panel.
        MEM32(0x6bd890)=0x19000;
        set=newspaper_scene(camera);
        assert(quest_newspaper_shot() && !quest_hide_newspaper_draw(page,1));
        assert(quest_hide_newspaper_draw(page,0) && quest_hide_newspaper_draw(room,0));
        MEM32(0x6bd890)=0;
        set=newspaper_scene(camera);
        assert(!quest_hide_newspaper_draw(page,0) && quest_hide_newspaper_draw(room,0));
        if (!i) MEM32(BOX+0xac)&=~1u;
        else camera[14]+=12;
        set=newspaper_scene(camera);
        assert(!quest_newspaper_shot());
        assert(quest_hide_newspaper_draw(page,0) && !quest_hide_newspaper_draw(room,0));
        newspapers=NULL;
        assert(!quest_hide_newspaper_draw(page,0));
    }
    boxName=NULL;
    assert(!newspaper_scene(camera).count);
    pageName=NULL;
}

static uint32_t drawnFade, drawnFlags;
static uint8_t drawnSubtitles;
void __real_recomp_game_005FB060(void) {
    drawnFade = MEM32(g_ecx + 0x4478);
    drawnFlags = MEM32(g_ecx + 0x40a4);
    drawnSubtitles = MEM8(0x6d4b47);
}

static void dialogue_subtitles(void) {
    const uint32_t hud=0x6bf980, flags=hud+0x40a4;
    for (int vr=0; vr<=1; ++vr) {
        stereo=vr;
        for (int on=0; on<=1; ++on) {
            display.subtitles=on;
            MEM8(0x6d4b47)=!on; // Simulate a PC profile with the opposite choice.
            MEM32(flags)=0x4000;
            g_ecx=hud;
            __wrap_recomp_game_005FB060();
            assert(drawnSubtitles==on && drawnFlags==(vr ? 0 : 0x4000));
            assert(MEM8(0x6d4b47)==!on && MEM32(flags)==0x4000);
        }
    }
    display.subtitles=0;
    MEM32(flags)=0;
}

static uint32_t draw_fade(unsigned skipped, int darkening, uint32_t color) {
    g_ecx = 0x6bf980;
    MEM32(MISSION + 0x78) = skipped;
    MEM32(g_ecx + 0x40a4) = 0x8000;
    MEM8(g_ecx + 0x447c) = darkening;
    MEM32(g_ecx + 0x4478) = color;
    __wrap_recomp_game_005FB060();
    assert(MEM32(g_ecx + 0x4478) == color);
    return drawnFade;
}

static void checkpoint_fade(void) {
    // 11-05. The hidden draws finish before the car disappears. Tommy
    // is on foot one tick before the script switches to the opening view.
    mode = TOUCH_CAR;
    assert(draw_fade(10, 1, 0) == 0xff000000);
    assert(draw_fade(0, 1, 0x3a000000) == 0xff000000);
    mode = TOUCH_FOOT;
    assert(draw_fade(0, 1, 0xd6000000) == 0xff000000);
    assert(draw_fade(0, 0, 0xef000000) == 0xef000000);
    // Later fades, a genuine driving start and an on-foot start.
    mode = TOUCH_CAR;
    assert(draw_fade(0, 1, 0x20000000) == 0x20000000);
    assert(draw_fade(10, 0, 0xe0000000) == 0xe0000000);
    mode = TOUCH_FOOT;
    assert(draw_fade(10, 1, 0x10000000) == 0x10000000);
    MEM32(g_ecx + 0x40a4) = 0;
}

// Run the real queue. Simulate an EGL transfer failure first, then a
// successful transfer of the same pbuffer and context to a different thread.
fam_device g_dev;
void (GL_APIENTRY *fam_glDrawRangeElementsBaseVertex)(GLenum, GLuint, GLuint, GLsizei, GLenum, const void *, GLint);
unsigned fam_bound_array_buffer(void) { return 0; }
unsigned fam_bound_element_buffer(void) { return 0; }
int fam_config_int(const char *key, int def) { return def; }
void *SDL_GL_GetProcAddress(const char *name) { return (void *)abort; }
static pthread_t gameThread;
static int rejectBind, detached;
static _Thread_local int onGL;
EGLDisplay eglGetCurrentDisplay(void) { return (EGLDisplay)1; }
EGLContext eglGetCurrentContext(void) { return (EGLContext)2; }
EGLSurface eglGetCurrentSurface(EGLint which) { return (EGLSurface)3; }
EGLint eglGetError(void) { return EGL_BAD_ACCESS; }
EGLBoolean eglMakeCurrent(EGLDisplay d, EGLSurface draw, EGLSurface read, EGLContext ctx) {
    assert(d == eglGetCurrentDisplay() && draw == read);
    int game = pthread_equal(gameThread, pthread_self());
    if (ctx == EGL_NO_CONTEXT) {
        assert(game && !detached && draw == EGL_NO_SURFACE);
        detached = 1;
        return EGL_TRUE;
    }
    assert(detached && draw == eglGetCurrentSurface(EGL_DRAW) && ctx == eglGetCurrentContext());
    if (!game && rejectBind) return EGL_FALSE;
    assert(game == rejectBind);
    detached = 0;
    onGL = !game;
    return EGL_TRUE;
}

static int sequence;
static void queued_draw(const void *arg) {
    assert(onGL && *(const int *)arg == sequence);
    ++sequence;
}
static int check_draws(void *arg) {
    assert(onGL == !rejectBind && !detached);
    return sequence;
}
static void start_renderer(void) {
    gameThread = pthread_self();
    rejectBind = 1;
    fam_glt_start();
    assert(fam_glt_call(check_draws, NULL) == 0);
    rejectBind = 0;
    fam_glt_start();
    for (int i=0; i<1024; ++i) fam_glt_post(queued_draw, &i, sizeof i);
    assert(fam_glt_call(check_draws, NULL) == 1024);
}

static int r3;
static XrVector2f leftStick, rightStick;
static Sint16 padRightX,padFire;
static int stickActive = 1;
static XrResult syncResult = XR_SUCCESS;
static int hiddenFrames, emptyFrames, pumping, insideFrame, imageHeld;
static const XrSessionState *afterHidden;
static XrSpaceLocationFlags aimFlags, leftFlags;
static XrPosef headPose;
static XrSpaceLocationFlags headFlags;
static XrEventDataReferenceSpaceChangePending change;
static const XrSessionState *sessionEvents;
Uint32 SDL_GetTicks(void) { return frame.predictedDisplayTime / 1000000; }
void SDL_PumpEvents(void) { assert(!onGL); ++pumping; }
void SDL_FlushEvents(Uint32 min, Uint32 max) {}
SDL_bool SDL_HasEvent(Uint32 event) { return SDL_FALSE; }
int SDL_JoystickSetVirtualButton(SDL_Joystick *j, int key, Uint8 value) { return 0; }
int SDL_JoystickSetVirtualAxis(SDL_Joystick *j, int axis, Sint16 value) {
    if (axis == SDL_CONTROLLER_AXIS_RIGHTX) padRightX = value;
    if (axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) padFire = value;
    return 0;
}
XrResult xrSyncActions(XrSession s, const XrActionsSyncInfo *info) {
    assert(!onGL && frame.shouldRender);
    return syncResult;
}
XrResult xrGetActionStateBoolean(XrSession s, const XrActionStateGetInfo *info, XrActionStateBoolean *v) {
    v->isActive = 1;
    v->currentState = info->action == actions[R3] && r3;
    return XR_SUCCESS;
}
static float analog[4];
XrResult xrGetActionStateFloat(XrSession s, const XrActionStateGetInfo *info, XrActionStateFloat *v) {
    for (int i=LT;i<=RG;++i) if (info->action==actions[i]) {
        v->isActive=1;
        v->currentState=analog[i-LT];
    }
    return XR_SUCCESS;
}
XrResult xrGetActionStateVector2f(XrSession s, const XrActionStateGetInfo *info, XrActionStateVector2f *v) {
    if (info->action == actions[RS]) {
        v->isActive = stickActive;
        v->currentState = rightStick;
    } else if (info->action == actions[LS]) {
        v->isActive = 1;
        v->currentState = leftStick;
    }
    return XR_SUCCESS;
}
XrResult xrGetActionStatePose(XrSession s, const XrActionStateGetInfo *info, XrActionStatePose *v) {
    assert(info->action == actions[Aim] || info->action == actions[LeftAim]);
    v->isActive = 1;
    return XR_SUCCESS;
}

static QuestPulse pulse;
static unsigned applied, stopped;
static int hitSide=-1;
QuestPulse quest_haptics(uint32_t now) { return pulse; }
void quest_cancel_haptics(void) { pulse = (QuestPulse){0}; }
XrResult xrApplyHapticFeedback(XrSession s, const XrHapticActionInfo *info, const XrHapticBaseHeader *v) {
    assert(s == session && state == XR_SESSION_STATE_FOCUSED);
    assert(info->action == actions[LeftHaptic + (hitSide>=0 ? hitSide : applied%2)]);
    QuestPulse expected=hitSide>=0 ? hitPulse[hitSide] : pulse;
    const XrHapticVibration *h = (const XrHapticVibration *)v;
    assert(h->type == XR_TYPE_HAPTIC_VIBRATION && h->amplitude == expected.amplitude);
    assert(h->duration == (XrDuration)(expected.end_ms - SDL_GetTicks()) * 1000000);
    applied++;
    return XR_SUCCESS;
}
XrResult xrStopHapticFeedback(XrSession s, const XrHapticActionInfo *info) {
    assert(s == session && info->action == actions[LeftHaptic + (hitSide>=0 ? hitSide : stopped%2)]);
    stopped++;
    return XR_SUCCESS;
}

static void touch_haptics(void) {
    mode = TOUCH_FOOT;
    pulse = (QuestPulse){.5f, SDL_GetTicks() + 80};
    input();
    frame.predictedDisplayTime += 14000000;
    input();
    assert(applied == 2 && !stopped);
    pulse.amplitude = .75f;
    input();
    assert(applied == 4);
    mode = TOUCH_MENU;
    input();
    assert(stopped == 2 && !pulse.amplitude);
    mode = TOUCH_CAR;
    pulse = (QuestPulse){1, SDL_GetTicks() + 300};
    input();
    syncResult = XR_SESSION_NOT_FOCUSED;
    input();
    syncResult = XR_SUCCESS;
    input();
    assert(applied == 6 && stopped == 4 && !pulse.amplitude);
    mode = TOUCH_FOOT;
}
XrResult xrLocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation *loc) {
    loc->pose = space == head ? headPose : identity;
    loc->locationFlags = space == head ? headFlags : aimFlags;
    if (space==leftAim) {
        loc->pose.position.x=-.25f;
        loc->locationFlags=leftFlags;
    }
    return XR_SUCCESS;
}

TouchLayout layouts[LAYOUT_COUNT]={DEFAULT_LAYOUT,DEFAULT_LAYOUT};
TouchCapture capture_button;
void layout_finish(int key) { assert(0); }
QuestDisplay display;
void display_save(void) {}
void display_labels(void) {}
void layout_labels(void) {}
void fam_update_output_rect(void) {}
int fam_in_game(void) { return 1; }
int fam_menu_focus(MenuFocus *focus) { return 0; }
XrResult xrPollEvent(XrInstance h, XrEventDataBuffer *e) {
    if (sessionEvents && *sessionEvents) {
        XrEventDataSessionStateChanged event = {XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED,
            .session=session, .state=*sessionEvents++};
        memcpy(e, &event, sizeof event);
        return XR_SUCCESS;
    }
    if (!change.type) return XR_EVENT_UNAVAILABLE;
    memcpy(e, &change, sizeof change);
    change.type = 0;
    return XR_SUCCESS;
}
XrResult xrBeginSession(XrSession s, const XrSessionBeginInfo *info) { return XR_SUCCESS; }
XrResult xrEndSession(XrSession s) {
    assert(!insideFrame && !imageHeld);
    return XR_SUCCESS;
}
static XrTime nextTime;
XrResult xrWaitFrame(XrSession s, const XrFrameWaitInfo *info, XrFrameState *f) {
    assert(onGL && !insideFrame && running);
    f->predictedDisplayTime = nextTime;
    f->predictedDisplayPeriod = 14000000;
    nextTime += f->predictedDisplayPeriod;
    f->shouldRender = !hiddenFrames;
    if (hiddenFrames) --hiddenFrames;
    return XR_SUCCESS;
}
XrResult xrBeginFrame(XrSession s, const XrFrameBeginInfo *info) {
    assert(!insideFrame);
    insideFrame = 1;
    return XR_SUCCESS;
}
XrResult xrEndFrame(XrSession s, const XrFrameEndInfo *end) {
    assert(onGL && insideFrame && !imageHeld && end->displayTime == frame.predictedDisplayTime);
    insideFrame = 0;
    if (!frame.shouldRender) {
        assert(!end->layerCount && !end->layers);
        ++emptyFrames;
        sessionEvents = afterHidden;
    } else {
        assert(end->layerCount == (unsigned)anchored);
    }
    return XR_SUCCESS;
}
XrResult xrLocateViews(XrSession s, const XrViewLocateInfo *info, XrViewState *vs,
                       uint32_t n, uint32_t *out, XrView *v) {
    vs->viewStateFlags = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
    *out = 2;
    return XR_SUCCESS;
}
XrResult xrCreateSwapchain(XrSession s, const XrSwapchainCreateInfo *info, XrSwapchain *c) { abort(); }
XrResult xrDestroySwapchain(XrSwapchain c) { abort(); }
XrResult xrEnumerateSwapchainImages(XrSwapchain c, uint32_t n, uint32_t *out,
                                   XrSwapchainImageBaseHeader *images) { abort(); }
XrResult xrAcquireSwapchainImage(XrSwapchain c, const XrSwapchainImageAcquireInfo *info, uint32_t *i) {
    assert(onGL && frame.shouldRender && insideFrame && !imageHeld);
    imageHeld = 1;
    *i = 0;
    return XR_SUCCESS;
}
XrResult xrWaitSwapchainImage(XrSwapchain c, const XrSwapchainImageWaitInfo *info) { return XR_SUCCESS; }
XrResult xrReleaseSwapchainImage(XrSwapchain c, const XrSwapchainImageReleaseInfo *info) {
    assert(onGL && imageHeld);
    imageHeld = 0;
    return XR_SUCCESS;
}
void glFlush(void) { assert(onGL && imageHeld); }
void glBindFramebuffer(GLenum t, GLuint f) { assert(onGL && imageHeld); }
GLenum glCheckFramebufferStatus(GLenum t) { return GL_FRAMEBUFFER_COMPLETE; }
static void mock_attach(GLenum t, GLenum a, GLuint b, GLint c, GLint d, GLsizei e) {}

static void visible_frame(void) {
    // As in Present, submit the previous image before obtaining the next one.
    assert(begin(1) && imageHeld && insideFrame);
}

static void hidden_frames(void) {
    hiddenFrames = 3;
    visible_frame();
    assert(emptyFrames == 3 && pumping >= 3);
    // Stop while hidden. We must process the events before another wait.
    static const XrSessionState quit[] = {XR_SESSION_STATE_STOPPING, XR_SESSION_STATE_EXITING, 0};
    afterHidden = quit;
    hiddenFrames = 1;
    assert(!begin(1));
    assert(emptyFrames == 4 && !running && !insideFrame);
}

static void recenter(void) {
    const XrSpaceLocationFlags valid = XR_SPACE_LOCATION_POSITION_VALID_BIT |
                                      XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    headFlags = valid;
    headPose = identity;
    headPose.position.x = .42f;
    anchored = 1;
    change = (XrEventDataReferenceSpaceChangePending){XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING,
        .session=session, .referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL,
        .changeTime=nextTime + frame.predictedDisplayPeriod};
    visible_frame();
    assert(anchored && anchor.position.x == 0 && tracked.position.x == .42f);
    headPose.position.x = -.03f;
    visible_frame();
    assert(anchored && anchor.position.x == tracked.position.x);
    headPose.position.x = .1f;
    change.type = XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING;
    change.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
    visible_frame();
    assert(anchor.position.x == -.03f);
    change.type = XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING;
    change.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    change.session = XR_NULL_HANDLE;
    visible_frame();
    assert(anchor.position.x == -.03f);
    // A late event with no usable pose must wait for the next good sample.
    change.type = XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING;
    change.session = session;
    headFlags = 0;
    visible_frame();
    assert(!anchored);
    headFlags = valid;
    visible_frame();
    assert(anchored && anchor.position.x == .1f);
    // A missing head pose without a recenter must also break a stroke
    // immediately, while the previous frame still has a valid camera.
    analog[3]=1;
    visible_frame();
    visible_frame();
    assert(swing.hand[1].sampled);
    headFlags=0;
    visible_frame();
    assert(!swing.hand[1].sampled && padFire==-32767);
    analog[3]=0;
    headFlags=valid;
    visible_frame();
}

static void step(int click) {
    r3 = click;
    frame.predictedDisplayTime += frame.predictedDisplayPeriod;
    input();
    g_ecx = PLAYER;
    __wrap_recomp_game_005937B0();
}

static float heading(void) {
    return atan2f(MEMF(PLAYER + 0x30), MEMF(PLAYER + 0x38)) * 57.29578f;
}

static void hit(uint32_t actor, uint8_t expected) {
    uint8_t original = MEM8(actor + 0x720);
    g_ecx = actor;
    g_esp = 0x4000;
    __wrap_recomp_game_005762A0();
    assert(g_esp == 0x4024 && hitFlag == expected);
    assert(MEM8(actor + 0x720) == original);
}

static void blood_effects(void) {
    const uint32_t hud = 0x6bf980, flags = hud + 0x40a4;
    MEM32(flags) = 0x2000001;
    for (thirdPerson = 0; thirdPerson < 2; ++thirdPerson) {
        g_ecx = hud;
        __wrap_recomp_game_005FB060();
        assert(drawnFlags == (thirdPerson ? 0x2000001 : 1));
        assert(MEM32(flags) == 0x2000001);
        for (int npc = 0; npc < 2; ++npc) {
            g_ecx = GAME + 0x2d90;
            g_esi = npc ? 0xc000 : PLAYER;
            g_esp = 0x4000;
            sprays = 0;
            __wrap_recomp_game_00412140();
            assert(g_esp == 0x4018 && sprays == (npc || thirdPerson));
        }
    }
    thirdPerson = 0;
    MEM32(flags) = 0;
}

static void truck_seat(int occupied) {
    const uint32_t truck = 0x14000;
    MEM32(PLAYER + 0x98) = occupied ? 0x15000 : 0;
    MEM32(PLAYER + 0xac) = occupied ? UINT32_MAX : 0;
    MEM32(GAME + 0x5c) = occupied ? 23 : WALK_VIEW;
    MEM32(GAME + 0x4c) = MEM32(CAM + 0x120) = occupied ? truck : 0;
    MEM32(truck + 0xac) = 0x21;
    fam_mat_identity(hle_ptr(truck + 0x10));
    mode = player_controls(MEM32(PLAYER + 0x98), MEM32(PLAYER + 0xac),
                           MEM32(GAME + 0x5c), MEM32(GAME + 0x58), NULL);
    assert(mode == (occupied ? TOUCH_GUNNER : TOUCH_FOOT));
}

static uint32_t steeringState;
void __real_recomp_game_0057A710(void) {
    steeringState = MEM32(g_ecx + 0x5e4);
    g_esp += 8;
}

static void driver_tick(uint32_t actor, unsigned expected) {
    g_ecx = actor;
    g_esp = 0x4000;
    steeringState = UINT32_MAX;
    __wrap_recomp_game_0057A710();
    assert(g_esp == 0x4008 && steeringState == expected);
}

static void steering_after_transfer(void) {
    // 18-05, TRUCKBX. The player has the seated clip on track 1 but
    // the game still seeks track 0 as if it had already bound steering.
    const uint32_t car = 0x20000;
    mode = TOUCH_CAR;
    MEM32(GAME + 0x58) = MEM32(PLAYER + 0x98) = car;
    MEM32(PLAYER + 0x40c) = 9;
    MEM32(PLAYER + 0x5e8) = -14;
    MEM32(PLAYER + 0xd8) = 1;
    for (unsigned pose = 0xf6; pose <= 0xfa; ++pose) {
        MEM32(PLAYER + 0x70) = MEM32(PLAYER + 0x74) = pose;
        MEM32(PLAYER + 0x5e4) = 1;
        driver_tick(PLAYER, pose < 0xf8 ? 0 : 1);
        assert(MEM32(PLAYER + 0x70) == pose && MEM32(PLAYER + 0x74) == pose);
        assert(MEM32(PLAYER + 0xd8) == 1 && !MEM32(PLAYER + 0x5ec));
    }
    MEM32(PLAYER + 0x70) = 0xf6;
    MEM32(PLAYER + 0x74) = 0x11f;
    driver_tick(PLAYER, 1); // Exiting.
    MEM32(PLAYER + 0x74) = 0xf6;
    MEM32(PLAYER + 0x5e8) = 0;
    driver_tick(PLAYER, 1); // Entry timer has not expired.
    MEM32(PLAYER + 0x5e8) = -1;
    MEM32(PLAYER + 0xac) = 1;
    driver_tick(PLAYER, 1); // Passenger.
    MEM32(PLAYER + 0xac) = 0;
    MEM32(GAME + 0xe4) = 0xc000;
    driver_tick(PLAYER, 1); // Another driver.
    MEM32(GAME + 0xe4) = PLAYER;
    MEM32(GAME + 0x58) = 0;
    driver_tick(PLAYER, 1); // Camera is still switching cars.
    MEM32(GAME + 0x58) = car;
    MEM32(PLAYER + 0x5e4) = 2;
    driver_tick(PLAYER, 2); // Shooting.
    MEM32(PLAYER + 0x5e4) = 1;
    mode = TOUCH_CUTSCENE;
    driver_tick(PLAYER, 1);
    mode = TOUCH_CAR;
    MEM8(PLAYER + 0xada) = 1;
    driver_tick(PLAYER, 1);
    MEM8(PLAYER + 0xada) = 0;
    driver_tick(PLAYER, 0);
    mode = TOUCH_FOOT;
    MEM32(GAME + 0x58) = MEM32(PLAYER + 0x98) = 0;
    MEM32(PLAYER + 0x40c) = MEM32(PLAYER + 0xd8) = MEM32(PLAYER + 0x5e8) = 0;
    MEM32(PLAYER + 0x70) = MEM32(PLAYER + 0x74) = 0;
}

static void hit_reactions(void) {
    tracked = identity;
    MEM32(PLAYER + 0x40c) = 2;
    MEM32(PLAYER + 0x1e8) = 1;
    MEM8(PLAYER + 0x1e5) = 1;
    MEMF(PLAYER + 0x644) = 100;
    MEM32(0x4000 + 0x18) = 0xc000;
    MEMF(0xc000 + 0x24) = 10;
    hit(PLAYER, 1);
    assert(!damage.peak); // No change in health.
    healthLoss = 12;
    hit(PLAYER, 1);
    assert(MEMF(PLAYER + 0x644) == 88 && damage.peak > 0);
    float camera[16] = {[10]=1};
    damage_bearing(camera);
    assert(damageScreen[0] == 1 && damageScreen[1] == 0);
    // Turn to face the source, after the attacker has moved.
    MEMF(0xc000 + 0x24) = -5;
    camera[8] = 1;
    camera[10] = 0;
    damage.start -= 400;
    damage_bearing(camera);
    assert(damageScreen[0] == 0 && damageScreen[1] == 1);
    assert(damageScreen[2] == damage.peak * .5f);
    damage.start -= 400;
    damage_bearing(camera);
    assert(!damage.peak && !damageScreen[2]);
    assert(!MEM8(PLAYER + 0x1e5));
    step(0);
    assert(MEM8(PLAYER + 0x1e5));
    MEM32(PLAYER + 0x1e8) = 0;
    healthLoss = 1;
    MEM8(PLAYER + 0x720) = 7; // Preserve the script's setting.
    MEM32(0x4000 + 0x18) = 0;
    hit(PLAYER, 7);
    damage_bearing(camera);
    assert(damageScreen[2] > 0 && !damageScreen[0] && !damageScreen[1]);
    damage.peak = damageScreen[2] = 0;
    MEM8(PLAYER + 0x720) = 0;
    MEM8(0xc000 + 0x5d) = 1;
    hit(0xc000, 0);
    MEM8(PLAYER + 0xada) = 1;
    hit(PLAYER, 0);
    MEM8(PLAYER + 0xada) = 0;
    MEM32(PLAYER + 0x9c) = 1;
    hit(PLAYER, 0);
    MEM32(PLAYER + 0x9c) = 0;
    assert(damage.peak > 0);
    damage.peak = 0;
    MEM8(PLAYER + 0x5d) = 0;
    hit(PLAYER, 0);
    MEM8(PLAYER + 0x5d) = 1;
    thirdPerson = 1;
    hit(PLAYER, 0);
    thirdPerson = 0;
    stereo = 0;
    hit(PLAYER, 0);
    stereo = 1;
    mode = TOUCH_CUTSCENE;
    hit(PLAYER, 0);
    mode = TOUCH_CAR;
    hit(PLAYER, 0);
    assert(!damage.peak);
    truck_seat(1);
    healthLoss = 0;
    hit(PLAYER, 1);
    truck_seat(0);
}

static void jump(uint32_t actor, uint32_t pose, int allowed) {
    g_ecx = actor;
    g_esp = 0x4000;
    MEM32(actor + 0x70) = pose;
    jumps = 0;
    __wrap_recomp_game_00586190();
    assert(jumps == allowed && g_esp == 0x4004);
}

static void jump_launch(void) {
    MEMF(0x6234b0) = 5.f;
    MEMF(PLAYER + 0x65c) = .8f;
    MEMF(PLAYER + 0x30) = -.6f;
    MEMF(PLAYER + 0x38) = .8f;
    jumpPose = 0x61;
    float axes[SDL_CONTROLLER_AXIS_MAX] = {0};
    touch_analog(&touch, axes, .014f);
    for (unsigned idle=1; idle<=4; ++idle) {
        jump(PLAYER, idle | 0x4000, 1);
        assert(jumpSelector == 5 && MEM32(PLAYER + 0x70) == 0x61);
        assert(MEMF(PLAYER + 0x420) == 0 && MEMF(PLAYER + 0x428) == 0);
        assert(MEMF(PLAYER + 0x424) == 6.f && !climb.model);
    }
    // All eight directions share the same range. Reversing the stick
    // on the launch frame must not use the previous walking direction.
    for (unsigned pose=1; pose<=0x14; ++pose) {
        if (pose == 0xa) continue;
        for (int x=-1; x<=1; ++x) for (int y=-1; y<=1; ++y) {
            if (!x && !y) continue;
            axes[0] = x*.5f;
            axes[1] = y*.5f;
            touch_analog(&touch, axes, .014f);
            jump(PLAYER, pose | 0x4000, 1);
            assert(jumpSelector == 5);
            float vx = MEMF(PLAYER + 0x420), vz = MEMF(PLAYER + 0x428);
            assert(fabsf(hypotf(vx,vz) - 4) < .0001f && MEMF(PLAYER + 0x424) == 6);
            assert(fabsf(vx - 4*(.8f*x+.6f*y)/hypotf(x,y)) < .0001f);
            assert(fabsf(vz - 4*(.6f*x-.8f*y)/hypotf(x,y)) < .0001f);
            assert(MEMF(PLAYER + 0x30) == -.6f && MEMF(PLAYER + 0x38) == .8f);
        }
    }
    // Back in the dead zone while the walk filter still has momentum.
    axes[0] = .08f;
    axes[1] = -.08f;
    touch_analog(&touch, axes, .014f);
    assert(touch.walk_x || touch.walk_y);
    jump(PLAYER, 0xd, 1);
    assert(MEMF(PLAYER + 0x420) == 0 && MEMF(PLAYER + 0x428) == 0);
    assert(MEMF(PLAYER + 0x424) == 6.f);
    MEMF(PLAYER + 0x420) = 1.f;
    jumpPose = 0;
    MEM32(PLAYER + 0x40c) = 1;
    jump(PLAYER, 0x4001, 1); // Rejected by the game.
    assert(jumpSelector == 5 && MEM32(PLAYER + 0x70) == 0x4001);
    assert(MEMF(PLAYER + 0x420) == 1.f);
    MEM8(PLAYER + 0x1e4) = 1;
    jump(PLAYER, 1, 0);
    jump(PLAYER, 0xd, 0);
    MEM8(PLAYER + 0x1e4) = 0;
    thirdPerson = 1;
    jump(PLAYER, 1, 1);
    assert(jumpSelector == 1);
    thirdPerson = 0;
    MEMF(PLAYER + 0x30) = 0;
    MEMF(PLAYER + 0x38) = 1;
    memset(hle_ptr(PLAYER + 0x420), 0, 3*sizeof(float));
}

static void start_effect(uint32_t effect, int allowed) {
    g_ecx = 0x647b28;
    g_esp = 0x4000;
    g_eax = starts = 0;
    MEM32(g_esp + 4) = effect;
    __wrap_recomp_game_00444D20();
    assert(starts == allowed && g_esp == 0x4008 && (allowed || g_eax == 1));
}

static void jump_feedback(void) {
    MEM32(0x647408) = 1;
    MEM32(0x647400) = 3;
    g_esi = PLAYER;
    MEM32(PLAYER + 0x74) = 0x405f;
    start_effect(1, 0);
    MEM32(PLAYER + 0x74) = 0x61;
    start_effect(1, 0);
    start_effect(0, 1); // Recoil.
    start_effect(2, 1); // Damage.
    MEM32(PLAYER + 0x74) = 0x63;
    start_effect(1, 1); // Third-person roll shares the jump effect.
    MEM32(PLAYER + 0x74) = 0x67;
    MEM8(PLAYER + 0x41c) = 1;
    start_effect(3, 0);
    MEM8(PLAYER + 0x41c) = 0;
    start_effect(3, 1); // Ordinary fall.
    MEM32(PLAYER + 0x74) = 0;
}

static void motion_step(uint32_t player, unsigned ms) {
    g_ecx = player + 0xbc;
    g_esp = 0x4000;
    MEM32(g_esp + 4) = ms;
    __wrap_recomp_game_0040F1B0();
    assert(g_esp == 0x4008);
    modelMs += ms; // Normal model tick at 0x5732f7.
}

static void climb_timing(void) {
    jumpPose = 0x69;
    MEMF(PLAYER + 0x8c) = 1;
    jump(PLAYER, 1, 1);
    motionMs = modelMs = 0;
    motion_step(0xc000, 13); // Another actor.
    assert(climb.model == MODEL && !climb.ticks);
    MEM8(PLAYER + 0xada) = 1;
    motion_step(PLAYER, 13);
    assert(!climb.model);
    MEM8(PLAYER + 0xada) = 0;
    jump(PLAYER, 1, 1);
    thirdPerson = 1;
    motion_step(PLAYER, 13);
    assert(!climb.model);
    thirdPerson = 0;
    jump(PLAYER, 1, 1);
    MEM32(PLAYER + 0x70) = 0xa3; // A throw also uses action 4.
    motion_step(PLAYER, 13);
    assert(motionMs == 52 && modelMs == 52 && !climb.model);
    jump(PLAYER, 1, 1);
    motion_step(PLAYER, 13);
    motion_step(PLAYER, 0);
    motion_step(PLAYER, 15);
    assert(motionMs == 94 && modelMs == 94 && climb.ticks == 28);
}

static void jump_camera(void) {
    tracked = identity;
    float base[16], actor[16];
    uint32_t original = MEM32(MODEL);
    MEM32(MODEL) = 0x18000;
    MEM32(0x18000 + 0x14) = 0x10123450;
    climb_timing();
    for (jumpPose = 0x68; jumpPose <= 0x69; ++jumpPose) {
        uint32_t duration = jumpPose == 0x68 ? 1000 : 1600;
        float height = jumpPose == 0x68 ? .6f : 1.2f;
        MEMF(PLAYER + 0x8c) = jumpPose == 0x68 ? 1.f : 1.2f;
        MEM32(GAME + 0x2b0c) = 100;
        jump(PLAYER, 1, 1);
        assert(climb.model == MODEL && climb.pose == jumpPose && !climb.ticks);
        assert(!MEMF(PLAYER + 0x420) && !MEMF(PLAYER + 0x428));
        motionMs = modelMs = 0;
        unsigned release = jumpPose == 0x68 ? 500 : 900;
        for (unsigned t=0; t<=duration+500; t+=10) {
            if (t) motion_step(PLAYER, 10);
            assert(motionMs == modelMs);
            assert(motionMs == t + (t < release ? t : release)/2);
            // The native track dips, heaves up and rocks backwards.
            float f = fminf(1.f, motionMs/(float)duration);
            float x = f<1 ? .12f*sinf(f*10) : 0;
            float y = f<.2f ? -.1f : f<.45f ? height*.55f : height*f;
            float z = f<.7f ? .7f*f : .7f*f - .16f*(1-f);
            MEMF(MODEL + 0x40) = x;
            MEMF(MODEL + 0x44) = y;
            MEMF(MODEL + 0x48) = z;
            MEM32(GAME + 0x2b0c) = 100+t;
            if (motionMs == duration-250) MEM32(PLAYER + 0x70) = MEM32(PLAYER + 0x40c) = 1;
            float aim[16];
            fam_mat_identity(aim);
            fam_mat_identity(base);
            assert(player_pov(CAM, aim, actor, 0) == MODEL);
            assert(player_pov(CAM, base, actor, 1) == MODEL);
            assert(!memcmp(aim, base, sizeof base));
            assert(actor[12] == x && actor[13] == y && actor[14] == z);
            // Keep the track's dip, sideways sway and backward rock in
            // both the aim and the rendered view, even as control returns.
            assert(fabsf(base[12] - x) < .0001f);
            assert(fabsf(base[13] - y - 1.68f) < .0001f);
            assert(fabsf(base[14] - z - .12f) < .0001f);
        }
        assert(!climb.model && fabsf(base[13] - 1.68f - height) < .0001f);
        assert(fabsf(base[14] - .82f) < .0001f);
        MEMF(MODEL + 0x44) = MEMF(MODEL + 0x48) = 0;

        // Third person keeps the game's camera and animation speed.
        thirdPerson = 1;
        jump(PLAYER, 1, 1);
        assert(jumpSelector == 1 && !climb.model);
        motionMs = modelMs = 0;
        motion_step(PLAYER, 13);
        assert(motionMs == 13 && modelMs == 13);
        fam_mat_identity(base);
        assert(!player_pov(CAM, base, actor, 1));
        assert(!base[12] && !base[13] && !base[14]);
        thirdPerson = 0;
    }
    MEM32(MODEL) = original;
    jumpPose = 0x5f;
    thirdPerson = 1;
    jump(PLAYER, 1, 1);
    thirdPerson = 0;
    jump(0xc000, 1, 1);
    assert(!climb.model);
    jumpPose = 0x61;
    jump(PLAYER, 5, 1);
    assert(!climb.model); // Running jumps already follow the physics.
    jumpPose = 0;
    MEM32(PLAYER + 0x70) = 0x67;
    MEM32(PLAYER + 0x40c) = 5;
    MEM32(PLAYER + 0x44c) = 750;
    step(0);
    assert(MEM32(PLAYER + 0x44c) == 750); // Ordinary fall.
    MEM8(PLAYER + 0x41c) = 1;
    thirdPerson = 1;
    step(0);
    assert(MEM32(PLAYER + 0x44c) == 750);
    thirdPerson = 0;
    step(0);
    assert(!MEM32(PLAYER + 0x44c));
    MEM8(PLAYER + 0x41c) = 0;
    MEM32(PLAYER + 0x40c) = MEM32(PLAYER + 0x70) = 1;
}

static void jump_items(void) {
    const uint32_t root = 0xd000;
    float world[16], pose[16];
    fam_mat_identity(world);
    MEM32(root + 0xac) = 0x21;
    memcpy(hle_ptr(root + 0x10), world, sizeof world);
    for (int melee = 0; melee < 2; ++melee) {
        MEM32(PLAYER + 0x1e8) = melee ? ITEM_BAT : ITEM_THROWABLE;
        MEM32(PLAYER + 0x40c) = melee ? 5 : 4;
        MEM32(PLAYER + 0x70) = melee ? 0x67 : 0x5f;
        memcpy(pose, world, sizeof pose);
        for (int i=0; i<2; ++i) {
            MEM32(GAME + 0x2b0c) += 80;
            animate_throw(PLAYER, root, world, pose);
            assert(!memcmp(pose, world, sizeof pose));
        }
        MEM32(PLAYER + 0x70) = melee ? 0xac : 0xa3;
        MEM32(GAME + 0x2b0c) += 80;
        animate_throw(PLAYER, root, world, pose);
        assert((memcmp(pose, world, sizeof pose)!=0)==!melee);
    }
    // A gesture during landing must not queue a follow-up attack.
    MEM32(PLAYER + 0x70) = 0x4067;
    MEM32(PLAYER + 0x234) = UINT32_MAX;
    handTracked = 1;
    hand = identity;
    float axis[SDL_CONTROLLER_AXIS_MAX]={0};
    const float stroke[] = {0,0,.06f,.13f};
    for (unsigned i=0; i<SDL_arraysize(stroke); ++i) {
        hand.position.x = stroke[i];
        swing_control(PLAYER,axis,.014f);
    }
    assert(!swing.pending && !axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
    MEM32(PLAYER + 0x40c) = 1;
    MEM32(PLAYER + 0x70) = 1;
    swing_control(PLAYER,axis,.014f);
    assert(!axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
    swing = (Swing){0};
    handTracked = 0;
    MEM32(PLAYER + 0x1e8) = MEM32(PLAYER + 0x70) = 0;
}

static void foot_actions(void) {
    tracked = identity;
    for (unsigned pose = 0xb; pose <= 0xe; pose++) {
        jump(PLAYER, pose, 1);
        assert(jumpSelector == 5);
        jump(PLAYER, pose | 0x4000, 1);
        assert(jumpSelector == 5);
    }
    jump(PLAYER, 1, 1);
    jump(PLAYER, 5, 1);
    jump(PLAYER, 8, 1);
    jump(0xc000, 0xb, 1); // NPC
    MEM32(PLAYER + 0xae4) = 2;
    MEM32(PLAYER + 0x40c) = 1;
    switchItem = 1;
    thirdPerson = 1;
    jump(PLAYER, 0xb, 1);
    assert(jumpSelector == 0xb);
    step(0);
    assert(doubleTap == 2 && !changes);
    thirdPerson = 0;
    stereo = 0;
    jump(PLAYER, 0xd, 1);
    step(0);
    assert(doubleTap == 2 && !changes);
    stereo = 1;
    mode = TOUCH_CUTSCENE;
    jump(PLAYER, 0xe, 1);
    step(0);
    assert(doubleTap == 2 && !changes);
    mode = TOUCH_GUNNER;
    jump(PLAYER, 0xb, 1);
    mode = TOUCH_FOOT;
    MEM8(PLAYER + 0x230) = 0;
    step(0);
    assert(!doubleTap && changes == 1 && !g_ecx);
    assert(MEM8(PLAYER + 0x1e5) && !MEM8(PLAYER + 0x230));
    switchItem = ITEM_BAT;
    step(0);
    assert(changes == 2 && !MEM8(PLAYER + 0x1e5));
    // A second weapon in the same class reuses the root. Neither the
    // fading arc nor a pending physical attack should follow it.
    const float world[16] = {[0]=1, [5]=1, [10]=1, [15]=1};
    const uint32_t root = 0xd000;
    float pose[16];
    MEM32(root + 0xac) = 0x21;
    memcpy(hle_ptr(root + 0x10), world, sizeof world);
    memcpy(pose, world, sizeof pose);
    MEM16(PLAYER + 0x4a0) = 20;
    MEM32(PLAYER + 0x234) = 1;
    MEM32(GAME + 0x2b0c) = 80;
    animate_throw(PLAYER, root, world, pose);
    assert(!memcmp(pose,world,sizeof pose));
    swing = (Swing){.kind=ITEM_BAT, .pending=.15f};
    g_ecx = PLAYER;
    __wrap_recomp_game_005937B0();
    assert(changes == 3 && !swing.pending);
    MEM16(PLAYER + 0x4a0) = 21;
    MEM32(PLAYER + 0x234) = UINT32_MAX;
    MEM32(GAME + 0x2b0c) += 14;
    memcpy(pose, world, sizeof pose);
    animate_throw(PLAYER, root, world, pose);
    assert(!memcmp(pose, world, sizeof pose));
    switchItem = 0;
    step(0);
    assert(changes == 3); // No replay on the next tick.
    // A different action sequence must not be fast-forwarded.
    MEM8(PLAYER + 0x230) = 1;
    MEM32(PLAYER + 0x1f0) = 0x6368d8;
    step(0);
    assert(changes == 3);
    MEM8(PLAYER + 0x230) = 0;
    MEM32(PLAYER + 0x1e8) = MEM32(PLAYER + 0x70) = 0;
}

static void camera_switch(void) {
    tracked = yaw_origin(identity, -.78539816f);
    step(0);
    assert(fabsf(heading() - 45) < .001f);
    for (int i = 0; i < 3; ++i) {
        step(1);
        step(0);
        assert(thirdPerson);
        assert(fabsf(head_yaw(view_origin(), tracked, 0)) < .001f);
        step(1);
        step(0);
        assert(!thirdPerson);
        assert(fabsf(heading() - 45) < .001f);
    }
    // In third person a physical turn changes only the view until R3.
    step(1);
    step(0);
    tracked = identity;
    step(0);
    assert(fabsf(heading() - 45) < .001f);
    step(1);
    step(0);
    assert(fabsf(heading()) < .001f);
}

static void check_scripted_view(int third) {
    float base[16], actor[16];
    const float outside[16] = {[0]=1, [5]=1, [10]=1, [14]=-2, [15]=1};
    assert(!quest_character_view() && !quest_first_person());
    step(1);
    MEM8(PLAYER + 0xada) = 0; // Control can return before the animation ends.
    step(0);
    assert(thirdPerson == third && !quest_first_person());
    assert(fabsf(head_yaw(view_origin(), tracked, 0)) < .001f);
    memcpy(base, outside, sizeof base);
    assert(!player_pov(CAM, base, actor, 1));
    assert(!memcmp(base, outside, sizeof base) && !door.active);
}

static void check_walking_view(int third) {
    float base[16] = {[0]=1, [5]=1, [10]=1, [15]=1}, actor[16];
    assert(quest_character_view() && quest_first_person() == !third);
    assert(player_pov(CAM, base, actor, 1) == (third ? 0 : MODEL));
}

static void scripted_camera(void) {
    static const struct { const char *mission; unsigned clip; } scenes[] = {
        {"mise19-banka", 1}, {"mise07b-chuligani", 1}, {"mise13-zradce", 1},
        {"mise17-vezeni", 1}, {"mise20-mesto", 1}, {"mise13-zradce", 2}
    };
    const uint32_t missionName = 0xe000, tracks = 0xf000;
    MEM32(MISSION + 0x68) = missionName;
    MEM32(0x63d2dc) = tracks;
    MEM32(0x63d2e0) = tracks + 3 * 0x64;
    strcpy(hle_ptr(tracks), "BuseniNaDvere02.tck");
    strcpy(hle_ptr(tracks + 0x64), "VykopnutiDveri.tck");
    strcpy(hle_ptr(tracks + 2 * 0x64), "zradcezokna.TCK");
    tracked = yaw_origin(identity, -.4f);
    step(0);
    for (int third = 0; third < 2; ++third) {
        thirdPerson = third;
        for (unsigned i = 0; i < sizeof scenes / sizeof scenes[0]; ++i) {
            strcpy(hle_ptr(missionName), scenes[i].mission);
            MEM32(PLAYER + 0x70) = 0x201;
            MEM32(PLAYER + 0x40c) = 4;
            MEM32(PLAYER + 0xe8) = scenes[i].clip;
            MEM8(PLAYER + 0xada) = 1;
            check_scripted_view(third);
            // person_stopanim can leave the last track index in place.
            MEM32(PLAYER + 0x40c) = 1;
            check_walking_view(third);
        }
    }
    thirdPerson = 0;
    MEM32(PLAYER + 0x40c) = 4;
    MEM32(PLAYER + 0xe8) = 0;
    assert(quest_first_person()); // Knocking on a door.
    MEM32(PLAYER + 0xe8) = UINT32_MAX;
    assert(quest_first_person());
    MEM32(PLAYER + 0xe8) = 2;
    strcpy(hle_ptr(missionName), "mise19-banka");
    assert(quest_first_person()); // Only Carlo's window gets the exterior view.
    MEM32(MISSION + 0x68) = MEM32(0x63d2dc) = MEM32(0x63d2e0) = 0;
    MEM32(PLAYER + 0x40c) = 1;
    MEM32(PLAYER + 0x70) = 0;
    tracked = identity;
    step(0);
}

static void pickup_camera(void) {
    static const char *const pickups[] = {
        "sbirani zvrchu.i3d", "Sbirani Zurovne.I3D", "sbiranizeme01.i3d",
        "SbiraniStul01.i3d", "sbiranistul02.i3d"
    };
    const uint32_t slots = 0xb000, cache = 0xc000, idle = 0xd000, pickup = 0xe000;
    MEM32(MODEL + 0x150) = slots;
    MEM32(0x647d88) = cache;
    MEM32(0x647d8c) = cache + 16;
    MEM32(cache) = idle;
    MEM32(cache + 4) = idle + 0x40;
    strcpy(hle_ptr(idle + 0x48), "breath01a.i3d");
    MEM32(cache + 8) = pickup;
    MEM32(cache + 12) = pickup + 0x40;
    // In the bank, action and pose stay idle throughout the reach. Both
    // blend slots are live as the script switches back to breathing.
    MEM32(PLAYER + 0x70) = MEM32(PLAYER + 0x40c) = 1;
    MEM32(PLAYER + 0xe8) = UINT32_MAX;
    MEM8(PLAYER + 0xc8) = MEM8(PLAYER + 0xcb) = 1;
    MEM32(PLAYER + 0xe0) = MEM32(PLAYER + 0xe4) = UINT32_MAX;
    for (int third = 0; third < 2; ++third) {
        thirdPerson = third;
        for (unsigned i = 0; i < sizeof pickups / sizeof pickups[0]; ++i) {
            strcpy(hle_ptr(pickup + 0x48), pickups[i]);
            unsigned slot = i % 2;
            MEM32(slots + 0x1c * slot + 8) = pickup;
            MEM32(slots + 0x1c * (1-slot) + 8) = idle;
            MEM32(PLAYER + 0xd8) = slot;
            MEM8(PLAYER + 0xada) = i == 0;
            assert(scripted_third_person(PLAYER) == SCRIPT_PICKUP);
            check_scripted_view(third);
            MEM32(PLAYER + 0xd8) = 1-slot;
            check_walking_view(third);
        }
    }
    thirdPerson = 0;
    MEM32(PLAYER + 0xd8) = 0;
    MEM8(PLAYER + 0xc8) = 0;
    assert(quest_first_person()); // Inactive slot still holds the pickup.
    MEM8(PLAYER + 0xc8) = 1;
    MEM32(0x647d8c) = cache + 8;
    assert(quest_first_person()); // Clip no longer in the animation cache.
    for (unsigned pose = 0xa3; pose <= 0xa7; ++pose) {
        MEM32(PLAYER + 0xe0) = 0x200 | pose;
        assert(quest_first_person() == (pose == 0xa3 || pose == 0xa7));
    }
    MEM32(0x647d88) = MEM32(0x647d8c) = MEM32(MODEL + 0x150) = 0;
    MEM8(PLAYER + 0xc8) = MEM8(PLAYER + 0xcb) = 0;
    MEM32(PLAYER + 0xe0) = MEM32(PLAYER + 0xe4) = MEM32(PLAYER + 0x70) = 0;
}

static void pickup_items(void) {
    MEM32(PLAYER+0x56c) = GRIP;
    MEM32(PLAYER+0x564) = WEAPON;
    MEM32(PLAYER+0x568) = SECONDARY;
    MEM32(GRIP+0xac) = 0x21;
    MEMF(GRIP+0x44) = 1.75f;
    MEMF(GRIP+0x48) = 3;
    float original[16];
    fam_mat_identity(original);
    original[12] = 4;
    memcpy(hle_ptr(PICKUP_PROP+0x10),original,sizeof original);
    MEMF(PICKUP_PROP+0xc8) = .12f;
    const char *props[] = {"9klic2","9klic","2grenade4","2crowbar"};
    for (unsigned i=0; i<SDL_arraysize(props); ++i) {
        pickupName = props[i];
        MEM8(PLAYER+0xada) = 1;
        MEM32(PLAYER+0x1e8) = i == 3 ? ITEM_BAT : i+1;
        MEM32(WEAPON+0xac) = 0x121;
        MEM32(SECONDARY+0xac) = 0x20 | (i&1);
        MEM32(PICKUP_PROP+0xac) = 0x21;
        render_gameplay(PLAYER);
        assert(drawnWeapon == 0x120 && !drawnItem && (drawnProp&1));
        assert(drawnSecondary == 0x20 && MEM32(SECONDARY+0xac) == (0x20 | (i&1)));
        assert(MEM32(WEAPON+0xac) == 0x121);
        // The script removes the scene prop halfway through the reach.
        MEM32(PICKUP_PROP+0xac) &= ~1u;
        for (int frame=0; frame<2; ++frame) {
            MEMF(GRIP+0x40) = 4.f + frame*.2f;
            render_gameplay(PLAYER);
            assert(drawnWeapon == 0x120 && drawnItem == PICKUP_PROP && (drawnProp&1));
            assert(fabsf(drawnPosition[0] - (MEMF(GRIP+0x40)-.12f)) < .001f);
            assert(fabsf(drawnPosition[1] - (i<2 ? 1.70f : 1.75f)) < .001f);
            assert(drawnPosition[2] == 3);
            assert(MEM32(WEAPON+0xac) == 0x121 && !(MEM32(PICKUP_PROP+0xac)&1));
            assert(!memcmp(hle_ptr(PICKUP_PROP+0x10),original,sizeof original));
            assert(!quest_held_model());
        }
        if (i&1) render_hidden_actor(MODEL);
        else render_gameplay(0);
        assert(drawnWeapon == 0x121 && !drawnItem && !(drawnProp&1));
        // A subsequent first aid animation must not bring the item back.
        MEM8(PLAYER+0xada) = 0;
        render_gameplay(PLAYER);
        assert(drawnWeapon == 0x120 && !drawnItem && !(drawnProp&1));
        render_gameplay(0);
    }
    pickupName = NULL;
    MEM32(WEAPON+0xac) = 0x120;
    render_gameplay(PLAYER);
    assert(drawnWeapon == 0x120 && MEM32(WEAPON+0xac) == 0x120);
    MEM32(PLAYER+0x564) = MEM32(PLAYER+0x568) = MEM32(PLAYER+0x56c) = MEM32(PLAYER+0x1e8) = 0;
    render_gameplay(0);
}

static void scripted_turns(void) {
    tracked = identity;
    display.snap_degrees = 45;
    // A script can release control before the next player tick.
    MEM8(PLAYER + 0xada) = 1;
    rightStick.x = 1;
    input();
    assert(quest_character_view() && !pendingTurn);
    MEM8(PLAYER + 0xada) = 0;
    step(0); // Still held.
    rightStick.x = 0;
    step(0);
    assert(fabsf(heading()) < .001f);

    // Conversely, the script can take control after input was sampled.
    rightStick.x = 1;
    input();
    assert(pendingTurn == 45);
    MEM8(PLAYER + 0xada) = 1;
    g_ecx = PLAYER;
    __wrap_recomp_game_005937B0();
    assert(!pendingTurn);
    rightStick.x = 0;
    step(0);
    MEM8(PLAYER + 0xada) = 0;
    step(0);
    assert(fabsf(heading()) < .001f);
}

static void stick_turns(void) {
    // A flick gets exactly one step, even when held across frames.
    for (int i = 0; i < TURN_COUNT; ++i) {
        int degrees = turn_angles[i];
        if (!degrees) continue;
        display.snap_degrees = degrees;
        rightStick.x = 1;
        step(0);
        assert(MEM8(GAME + 0xb0) == thirdPerson);
        MEM8(GAME + 0xb0) = 0; // The native camera consumes its reset flag.
        step(0);
        assert(!MEM8(GAME + 0xb0));
        assert(!padRightX && fabsf(heading() - degrees) < .001f);
        rightStick.x = 0;
        step(0);
        rightStick.x = -1;
        step(0);
        assert(MEM8(GAME + 0xb0) == thirdPerson);
        MEM8(GAME + 0xb0) = 0;
        rightStick.x = 0;
        step(0);
        assert(fabsf(heading()) < .001f);
    }

    display.snap_degrees = 0;
    XrDuration period = frame.predictedDisplayPeriod;
    const int rates[] = {72, 90, 120};
    for (int i = 0; i < 3; ++i) {
        frame.predictedDisplayPeriod = 1000000000 / rates[i];
        rightStick.x = 1;
        for (int j = 0; j < rates[i]; ++j) step(0);
        assert(!MEM8(GAME + 0xb0));
        assert(!padRightX && fabsf(heading() - 120) < .001f);
        g_ecx = PLAYER;
        __wrap_recomp_game_005937B0(); // Extra tick without a new XR sample.
        assert(fabsf(heading() - 120) < .001f);
        rightStick.x = -.675f; // Half speed outside the dead zone.
        for (int j = 0; j < 2*rates[i]; ++j) step(0);
        assert(fabsf(heading()) < .001f);
    }
    frame.predictedDisplayPeriod = period;
    // No turn from drift or a diagonal weapon flick, including its lead-in.
    rightStick = (XrVector2f){.25f, 0};
    step(0);
    rightStick = (XrVector2f){.5f, .6f};
    step(0);
    rightStick = (XrVector2f){.5f, .8f};
    step(0);
    rightStick = (XrVector2f){1, 0};
    step(0);
    assert(!padRightX && fabsf(heading()) < .001f);
    // A held stick must not restart smooth turning after an overlay.
    rightStick.x = 0;
    step(0);
    rightStick.x = 1;
    step(0);
    float before = heading();
    assert(before > 0);
    state = XR_SESSION_STATE_VISIBLE;
    step(0);
    state = XR_SESSION_STATE_FOCUSED;
    step(0);
    assert(fabsf(heading() - before) < .001f);
    rightStick.x = 0;
    step(0);
    rightStick.x = -1;
    step(0);
    assert(fabsf(heading()) < .001f);
    rightStick.x = 0;
    step(0);
    controls_restore(&display,1,-1);
}

static void third_person_turn_frame(void) {
    // Include begin() between the stick sample and the player tick. A
    // physical turn should affect aim without adding to the stick angle.
    thirdPerson = 1;
    display.snap_degrees = 30;
    headPose = yaw_origin(anchor, -.78539816f);
    rightStick.x = 1;
    visible_frame();
    assert(!padRightX && pendingTurn == 30);
    g_ecx = PLAYER;
    __wrap_recomp_game_005937B0();
    assert(!pendingTurn && MEM8(GAME + 0xb0) && fabsf(heading() - 30) < .001f);
    MEM8(GAME + 0xb0) = 0;
    assert(fabsf(head_yaw(view_origin(), tracked, 0) - .78539816f) < .001f);
    // Switch back with the stick still held. Only the head yaw is new.
    step(1);
    step(0);
    assert(!thirdPerson && fabsf(heading() - 75) < .001f);
    rightStick.x = 0;
    headPose = anchor;
    visible_frame();
    controls_restore(&display,1,-1);
}

static const uint32_t table = 0x10000, held = 0x11000, pressed = 0x12000;
static void control_table(void) {
    g_ecx = 0x647c30;
    memset(hle_ptr(table), 0, NUM * 12);
    memset(hle_ptr(held), 0, NUM * 4);
    memset(hle_ptr(pressed), 0, NUM * 4);
    MEM32(g_ecx + 0xb4) = table;
    MEM32(g_ecx + 0xb8) = table + NUM * 12;
    MEM32(g_ecx + 0xc4) = held;
    MEM32(g_ecx + 0xc8) = held + NUM * 4;
    MEM32(g_ecx + 0xd4) = pressed;
    MEM32(g_ecx + 0xd8) = pressed + NUM * 4;
}

static void trigger_state(int allowed) {
    // Inject a trigger press into the game's controls table. Both the
    // held value and the leading edge must follow tracking availability.
    control_table();
    // RT is bound to both fire and gas. B reloads on the gunner layout.
    set(table, &(pad_bind){C_FIRE+SECOND, BTN(B_RT), 0});
    set(table, &(pad_bind){C_ACCELERATE+SECOND, AX_RT, HALF_POS});
    set(table, &(pad_bind){C_RELOAD, BTN(B_B), 0});
    set(table, &(pad_bind){C_SNIPER, BTN(B_LT), 0});
    const int actions[] = { C_FIRE, C_FIRE+SECOND, C_RELOAD, C_SNIPER, C_ACCELERATE+SECOND };
    for (size_t i=0; i<sizeof actions/sizeof *actions; ++i)
        MEMF(held + actions[i]*4) = MEMF(pressed + actions[i]*4) = 1;
    __wrap_recomp_game_004F0620();
    for (int i=C_FIRE; i<=C_FIRE+SECOND; ++i)
        assert(MEMF(held + i*4) == allowed && MEMF(pressed + i*4) == allowed);
    assert(MEMF(held + C_RELOAD*4) == 1 && MEMF(pressed + C_RELOAD*4) == 1);
    assert(MEMF(held + C_SNIPER*4) == 1 && MEMF(pressed + C_SNIPER*4) == 1);
    assert(!MEMF(held + (C_ACCELERATE+SECOND)*4) && !MEMF(pressed + (C_ACCELERATE+SECOND)*4));
}

// At 0x59456b the interaction probe is .8 m ahead. Compare it to the
// open door's local centre and squared radius from metro13 in 19-02.
static int facing_wagon_exit(void) {
    float dx = .350f + .8f*MEMF(PLAYER+0x30) - .921f;
    float dz = -2.887f + .8f*MEMF(PLAYER+0x38) + 2.884f;
    return dx*dx + dz*dz < .8f;
}

static void wagon_exit(void) {
    // mise19-mesto, metro13. Tommy faces local -X after boarding.
    // The open door is at +.921 m, behind him. The train faces world -Z.
    const uint32_t wagon = 0x14000, carriage = 0x16000;
    MEM32(PLAYER + 0x98) = wagon;
    MEM32(wagon + 0x10) = 8;
    MEM32(GAME + 0x4c) = MEM32(CAM + 0x120) = carriage;
    MEM32(GAME + 0x5c) = WAGON_VIEW;
    MEM32(carriage + 0xac) = 0x21;
    fam_mat_identity(hle_ptr(carriage + 0x10));
    MEMF(carriage + 0x10) = MEMF(carriage + 0x38) = -1;
    mode = player_controls(wagon, 0, WAGON_VIEW, 0, "mise19-mesto");
    assert(!quest_character_view()); // Wait for the actor to attach too.
    MEM32(MODEL + 0x120) = carriage;
    MEM32(PLAYER + 0x70) = 0x140;
    assert(!quest_character_view());
    MEM32(PLAYER + 0x70) = 1;
    MEMF(PLAYER + 0x30) = -1;
    MEMF(PLAYER + 0x38) = 0;
    display.snap_degrees = 45;
    thirdPerson = 1;
    tracked = identity;
    step(0);
    assert(quest_first_person() && tickCamera[8] == 1 && !facing_wagon_exit());
    step(1);
    step(0);
    assert(thirdPerson && quest_first_person());
    // Physical yaw follows the body exactly once in the moving frame.
    tracked = yaw_origin(identity, -.78539816f);
    step(0);
    assert(fabsf(heading()+45) < .001f && fabsf(tickCamera[8]-.707107f) < .001f);
    tracked = identity;
    step(0);
    for (int i=0; i<4; ++i) {
        rightStick.x = 1;
        step(0);
        rightStick.x = 0;
        step(0);
    }
    assert(fabsf(heading()-90) < .001f && tickCamera[8] < -.999f && !padRightX);
    assert(facing_wagon_exit());

    leftStick.y = .6f;
    step(0);
    control_table();
    for (unsigned i=0; i<sizeof k_foot/sizeof *k_foot; ++i) set(table, &k_foot[i]);
    for (unsigned i=0; i<sizeof k_car/sizeof *k_car; ++i) set(table, &k_car[i]);
    MEMF(pressed+(C_ACTION+SECOND)*4) = MEMF(held+(C_STEER_LEFT+SECOND)*4) = 1;
    __wrap_recomp_game_004F0620();
    assert(fam_analog_walk() && MEMF(held+(C_FORWARD+SECOND)*4) == 1);
    assert(MEMF(pressed+(C_ACTION+SECOND)*4) == 1 && !MEMF(held+(C_STEER_LEFT+SECOND)*4));
    MEM32(PLAYER+0x40c) = 2;
    MEMF(PLAYER+0x420) = 3;
    step(0);
    assert(MEMF(PLAYER+0x420)>0 && MEMF(PLAYER+0x420)<3 && fabsf(MEMF(PLAYER+0x428))<.001f);

    MEM32(PLAYER + 0x70) = 0x141;
    assert(!quest_character_view());
    MEM32(PLAYER + 0x98) = MEM32(GAME + 0x4c) = MEM32(CAM + 0x120) = MEM32(MODEL + 0x120) = 0;
    MEM32(GAME + 0x5c) = WALK_VIEW;
    MEM32(PLAYER + 0x70) = MEM32(PLAYER + 0x40c) = 1;
    assert(quest_character_view() && !quest_first_person());
    thirdPerson = analog_walk = 0;
    leftStick.y = touch.walk_y = 0;
    MEMF(PLAYER+0x30) = MEMF(PLAYER+0x420) = MEMF(PLAYER+0x428) = 0;
    MEMF(PLAYER+0x38) = 1;
}

static void check_fire(XrSpaceLocationFlags flags, int allowed) {
    aimFlags = flags;
    step(0);
    XrPosef pose;
    assert(right_pose(&pose) == allowed);
    trigger_state(allowed);
}

static void gunner_camera(void) {
    truck_seat(1);
    MEM32(PLAYER + 0x1e8) = 3;
    uint32_t parent = MEM32(GAME + 0x4c);
    float base[16], actor[16];
    fam_mat_identity(base);
    handTracked = 1;
    for (int pass=0; pass<2; ++pass) {
        // Mode 23 can precede attachment, or reference a different truck.
        MEM32(CAM + 0x120) = pass ? parent + 0x400 : 0;
        assert(!quest_character_view() && !quest_first_person());
        assert(!player_pov(CAM, base, actor, 0) && !player_pov(CAM, base, actor, 1));
        trigger_state(0);
        MEM32(CAM + 0x120) = parent;
        assert(quest_character_view() && quest_first_person());
        assert(player_pov(CAM, base, actor, 0) == MODEL && base[10] == -1);
        assert(player_pov(CAM, base, actor, 1) == MODEL && base[10] == -1);
        trigger_state(1);
    }
    MEM32(PLAYER + 0x68) = 0;
    assert(!quest_first_person() && !player_pov(CAM, base, actor, 1));
    trigger_state(0);
    MEM32(PLAYER + 0x68) = MODEL;
    handTracked = 0;
    trigger_state(0);
    thirdPerson = 1;
    assert(quest_character_view() && !quest_first_person());
    trigger_state(1); // Original stick aim.
    thirdPerson = 0;
    MEM32(PLAYER + 0x1e8) = 0;
    truck_seat(0);
}

void __real_recomp_game_00432D70(void) {
    MEM32(g_ecx+0x94) += 14;
}

static void takeoff_timer(void) {
    const uint32_t timer=0x1a000, frame=0x1b000, name=0x1c000, mission=0x1d000;
    MEM32(MISSION+0x68) = mission;
    MEM32(timer+0x68) = frame;
    MEM32(frame+0x100) = name;
    strcpy(hle_ptr(name),"odstartovani letadla pri vyprseni limitu");
    strcpy(hle_ptr(mission),"mise16-letiste");
    g_ecx = timer;
    MEM32(timer+0x8c) = 3;
    mode = TOUCH_FOOT;
    MEM32(timer+0x94) = 20000;
    __wrap_recomp_game_00432D70();
    assert(MEM32(timer+0x94) == 20014);
    MEM32(timer+0x94) = 45000;
    for (int i=0; i<2000; ++i) __wrap_recomp_game_00432D70();
    assert(MEM32(timer+0x94) == 45014);
    mode = TOUCH_GUNNER;
    __wrap_recomp_game_00432D70();
    assert(MEM32(timer+0x94) == 45028);
    mode = TOUCH_FOOT;
    strcpy(hle_ptr(mission),"mise16-krajina");
    __wrap_recomp_game_00432D70();
    assert(MEM32(timer+0x94) == 45042);
    strcpy(hle_ptr(mission),"mise16-letiste");
    strcpy(hle_ptr(name),"odstartovani letadla pri priblizeni");
    __wrap_recomp_game_00432D70();
    assert(MEM32(timer+0x94) == 45056);
    MEM32(MISSION+0x68) = 0;
}

static void windscreen(uint32_t car) {
    const uint32_t parts=0x21000, ray=0x24000;
    MEM32(car+0x288) = parts;
    MEM32(car+0x28c) = parts+2*0x34;
    MEM32(car+0x370) = 1;
    for (int i=0; i<2; ++i) {
        uint32_t p=parts+i*0x34, node=0x22000+i*0x1000;
        MEM32(p) = node;
        MEM16(p+0xc) = DEFORM_GLASS;
        MEMF(p+0x20) = 100;
        MEM32(node+0xac) = 1;
        MEM32(node+0x100) = node+0x200;
        strcpy(hle_ptr(node+0x200), i ? "g_car_7.Object07" : "g_car_7.WINDOW1");
    }
    g_ecx = GAME;
    uint32_t sp = g_esp;
    MEMF(ray) = -2;
    MEMF(ray+8) = 120;
    passenger_shot(car,ray);
    assert(!glassHits);
    MEMF(ray+8) = 0;
    MEMF(ray) = -120;
    passenger_shot(car,ray);
    assert(glassHits == 1 && MEMF(parts+0x34+0x20) == 50);
    passenger_shot(car,ray);
    passenger_shot(car,ray);
    assert(glassHits == 2 && !MEMF(parts+0x34+0x20));
    assert(MEMF(parts+0x20) == 100 && g_ecx == GAME && g_esp == sp && MEMF(ray) == -120);
}

static void airport_camera(void) {
    const uint32_t car = 0x20000, chassis = 0x1f000;
    const float vehicle[16] = {0,0,1,0, 0,1,0,0, -1,0,0,0, 38,.66f,-275,1};
    MEM32(PLAYER + 0x98) = MEM32(GAME + 0x58) = car;
    MEM32(PLAYER + 0xac) = 1;
    MEM32(PLAYER + 0x40c) = 9;
    MEM32(PLAYER + 0x1e8) = 3;
    MEM32(GAME + 0x5c) = CHASE_VIEW;
    MEM32(car + 0x10) = 4;
    MEM32(car + 0x68) = chassis;
    MEM32(chassis + 0xac) = 0x21;
    memcpy(hle_ptr(chassis + 0x10), vehicle, sizeof vehicle);
    mode = player_controls(car, 1, CHASE_VIEW, car, "mise16-letiste");
    assert(mode == TOUCH_GUNNER);
    handTracked = 1;
    hand = tracked = identity;
    float base[16], actor[16], render[16];
    // No shots until Tommy's model is parented to Paulie's car.
    assert(!quest_character_view() && !player_pov(CAM, base, actor, 0));
    trigger_state(0);
    MEM32(MODEL + 0x120) = chassis;
    MEMF(MODEL + 0x40) = 37.9f;
    MEMF(MODEL + 0x44) = .27f;
    MEMF(MODEL + 0x48) = -274.65f;
    assert(player_pov(CAM, base, actor, 0) == MODEL);
    assert(player_pov(CAM, render, actor, 1) == MODEL && !memcmp(base, render, sizeof base));
    assert(base[8] == -1 && fabsf(base[12] - 37.875f) < .001f);
    assert(base[13] > 1.7f && base[13] < 1.9f && base[14] == -274.65f);
    windscreen(car);
    trigger_state(1);
    MEM8(PLAYER + 0x1e5) = 0;
    MEM8(PLAYER + 0xada) = 1;
    g_ecx = PLAYER;
    __wrap_recomp_game_005937B0();
    assert(!MEM8(PLAYER + 0x1e5));
    MEM8(PLAYER + 0xada) = 0;
    g_ecx = PLAYER;
    __wrap_recomp_game_005937B0();
    assert(MEM8(PLAYER + 0x1e5));
    handTracked = 0;
    trigger_state(0);
    thirdPerson = 1;
    fam_mat_identity(base);
    assert(!player_pov(CAM, base, actor, 1) && base[10] == 1 && base[12] == 0);
    trigger_state(1);
    thirdPerson = 0;
    MEM32(MODEL + 0x120) = MEM32(GAME + 0x58) = 0;
    fam_mat_identity(hle_ptr(MODEL + 0x10));
    MEM32(PLAYER + 0x1e8) = 0;
    MEM8(PLAYER + 0x1e5) = 0;
    MEM32(PLAYER + 0x40c) = 1;
    truck_seat(0);
}

static void crosshair_aim(void) {
    const uint32_t gun=0x20000, tip=0x20400;
    MEM32(PLAYER+0x564)=gun;
    MEM32(PLAYER+0x210)=tip;
    MEM32(PLAYER+0x1e8)=1;
    MEM8(PLAYER+0x1e5)=1;
    MEM32(gun+0xac)=MEM32(tip+0xac)=0x21;
    fam_mat_identity(hle_ptr(gun+0x10));
    fam_mat_identity(hle_ptr(tip+0x10));
    MEMF(tip+0x48)=.3f;
    handTracked=1;
    hand=tracked=identity;
    tracked.position.x=-.06f; // Lean without moving the controller.
    hand.position=(XrVector3f){.19f,-.16f,-.38f};
    for (int pass=0; pass<3; ++pass) {
        display.crosshair=pass!=1;
        MEM32(GAME+0x5c)=pass==2 ? SCOPE_VIEW : WALK_VIEW;
        g_ecx=PLAYER;
        __wrap_recomp_game_005937B0();
        assert(fabsf(tickGun[12]-.19f)<1e-5f && fabsf(tickGun[13]-1.52f)<1e-5f);
        assert(tickGun[10]==1 && fabsf(tickGun[14]-.5f)<1e-5f);
        if (!pass) {
            // Wall 1 m from the eyes, 32 cm beyond the muzzle.
            assert(fabsf(tickCamera[14]-.8f)<1e-5f);
            float t=(1.12f-tickCamera[14])/tickCamera[10];
            assert(fabsf(tickCamera[12]+t*tickCamera[8]-(-.06f+.25f/10.38f))<1e-5f);
            assert(fabsf(tickCamera[13]+t*tickCamera[9]-(1.68f-.16f/10.38f))<1e-5f);
        } else {
            // Iron sights and the magnified scope retain the barrel axis.
            assert(!memcmp(tickCamera,tickGun,sizeof tickGun));
        }
        assert(!MEMF(CAM+0x44) && !MEMF(gun+0x44));
    }
    handTracked=0;
    hand=tracked=identity;
    MEM32(GAME+0x5c)=WALK_VIEW;
    MEM32(PLAYER+0x564)=MEM32(PLAYER+0x210)=MEM32(PLAYER+0x1e8)=0;
    MEM8(PLAYER+0x1e5)=0;
}

static void third_person_aim(void) {
    const uint32_t hud = 0x6bf980, flags = hud + 0x40a4, gun = 0x20000;
    float exterior[16], weapon[16];
    fam_mat_identity(exterior);
    exterior[13] = 2.2f;
    exterior[14] = -3.f;
    memcpy(hle_ptr(CAM+0x10),exterior,sizeof exterior);
    fam_mat_identity(weapon);
    weapon[12] = .32f;
    memcpy(hle_ptr(gun+0x10),weapon,sizeof weapon);
    MEM32(PLAYER+0x564) = gun;
    MEM32(PLAYER+0x40c) = 2;
    MEMF(PLAYER+0x428) = 3.f;
    analog_walk = 1;
    touch.walk_y = -1;
    thirdPerson = 1;
    // The player already absorbed 30 degrees before R3. Aim another
    // 75 degrees right and 20 degrees up, leaning off the camera axis.
    bodyYaw = .52359878f;
    tracked = yaw_origin(identity, -1.83259571f);
    float s = sinf(.17453293f), c = cosf(.17453293f);
    XrQuaternionf q = tracked.orientation;
    tracked.orientation = (XrQuaternionf){q.w*s, q.y*c, -q.y*s, q.w*c};
    tracked.position.y = .12f;
    hand = yaw_origin(identity, 1.f);
    for (int kind=1; kind<=3; ++kind) {
        MEM32(PLAYER+0x1e8) = kind;
        handTracked = kind != 2;
        display.crosshair = kind != 3;
        assert(!quest_first_person() && !quest_block_fire());
        g_ecx = PLAYER;
        __wrap_recomp_game_005937B0();
        assert(fabsf(tickCamera[8]-.9076734f)<1e-5f);
        assert(fabsf(tickCamera[9]-.3420201f)<1e-5f);
        assert(fabsf(tickCamera[10]-.2432103f)<1e-5f);
        assert(fabsf(tickCamera[13]-2.32f)<1e-5f && tickCamera[14]==-3.f);
        assert(tickFreeAngle && !MEM8(PLAYER+0x1ed));
        assert(!memcmp(tickGun,weapon,sizeof weapon));
        assert(!memcmp(hle_ptr(CAM+0x10),exterior,sizeof exterior));
        assert(heading()==0 && MEMF(PLAYER+0x420)==0 && MEMF(PLAYER+0x428)==3);

        // Replace just the HUD sight, retaining third-person blood effects.
        reticleGap = 0;
        MEM32(flags) = 0x2000020;
        g_ecx = hud;
        __wrap_recomp_game_005FB060();
        assert(drawnFlags==0x2000000 && MEM32(flags)==0x2000020);
        assert((reticleGap>0)==display.crosshair);
        XrPosef pointer;
        assert(reticle_pose(&pointer) && !memcmp(&pointer,&tracked,sizeof pointer));
    }
    // No headset override for scripts, the virtual screen or thrown items.
    for (int i=0; i<3; ++i) {
        MEM8(PLAYER+0x5d) = i!=0;
        stereo = i!=1;
        MEM32(PLAYER+0x1e8) = i==2 ? ITEM_THROWABLE : 1;
        g_ecx = PLAYER;
        __wrap_recomp_game_005937B0();
        XrPosef pointer;
        assert(!tickFreeAngle && !memcmp(tickCamera,exterior,sizeof exterior));
        assert(!reticle_pose(&pointer));
    }
    MEM32(flags) = MEM32(PLAYER+0x564) = MEM32(PLAYER+0x1e8) = 0;
    MEM32(PLAYER+0x40c) = 1;
    MEMF(PLAYER+0x428) = 0;
    fam_mat_identity(hle_ptr(CAM+0x10));
    hand = tracked = identity;
    touch.walk_y = bodyYaw = 0;
    analog_walk = handTracked = thirdPerson = 0;
    display.crosshair = 1;
}

static void scope_camera(void) {
    const uint32_t hud=0x6bf980, flags=hud+0x40a4;
    MEM32(PLAYER+0x1e8)=3;
    for (int third=0; third<2; ++third) {
        thirdPerson=third;
        MEM32(GAME+0x5c)=SCOPE_VIEW;
        assert(quest_first_person());
        float base[16], actor[16];
        fam_mat_identity(base);
        assert(player_pov(CAM,base,actor,1)==MODEL);
        handTracked=0;
        trigger_state(0);
        handTracked=1;
        trigger_state(1);
        MEM32(flags)=0x20020;
        g_ecx=hud;
        __wrap_recomp_game_005FB060();
        assert(!drawnFlags && MEM32(flags)==0x20020);
        stereo=0;
        __wrap_recomp_game_005FB060();
        assert(drawnFlags==0x20020 && !quest_first_person());
        stereo=1;
        MEM32(GAME+0x5c)=WALK_VIEW;
        assert(thirdPerson==third && quest_first_person()==!third);
    }
    thirdPerson=0;
    MEM32(flags)=0;
    MEM32(PLAYER+0x1e8)=0;
}

enum { CONTACT_FRAME=0xbee0 };
static unsigned probes,contactProbe,wallProbe;
static float targetSphere[4], wallY;
void __real_recomp_game_005D5920(void) {
    probes++;
    g_eax=probes==wallProbe ? 0xba00 : probes==contactProbe ? CONTACT_FRAME : 0;
    if (targetSphere[3]>0 && !g_eax) {
        const float *a=APTR(0), *d=APTR(1);
        float gap[3];
        for (int j=0;j<3;++j) gap[j]=targetSphere[j]-a[j];
        float t=fmaxf(0,fminf(1,dot3(gap,d)/dot3(d,d)));
        for (int j=0;j<3;++j) gap[j]-=t*d[j];
        if (dot3(gap,gap)<=targetSphere[3]*targetSphere[3]) g_eax=CONTACT_FRAME;
        if (wallY && a[1]<wallY && a[1]+d[1]>=wallY) g_eax=0xba00;
    }
    g_esp+=28;
}

// Simulate the argument layout of the game's 0x570c6d contact loop,
// including the nested ray and victim callbacks on the same tick.
static void contact_loop(void) {
    uint32_t sp=g_esp;
    for (unsigned i=0;i<MEM32(PLAYER+0x59c);++i) {
        g_ecx=0x647f48;
        g_esp-=28;
        MEM32(g_esp+4)=PLAYER+0x5b0+i*12;
        MEM32(g_esp+8)=sp+0x1c;
        __wrap_recomp_game_005D5920();
        assert(g_esp==sp);
        if (!g_eax) continue;
        assert(g_eax==CONTACT_FRAME);
        g_ecx=MEM32(g_eax+0x44);
        g_esp-=36;
        MEM32(g_esp+4)=1;
        float base=!swing.strike.side && swing.kind!=ITEM_FISTS ? 4 : 10;
        MEMF(g_esp+0x14)=MEM32(PLAYER+0x228)==UINT32_MAX ? 2*base : base;
        MEM32(g_esp+0x18)=PLAYER;
        __wrap_recomp_game_005762A0();
        assert(g_esp==sp);
        MEM8(PLAYER+0x5e0)=0;
        break;
    }
    g_esp+=0xb0;
}

static void contact_feedback(int side);

static void fist_contacts(int side) {
    MEM8(PLAYER+0x5e0)=1;
    float base[16];
    fam_mat_identity(base);
    base[12]=5;
    base[13]=1.68f;
    trace_melee(PLAYER,base,identity);
    assert(swing.strike.side==side && swing.strike.finished);
    // The hand has already come back. Cast out to its furthest position,
    // on the correct side of the body, in positive game Z.
    for (int i=0;i<4;++i) {
        g_esp=0x4000;
        g_esi=i==2 ? 0xc000 : PLAYER;
        g_ecx=0x647f48;
        uint32_t from=g_esi+0x5b0+(i%2)*12, delta=g_esp+(i==3 ? 0x3c : 0x38);
        MEM32(g_esp+4)=from;
        MEM32(g_esp+8)=delta;
        memset(hle_ptr(from),0,12);
        memset(hle_ptr(delta),0,12);
        unsigned before=probes;
        __wrap_recomp_game_005D5920();
        assert(probes==before+(i<2 ? 2 : 1) && g_esp==0x401c);
        if (i<2) {
            assert(fabsf(MEMF(from)-(side ? 5.18f : 4.82f))<.001f);
            assert(fabsf(MEMF(from+4)-(i ? 1.448f : 1.512f))<.001f);
            assert(fabsf(MEMF(from+8)+MEMF(delta+8)-.64f)<.001f);
        } else assert(!MEMF(from) && !MEMF(delta+8));
    }

    contact_feedback(side);
    MEM8(PLAYER+0x5e0)=0;
}

static void contact_feedback(int side) {
    // Damage from another actor, a different hit type and a blocked
    // punch do not pulse. A successful hit pulses once on just one hand.
    const uint32_t npc=0xc000;
    MEMF(npc+0x644)=100;
    MEM8(npc+0x720)=0;
    MEM32(0x4004)=1;
    MEM32(0x4018)=0xb000;
    healthLoss=2;
    hit(npc,0);
    MEM32(0x4018)=PLAYER;
    MEM32(0x4004)=0;
    hit(npc,0);
    MEM32(0x4004)=1;
    healthLoss=0;
    hit(npc,0);
    assert(!hitPulse[0].amplitude && !hitPulse[1].amplitude);
    healthLoss=4;
    hit(npc,0);
    assert(MEMF(npc+0x644)==92 && swing.strike.hit);
    assert(hitPulse[side].amplitude>.5f && !hitPulse[!side].amplitude);
    hitSide=side;
    unsigned count=applied, stops=stopped;
    update_haptics(1);
    frame.predictedDisplayTime+=14000000;
    hit(npc,0);
    update_haptics(1);
    assert(applied==count+1 && stopped==stops);
    frame.predictedDisplayTime+=60000000;
    update_haptics(1);
    assert(stopped==stops+1);
    hitSide=-1;
    MEM32(0x4018)=MEM32(0x4004)=0;
    healthLoss=0;
}

static unsigned weapon_probe(unsigned index,int hitAt) {
    g_esp=0x4000;
    g_ecx=0x647f48;
    g_esi=PLAYER;
    uint32_t from=PLAYER+0x5b0+index*12;
    MEM32(g_esp+4)=from;
    MEM32(g_esp+8)=g_esp+0x38;
    memset(hle_ptr(from),0,12);
    memset(hle_ptr(g_esp+0x38),0,12);
    unsigned before=probes;
    contactProbe=hitAt ? before+hitAt : 0;
    uint8_t window=MEM8(PLAYER+0x5e0);
    MEM8(PLAYER+0x5e0)=1;
    __wrap_recomp_game_005D5920();
    MEM8(PLAYER+0x5e0)=window;
    assert(g_esp==0x401c && g_eax==(hitAt ? CONTACT_FRAME : 0));
    return probes-before;
}

static void contact_power(void) {
    // Use the native probe and damage wrappers in sequence.
    // Only a detailed hit on the same actor during the original
    // contact window may receive the bonus.
    const uint32_t npc=0xc000;
    MEM8(CONTACT_FRAME)=0x40;
    MEM32(CONTACT_FRAME+0x44)=npc;
    MEM8(npc+0x720)=MEM8(npc+0x1000+0x720)=0;
    float actual=swing.strike.speed;
    uint32_t combo=MEM32(PLAYER+0x228);
    uint8_t window=MEM8(PLAYER+0x5e0);
    for (int i=0;i<7;i++) {
        meleeTrace.checked[0]=0;
        swing.strike.speed=i==0 ? 2.f : i==1 ? 3.5f : 6.f;
        MEM32(PLAYER+0x228)=i==3 ? UINT32_MAX : 1;
        assert(weapon_probe(0,3)==3 && meleeTrace.target==npc);
        MEM32(0x4004)=1;
        MEM32(0x4018)=PLAYER;
        MEMF(0x4014)=i==3 ? 20 : 10;
        thirdPerson=i==5;
        MEM8(PLAYER+0x5e0)=i!=6;
        hit(i==4 ? npc+0x1000 : npc,0);
        thirdPerson=0;
        assert(fabsf(meleeDamage-(float[]){10,15,20,20,10,10,10}[i])<.001f);
        assert(!meleeTrace.target && !swing.strike.hit);
        MEMF(0x4014)=10;
        hit(npc,0);
        assert(meleeDamage==10);
    }
    meleeTrace.checked[0]=0;
    MEM32(PLAYER+0x228)=combo;
    MEM8(PLAYER+0x5e0)=window;
    swing.strike.speed=actual;
    MEM8(CONTACT_FRAME)=0;
    MEM32(CONTACT_FRAME+0x44)=0;
}

static void hook_contacts(void) {
    // A right hook goes around the target. Its midpoint lies 8 cm
    // ahead of the chord and must survive even during a walking combo.
    for (int queued=0;queued<=1;++queued) {
        swing=(Swing){0};
        MEM32(PLAYER+0x1e8)=ITEM_FISTS;
        float base[16];
        fam_mat_identity(base);
        handTracked=1;
        hand=tracked=identity;
        fingerInput[1].grip=1;
        float axis[SDL_CONTROLLER_AXIS_MAX]={0};
        for (int i=-3;i<=7;++i) {
            MEM32(PLAYER+0x234)=queued && i<7 ? 1 : UINT32_MAX;
            float t=fmaxf(0,fminf(1,i/6.f));
            hand.position=(XrVector3f){.35f-.36f*t,-.12f,-.35f-.08f*sinf(t*3.141593f)};
            base[12]=.02f*i;
            swing_control(PLAYER,axis,.014f);
            trace_melee(PLAYER,base,identity);
        }
        MeleePath path=meleeTrace.path[0];
        assert(path.count>=3 && swing.strike.side==1 && !swing.pending);
        assert(fabsf(path.point[0][0]-.35f)<.001f);
        float furthest=0;
        for (int j=0;j<path.count;++j) furthest=fmaxf(furthest,path.point[j][2]);
        assert(furthest>.42f);
        base[12]+=.2f;
        trace_melee(PLAYER,base,identity);
        assert(!memcmp(&path,&meleeTrace.path[0],sizeof path));
        assert(weapon_probe(0,0)==(unsigned)path.count); // Includes the approach.
        assert(!weapon_probe(0,0));
        if (queued) {
            wallProbe=probes+1;
            MEM8(0xba00)=0;
            assert(weapon_probe(1,0)==1); // Grip beyond the wall.
            assert(!weapon_probe(1,0));
        } else assert(weapon_probe(1,3)==3);
    }
    hand=identity;
    handTracked=0;
    fingerInput[1].grip=0;
    swing=(Swing){0};
}

static void follow_through(void) {
    float base[16];
    fam_mat_identity(base);
    handTracked=1;
    tracked=hand=identity;
    fingerInput[1].grip=1;
    float axis[SDL_CONTROLLER_AXIS_MAX]={0};
    for (int i=-3;i<=5;++i) {
        hand.position.z=-.3f-fmaxf(0,i*.04f);
        swing_control(PLAYER,axis,.014f);
        trace_melee(PLAYER,base,identity);
        if (i==3) {
            assert(weapon_probe(0,0)==2);
            assert(!weapon_probe(0,0));
        }
    }
    // The first probe already reached .42 m plus 6.5 cm for the knuckles.
    // The second has not been queried and must still cover the whole approach.
    assert(weapon_probe(0,0)==3 && fabsf(MEMF(PLAYER+0x5b8)-.485f)<.001f);
    assert(fabsf(MEMF(0x4040)-.08f)<.001f);
    assert(weapon_probe(1,0)==2 && MEMF(PLAYER+0x5c4)<.4f);
    // Do not connect the next movement through an instant stick turn.
    int samples=swing.strike.count;
    analog[3]=1;
    rightStick.x=1;
    frame.predictedDisplayTime+=frame.predictedDisplayPeriod;
    input();
    assert(pendingTurn && swing.strike.finished && swing.strike.count==samples);
    pendingTurn=0;
    rightStick.x=analog[3]=0;
    frame.predictedDisplayTime+=frame.predictedDisplayPeriod;
    input();
    swing=(Swing){0};
}

static void weapon_contacts(void) {
    // Representative marker layouts. The game packs available nodes,
    // including the crowbar whose first marker is hit2.
    const struct {
        int kind, count;
        float marker[4][3];
    } cases[]={
        {ITEM_BAT,4,{{0,.40f,.67f},{0,.28f,.48f},{0,.16f,.26f},{0,.05f,.08f}}},
        {ITEM_BAT,3,{{0,.13f,.40f},{0,.17f,.28f},{0,.05f,.08f}}},
        {ITEM_BLADE,2,{{0,.22f,0},{0,.13f,0}}},
        {ITEM_BLADE,3,{{.045f,.15f,.08f},{-.045f,.15f,.08f},{0,.18f,0}}}
    };
    const uint32_t root=0x25000;
    float base[16];
    fam_mat_identity(base);
    base[12]=5; base[13]=1.68f;
    // The animated root faces +X far from the controller.
    const float model[16]={0,0,-1,0, 0,1,0,0, 1,0,0,0, 31,2,9,1};
    MEM32(root+0xac)=0x21;
    memcpy(hle_ptr(root+0x10),model,sizeof model);
    MEM32(PLAYER+0x564)=root;
    handTracked=1;
    tracked=identity;
    uint16_t previous=MEM16(PLAYER+0x4a0);
    for (unsigned k=0;k<SDL_arraysize(cases);++k) {
        MEM16(PLAYER+0x4a0)=20+k;
        MEM32(PLAYER+0x1e8)=cases[k].kind;
        MEM32(PLAYER+0x59c)=cases[k].count;
        for (int i=0;i<cases[k].count;++i) {
            uint32_t marker=root+0x200*(i+1);
            MEM32(PLAYER+0x5a0+i*4)=marker;
            MEM32(marker+0xac)=0x21;
            const float *offset=cases[k].marker[i];
            MEMF(marker+0x40)=31+offset[2];
            MEMF(marker+0x44)=2+offset[1];
            MEMF(marker+0x48)=9-offset[0];
        }
        if (!k) {
            // A stationary hand must not replay an old swing when the
            // hit nodes appear or a delayed player tick finally runs.
            for (int delayed=0;delayed<2;++delayed) {
                swing=(Swing){0};
                MEM32(PLAYER+0x59c)=delayed ? cases[k].count : 0;
                hand=identity;
                for (int i=-3;i<=(delayed ? 26 : 6);++i) {
                    float axis[SDL_CONTROLLER_AXIS_MAX]={0};
                    hand.position=(XrVector3f){.02f+.05f*fminf(4,fmaxf(i,0)),-.18f,-.3f};
                    swing_control(PLAYER,axis,.014f);
                    if (!delayed) assert(!trace_melee(PLAYER,base,identity));
                }
                assert(swing.combo==1);
                MEM32(PLAYER+0x59c)=cases[k].count;
                assert(!trace_melee(PLAYER,base,identity));
            }
        }
        // The grip sweeps 36 cm, the tip rotates 90 degrees. Pulling
        // back must not replace the outward arc with the return stroke.
        for (int i=-3;i<=14;++i) {
            float t=fmaxf(0,fminf(1,fminf(i,14-i)/6.f));
            float angle=fmaxf(0,fminf(i,16-i)/8.f);
            hand=yaw_origin(identity,-angle*1.57079633f);
            hand.position=(XrVector3f){.02f+.36f*t,-.18f,-.3f};
            float axis[SDL_CONTROLLER_AXIS_MAX]={0};
            swing_control(PLAYER,axis,.014f);
            trace_melee(PLAYER,base,identity);
        }
        assert(swing.strike.finished && (int)meleeTrace.count==cases[k].count);
        if (!k) contact_power();
        for (int i=0;i<cases[k].count;++i) {
            float offset[3];
            memcpy(offset,cases[k].marker[i],sizeof offset);
            if (cases[k].kind==ITEM_BAT) {
                float y=offset[1],z=offset[2],angle=49*.017453293f;
                offset[0]-=.010f;
                offset[1]=y*cosf(angle)+z*sinf(angle);
                offset[2]=.015f+z*cosf(angle)-y*sinf(angle);
            }
            const MeleePath *path=&meleeTrace.path[i];
            const float *a=path->point[0], *b=path->point[path->count-1];
            assert(fabsf(a[0]-5.02f-offset[0])<.001f && fabsf(a[1]-1.5f-offset[1])<.001f);
            assert(fabsf(a[2]-.3f-offset[2])<.001f);
            assert(fabsf(b[0]-5.38f-offset[2])<.001f && fabsf(b[2]-.3f+offset[0])<.001f);
            if (cases[k].kind==ITEM_BAT && !i) {
                assert(path->count>=3 && path->count<=MAX_SEGMENTS+1);
                assert(weapon_probe(i,3)==3);
                assert(fabsf(MEMF(PLAYER+0x5b0)-a[0])<.001f);
                assert(fabsf(MEMF(0x4038)-(path->point[1][0]-a[0]))<.001f);
                assert(!weapon_probe(i,0)); // No replay on the next tick.
                continue;
            }
            if (k==2) assert(path->count==2);
            if (i==1) {
                // 0x5712ad already closed the window on the preceding
                // marker. The next one must not reach through a wall.
                unsigned before=probes;
                g_esp=0x4000;
                g_esi=PLAYER;
                g_ecx=0x647f48;
                MEM32(g_esp+4)=PLAYER+0x5b0+i*12;
                MEM32(g_esp+8)=g_esp+0x38;
                __wrap_recomp_game_005D5920();
                assert(!g_eax && g_esp==0x401c && probes==before);
                wallProbe=probes+2;
                MEM8(0xba00)=0;
                // Hand clear, blade through scenery. No damage cast.
                assert(weapon_probe(i,0)==2 && !weapon_probe(i,0));
                continue;
            }
            // Actors and vehicles on the approach do not replace the
            // actual sweep with an attack along the weapon shaft.
            wallProbe=probes+2;
            MEM8(0xba00)=0x40;
            // Hit on the last segment. A primary hit must stop the bat
            // before any intermediate paths can override that contact.
            assert(weapon_probe(i,path->count+1)==(unsigned)path->count+1);
            assert(fabsf(MEMF(PLAYER+0x5b0+12*i)+MEMF(0x4038)-b[0])<.001f);
            assert(!weapon_probe(i,0));
        }
        assert(!memcmp(model,hle_ptr(root+0x10),sizeof model));
        contact_feedback(1);
        // No reuse in third person, or after swapping items in the
        // same class even when the engine reuses the model root.
        thirdPerson=1;
        assert(weapon_probe(0,0)==1 && !MEMF(PLAYER+0x5b0));
        thirdPerson=0;
        MEM16(PLAYER+0x4a0)++;
        assert(weapon_probe(0,0)==1 && !MEMF(PLAYER+0x5b0));
    }
    MEM32(PLAYER+0x564)=MEM32(PLAYER+0x59c)=0;
    memset(hle_ptr(PLAYER+0x5a0),0,64);
    MEM16(PLAYER+0x4a0)=previous;
    // Throwables retain the full analog pull and release. A movement
    // alone must never wind up, queue a hit, or arm a throw.
    MEM32(PLAYER+0x1e8)=ITEM_THROWABLE;
    hand=identity;
    for (int i=0;i<15;++i) {
        hand.position.x+=i>3 ? .06f : 0;
        float pull=i>=9 && i<13 ? .86f : 0;
        float axis[SDL_CONTROLLER_AXIS_MAX]={[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]=pull};
        swing_control(PLAYER,axis,.014f);
        assert(axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]==pull && !swing.pending && !swing.strike.speed);
    }
    MEM32(PLAYER+0x1e8)=0;
    handTracked=0;
    hand=identity;
}

static void direct_combo(uint32_t npc) {
    // Swing through alternating arcs while walking. First three blows
    // use speed, the fourth uses Mafia's own finisher. A long gap resets it.
    swing=(Swing){0};
    thirdPerson=0;
    handTracked=1;
    hitSide=1;
    MEM32(PLAYER+0x1e8)=ITEM_BAT;
    MEM32(PLAYER+0x40c)=2;
    uint32_t time=MEM32(GAME+0x2b0c);
    healthLoss=1;
    const unsigned expected[]={1,2,3,4,1,2,1};
    unsigned attacks=0;
    for (int i=-5;i<390;i++) {
        float x=0;
        for (unsigned n=0;n<SDL_arraysize(expected);++n) {
            int start=n*36+(n==6 ? 100 : 0);
            x+=(n%2 ? -1 : 1)*fminf(.28f,fmaxf(0,(i-start)*.049f));
        }
        hand=identity;
        hand.position=(XrVector3f){x,-.18f,-.3f};
        MEM32(GAME+0x2b0c)=time+14*(i+5);
        float axis[SDL_CONTROLLER_AXIS_MAX]={0};
        swing_control(PLAYER,axis,.014f);
        assert(!axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] && !swing.pending);
        float before=MEMF(npc+0x644);
        contactProbe=probes+3;
        g_ecx=PLAYER;
        __wrap_recomp_game_005937B0();
        if (MEMF(npc+0x644)==before) continue;
        assert(attacks<SDL_arraysize(expected) && swing.combo==expected[attacks]);
        assert(fabsf(meleeDamage-(attacks==3 ? 20.f : 15.f))<.001f);
        assert(MEM32(PLAYER+0x228)==UINT32_MAX);
        attacks++;
        update_haptics(0);
    }
    assert(attacks==SDL_arraysize(expected));
    hitSide=-1;
    MEM32(PLAYER+0x40c)=1;
    MEM32(GAME+0x2b0c)=time;
}

// Sweep the actual 2bbat1.4ds marker layout past a small target. Test
// both the approach and later ticks, with the target between hit nodes.
static void bat_contacts(uint32_t npc,uint32_t root) {
    const float yz[][2]={{.39695f,.67370f},{.28392f,.47792f},
                         {.16030f,.26381f},{.05413f,.07992f}};
    float base[16];
    fam_mat_identity(base);
    MEM32(PLAYER+0x59c)=4;
    for (int k=0;k<4;++k) {
        uint32_t node=root+0x200*(k+1);
        MEM32(PLAYER+0x5a0+4*k)=node;
        MEM32(node+0xac)=0x21;
        fam_mat_identity(hle_ptr(node+0x10));
        MEMF(node+0x44)=yz[k][0];
        MEMF(node+0x48)=yz[k][1];
    }
    hitSide=1;
    contactProbe=wallProbe=0;
    for (int k=0;k<3;++k) for (int n=0;n<4;++n) {
        swing=(Swing){0};
        MEMF(npc+0x644)=100;
        float y=(yz[k][0]+yz[k+1][0])*.5f, z=(yz[k][1]+yz[k+1][1])*.5f;
        targetSphere[0]=n==0 ? -.12f : .07f;
        targetSphere[1]=-.2f+.656059f*y+.754710f*z;
        targetSphere[2]=.315f+.656059f*z-.754710f*y+(n==2 ? .15f : 0);
        targetSphere[3]=.055f;
        wallY=n==3 ? targetSphere[1]-.08f : 0;
        for (int i=-4;i<=10;++i) {
            hand=identity;
            hand.position=(XrVector3f){-.2f+.05f*fmaxf(i,0),-.2f,-.3f};
            float axis[SDL_CONTROLLER_AXIS_MAX]={0};
            swing_control(PLAYER,axis,.014f);
            if (!trace_melee(PLAYER,base,identity)) continue;
            melee_contact(PLAYER);
        }
        assert(swing.combo==1 && MEMF(npc+0x644)==(n<2 ? 99 : 100));
        update_haptics(0);
    }
    targetSphere[3]=wallY=0;
    // A short swing driven by the wrist moves the end of the bat much
    // faster than the Touch. The same grip travel alone is not an attack.
    enum { SHORT_ARC, STRAIGHT, WRIST, SPIKE, CROWBAR, THIRD, LEAN, PIVOT, RETURN };
    const int rates[]={36,45,60,72,80,90,120};
    for (unsigned rate=0;rate<SDL_arraysize(rates);++rate) for (int mode=SHORT_ARC;mode<=RETURN;++mode) {
        int hz=rates[rate];
        swing=(Swing){0};
        MEMF(npc+0x644)=100;
        MEM32(PLAYER+0x59c)=mode==CROWBAR ? 3 : 4;
        thirdPerson=mode==THIRD;
        // A target at the end of the arc. In the pivot case the grip
        // is already easing back as the tip finishes the strike.
        float turn=mode==PIVOT ? .85f : mode==RETURN ? .2f : .45f;
        float x=mode==PIVOT ? .073f : mode==RETURN ? .045f : .0555f;
        targetSphere[0]=x-.010f*cosf(turn)-.76888f*sinf(turn);
        targetSphere[1]=-.2f-.010f*sinf(turn)+.76888f*cosf(turn);
        targetSphere[2]=.4574f;
        for (int i=-4;i<=hz/4;++i) {
            float u=fminf(1,fmaxf(0,i/(hz*.075f)));
            float back=fminf(1,fmaxf(0,i/(hz*.075f)-1));
            float follow=mode==PIVOT ? back : 0;
            float angle=mode==STRAIGHT ? 0 : mode==SPIKE ? (i>2 ? .25f : 0) : .25f*(u+follow);
            if (mode==RETURN) angle-=.25f*back;
            // On the return test the target enters range only after the
            // outward pass. Reversing the wrist must not hit it.
            targetSphere[3]=mode==RETURN && !back ? 0 : .055f;
            hand=identity;
            hand.orientation.z=sinf(angle);
            hand.orientation.w=cosf(angle);
            hand.position=(XrVector3f){.15f-(mode==WRIST ? 0 : .105f*u)+.04f*follow,-.2f,-.3f};
            tracked.position.x=mode==LEAN ? -.105f*u : 0;
            float axis[SDL_CONTROLLER_AXIS_MAX]={0};
            swing_control(PLAYER,axis,1.f/hz);
            assert(!axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
            if (trace_melee(PLAYER,base,identity)) {
                assert(swing.strike.side && strike_power(ITEM_BAT,swing.strike.speed)==1);
                melee_contact(PLAYER);
            }
        }
        int expected=mode==SHORT_ARC || mode==PIVOT;
        assert(swing.combo==(expected || mode==RETURN) && MEMF(npc+0x644)==100-expected);
        update_haptics(0);
    }
    targetSphere[3]=0;
    tracked=identity;
    hitSide=-1;
    memset(hle_ptr(PLAYER+0x5a4),0,12);
}

// Pull back 24 cm in 80 ms, then drive through a target in front.
// The pull crosses the normal attack threshold by itself. It must still
// be able to hit, but an empty pull cannot consume the forward strike.
static void windup_contacts(uint32_t npc,uint32_t root) {
    enum { EMPTY, PAUSE, HIT, BLOCK, WALL, RAISE, TURNED, LOOK_DOWN };
    const struct { int kind, count; float y,z; } weapons[]={
        {ITEM_BAT,4,.39695f,.67370f}, {ITEM_BAT,3,.13406f,.40130f},
        {ITEM_BLADE,2,.217f,0}, {ITEM_BLADE,3,.148f,.081f}
    };
    const int rates[]={36,45,60,72,80,90,120};
    uint32_t time=MEM32(GAME+0x2b0c);
    float base[16];
    fam_mat_identity(base);
    tracked=hand=identity;
    handTracked=hitSide=1;
    leftTracked=thirdPerson=0;
    for (unsigned k=0;k<SDL_arraysize(weapons);++k) {
        int kind=weapons[k].kind;
        MEM32(PLAYER+0x1e8)=kind;
        MEM32(PLAYER+0x59c)=weapons[k].count;
        for (int i=0;i<weapons[k].count;++i) {
            uint32_t node=root+0x200*(i+1);
            MEM32(PLAYER+0x5a0+4*i)=node;
            MEM32(node+0xac)=0x21;
            fam_mat_identity(hle_ptr(node+0x10));
            float f=1-i/(float)weapons[k].count;
            MEMF(node+0x44)=weapons[k].y*f;
            MEMF(node+0x48)=weapons[k].z*f;
        }
        for (unsigned r=0;r<SDL_arraysize(rates);++r) for (int mode=EMPTY;mode<=LOOK_DOWN;++mode) {
            int hz=rates[r], contact=mode==HIT || mode==BLOCK || mode==WALL;
            float start=mode==PAUSE ? .28f : .08f;
            // A pause across the combo deadline must reset the chain.
            uint32_t last=mode==PAUSE ? 450 : 1000;
            unsigned previous=mode==HIT ? 3 : 2;
            tracked=mode==TURNED ? yaw_origin(identity,1.5707963f) : identity;
            // Same quarter turn, now looking straight down at the hands.
            if (mode==LOOK_DOWN) tracked.orientation=(XrQuaternionf){-.5f,.5f,.5f,.5f};
            swing=(Swing){.direct=1,.owner=PLAYER,.kind=kind,.item=MEM16(PLAYER+0x4a0),
                          .combo=previous,.lastAttack=last};
            MEMF(npc+0x644)=100;
            healthLoss=1;
            int pulled=0,forward=0;
            for (int i=-4;i<=(start+.14f)*hz;++i) {
                float t=i/(float)hz;
                float d=.24f*fminf(1,fmaxf(0,t/.08f))-.48f*fminf(1,fmaxf(0,(t-start)/.12f));
                hand.position=(XrVector3f){.15f,-.2f,-.45f};
                if (mode==RAISE) hand.position.y+=d;
                else if (mode==TURNED || mode==LOOK_DOWN) hand.position.x+=d;
                else hand.position.z+=d;
                MEM32(GAME+0x2b0c)=1500+i*1000/hz;
                float axis[SDL_CONTROLLER_AXIS_MAX]={0};
                swing_control(PLAYER,axis,1.f/hz);
                assert(!axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
                if (!trace_melee(PLAYER,base,identity)) continue;
                int drive=d<-.05f;
                if (drive) forward++;
                if (!drive && t<=.08f) pulled++;
                if (!contact && !drive && t<=.08f)
                    assert(swing.combo==previous && swing.lastAttack==last);
                healthLoss=mode==BLOCK && !drive ? 0 : 1;
                wallProbe=mode==WALL && !drive ? probes+1 : 0;
                contactProbe=drive || mode==HIT || mode==BLOCK ? probes+3 : 0;
                melee_contact(PLAYER);
                if (contact && !drive) assert(swing.cooldown>0);
            }
            assert(pulled && !!forward==!contact);
            assert(MEMF(npc+0x644)==(mode==BLOCK || mode==WALL ? 100 : 99));
            if (contact) assert(swing.cooldown>0);
            assert(swing.combo==(mode==PAUSE ? 1 : previous+(mode!=WALL)));
            if (mode==HIT) assert(meleeDamage==20);
            update_haptics(0);
        }
    }
    tracked=identity;
    hitSide=-1;
    contactProbe=wallProbe=0;
    MEM32(GAME+0x2b0c)=time;
    memset(hle_ptr(PLAYER+0x5a4),0,12);
}

static void direct_contacts(void) {
    enum { IMMEDIATE, FOLLOW_THROUGH, BLOCKED, WALL, EXTERIOR };
    const uint32_t npc=0xc000, root=0x25000, marker=root+0x200;
    const int kinds[]={ITEM_FISTS,ITEM_KNUCKLES,ITEM_BLADE,ITEM_BAT};
    uint32_t combo=MEM32(PLAYER+0x228);
    MEM32(PLAYER+0x228)=UINT32_MAX; // Stale charged clip must not leak into a new gesture.
    MEM32(PLAYER+0x59c)=1;
    MEM32(PLAYER+0x5a0)=marker;
    MEM32(PLAYER+0x564)=root;
    MEM32(root+0xac)=MEM32(marker+0xac)=0x21;
    fam_mat_identity(hle_ptr(root+0x10));
    fam_mat_identity(hle_ptr(marker+0x10));
    MEMF(marker+0x48)=.4f;
    MEM8(0xba00)=0;
    MEM8(CONTACT_FRAME)=0x40;
    MEM32(CONTACT_FRAME+0x44)=npc;
    MEM32(PLAYER+0x5b0)=0x12345678;
    MEM32(PLAYER+0x234)=1; // Upper body busy for the entire test.
    tracked=identity;
    for (int k=0;k<4;++k) for (int scenario=IMMEDIATE;scenario<=EXTERIOR;++scenario) {
        int kind=kinds[k], fist=punch_item(kind), side=kind!=ITEM_FISTS;
        swing=(Swing){0};
        handTracked=side;
        leftTracked=!side;
        fingerInput[side].grip=1;
        MEM32(PLAYER+0x1e8)=kind;
        MEMF(npc+0x644)=100;
        healthLoss=scenario==BLOCKED ? 0 : 4;
        unsigned start=contactTicks, pulses=applied;
        hitSide=side;
        thirdPerson=scenario==EXTERIOR;
        int contacted=0, pressed=0;
        for (int i=-4;i<38;++i) {
            hand=leftHand=identity;
            float d=fminf(.32f,fmaxf(0,.049f*i));
            hand.position=leftHand.position=(XrVector3f){.15f+(fist ? 0 : d),-.2f,-.30f-(fist ? d : 0)};
            float axis[SDL_CONTROLLER_AXIS_MAX]={0};
            if (thirdPerson && i==7) MEM32(PLAYER+0x234)=UINT32_MAX;
            swing_control(PLAYER,axis,.014f);
            pressed+=axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]>0;
            int ready=scenario!=FOLLOW_THROUGH || contactTicks>start;
            wallProbe=scenario==WALL ? probes+1 : 0;
            contactProbe=ready ? probes+(kind==ITEM_FISTS && contactTicks==start ? 2 : 3) : 0;
            g_ecx=PLAYER;
            g_esi=0xabab;
            g_esp=0x4000;
            __wrap_recomp_game_005937B0();
            assert(g_esi==0xabab && g_esp==0x4000);
            assert(MEM32(PLAYER+0x5b0)==0x12345678 && !MEM8(PLAYER+0x5e0));
            assert(MEM32(PLAYER+0x228)==UINT32_MAX);
            if (thirdPerson || !swing.strike.speed) continue;
            assert(!swing.pending && !swing.pulse);
            if (scenario==WALL) assert(!swing.strike.hit);
            else if (ready && !contacted) {
                contacted=1;
                assert(swing.strike.hit && !meleeTrace.target);
                assert(meleeDamage>10 && meleeDamage<20);
                assert(!!hitPulse[side].amplitude==(scenario!=BLOCKED));
            }
            // A second simulation step on this frame must never hit again.
            unsigned before=contactTicks;
            g_ecx=PLAYER;
            __wrap_recomp_game_005937B0();
            assert(contactTicks==before);
        }
        unsigned damaged=scenario==IMMEDIATE || scenario==FOLLOW_THROUGH;
        assert(!!pressed==thirdPerson && contacted==(damaged || scenario==BLOCKED));
        if (scenario==WALL) assert(contactTicks>start);
        else assert(contactTicks-start==(thirdPerson ? 0 : 1+(scenario==FOLLOW_THROUGH)));
        assert(MEMF(npc+0x644)==(damaged ? 96 : 100));
        MEM32(PLAYER+0x234)=1;
        assert(applied-pulses==damaged);
        update_haptics(0);
        hitSide=-1;
        fingerInput[side].grip=0;
    }
    direct_combo(npc);
    bat_contacts(npc,root);
    windup_contacts(npc,root);
    handTracked=leftTracked=0;
    healthLoss=0;
    contactProbe=0;
    MEM8(CONTACT_FRAME)=0;
    MEM32(CONTACT_FRAME+0x44)=0;
    MEM32(PLAYER+0x228)=combo;
    MEM32(PLAYER+0x234)=UINT32_MAX;
    MEM32(PLAYER+0x1e8)=MEM32(PLAYER+0x564)=MEM32(PLAYER+0x59c)=0;
    MEM32(PLAYER+0x5a0)=MEM32(PLAYER+0x5b0)=0;
    swing=(Swing){0};
}

static void support_controls(void) {
    const uint32_t gun=0x20000, tip=0x20400;
    uint16_t saved=MEM16(PLAYER+0x4a0);
    MEM32(PLAYER+0x564)=gun;
    MEM8(PLAYER+0x1e5)=1;
    MEM32(gun+0xac)=MEM32(tip+0xac)=0x21;
    fam_mat_identity(hle_ptr(gun+0x10));
    fam_mat_identity(hle_ptr(tip+0x10));
    MEMF(tip+0x40)=.02f;
    MEMF(tip+0x44)=.05f;
    leftTracked=handTracked=1;
    hand=leftHand=tracked=identity;
    hand.orientation.z=hand.orientation.w=sqrtf(.5f);
    for (int k=0;k<4;++k) {
        swing=(Swing){0};
        MEM32(PLAYER+0x210)=k ? tip : 0;
        MEM16(PLAYER+0x4a0)=(uint16_t[]){4,10,14,9}[k];
        MEM32(PLAYER+0x1e8)=(unsigned[]){ITEM_BAT,3,2,1}[k];
        MEMF(tip+0x48)=(float[]){0,.517f,.819f,.1876f}[k];
        for (int i=-4;i<12;++i) {
            float axis[SDL_CONTROLLER_AXIS_MAX]={0};
            float fire=k==3 && i>=1 && i<=5 ? .94f : 0;
            axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]=fire;
            float t=fmaxf(i,0)*.05f;
            hand.position=(XrVector3f){.06f,-.2f,-.3f-t};
            leftHand.position=hand.position;
            // 90 degree roll around the controller ray. Include the
            // gun's lateral muzzle offset in the support location.
            leftHand.position.x+=(float[]){-.1009f,.07205f,.048f,.01f}[k];
            leftHand.position.y+=(float[]){-.02748f,-.03997f,-.041f,-.10f}[k];
            leftHand.position.z-=(float[]){.03121f,.26836f,.310f,.02f}[k];
            fingerInput[0].grip=i>=-2 && i<7;
            swing_control(PLAYER,axis,.014f);
            assert(axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]==fire);
            // Gun geometry becomes available on the first player tick.
            // After that, squeezing or releasing cannot arm a left jab.
            if (!k || i>-4) assert(!swing.hand[0].sampled);
            if (k) {
                g_ecx=PLAYER;
                __wrap_recomp_game_005937B0();
                assert(fabsf(swing.gun.x+.02f)<.0001f && fabsf(swing.gun.y+.05f)<.0001f);
                assert(fabsf(swing.gun.barrel-MEMF(tip+0x48))<.0001f);
                assert(!swing.strike.speed);
                if (k==2 || k==3) {
                    // The grip cannot tilt the barrel or move its ray.
                    assert(fabsf(tickGun[8])+fabsf(tickGun[9])<.0001f && tickGun[10]>.9999f);
                    assert(fabsf(tickGun[12]-.11f)<.0001f);
                }
            }
        }
        if (!k) assert(swing.strike.speed && swing.strike.side && strike_kind(&swing)==ITEM_BAT);
        if (k) {
            // Repeat after a menu transition with tracking still lost.
            // There is no previous pose of the gun in that case.
            XrVector3f grip=leftHand.position;
            for (int resume=0;resume<3;++resume) {
                fingerInput[0].grip=resume!=2;
                float axis[SDL_CONTROLLER_AXIS_MAX]={0};
                if (resume) swing_control(0,axis,.014f);
                for (int i=-3;i<=2;++i) {
                    handTracked=i==2;
                    leftHand.position.z=grip.z+.035f*(2-fmaxf(i,0));
                    swing_control(PLAYER,axis,.014f);
                    // The right controller returns as the left hand
                    // reaches the grip. This is not a 7 cm jab.
                    assert(!swing.strike.speed && !swing.combo && !swing.cooldown);
                    assert(swing.hand[0].sampled==!handTracked);
                    g_ecx=PLAYER;
                    __wrap_recomp_game_005937B0();
                    if (!handTracked)
                        assert(!memcmp(tickGun,hle_ptr(gun+0x10),sizeof tickGun));
                }
            }
            assert(supporting_weapon(hand,leftHand));
            if (k==2) {
                // On the Mosin the hand releases 20 cm from the new
                // fore-end position, even at the edge farthest from gun1.
                leftHand.position.y-=.195f;
                assert(supporting_weapon(hand,leftHand));
                leftHand.position.y-=.010f;
                assert(!supporting_weapon(hand,leftHand));
                leftHand.position=grip;
            }
            MEM32(PLAYER+0x210)=0;
            assert(!supporting_weapon(hand,leftHand));
            MEM32(PLAYER+0x210)=tip;
            MEM32(PLAYER+0x564)=tip;
            assert(!supporting_weapon(hand,leftHand));
            MEM32(PLAYER+0x564)=gun;
        }
        // With the same weapon, pull away, close the hand and jab.
        fingerInput[0].grip=1;
        for (int i=-23;i<=4;++i) {
            float axis[SDL_CONTROLLER_AXIS_MAX]={0};
            leftHand.position=(XrVector3f){-.30f,-.1f,-.3f-.04f*fmaxf(i,0)};
            swing_control(PLAYER,axis,.014f);
        }
        assert(swing.strike.speed && !swing.strike.side && strike_kind(&swing)==ITEM_FISTS);
    }
    fingerInput[0].grip=0;
    MEM16(PLAYER+0x4a0)=saved;
    MEM32(PLAYER+0x564)=MEM32(PLAYER+0x210)=MEM32(PLAYER+0x1e8)=0;
    MEM8(PLAYER+0x1e5)=0;
    handTracked=leftTracked=0;
    hand=leftHand=identity;
    swing=(Swing){0};
}

static void brass_contacts(void) {
    float base[16];
    fam_mat_identity(base);
    uint16_t saved=MEM16(PLAYER+0x4a0);
    MEM16(PLAYER+0x4a0)=2;
    MEM32(PLAYER+0x1e8)=ITEM_KNUCKLES;
    handTracked=1;
    tracked=hand=identity;
    hand.orientation.z=hand.orientation.w=sqrtf(.5f);
    for (int i=-3;i<8;++i) {
        float axis[SDL_CONTROLLER_AXIS_MAX]={0};
        hand.position=(XrVector3f){.1f,-.2f,-.3f-.04f*fmaxf(i,0)};
        swing_control(PLAYER,axis,.014f);
        trace_melee(PLAYER,base,identity);
    }
    assert(meleeTrace.count==2 && swing.strike.side);
    for (int i=0;i<2;++i) {
        const MeleePath *path=meleeTrace.path+i;
        const float *p=path->point[path->count-1];
        float y=i ? -.026f : .0285f, z=i ? .0556f : .0693f;
        float a=9*.017453293f;
        assert(fabsf(p[0]-(.104f-.8f*(y*cosf(a)+z*sinf(a))))<.0001f);
        assert(fabsf(p[1]+.194f)<.0001f);
        assert(fabsf(p[2]-(.573f+.8f*(z*cosf(a)-y*sinf(a))))<.0001f);
    }
    // On the very first sweep the brass already protrudes beyond the
    // grip. A thin wall in that gap must stop both probes.
    MEM8(0xba00)=0;
    for (int i=0;i<2;++i) {
        wallProbe=probes+2;
        assert(weapon_probe(i,0)==2);
        assert(fabsf(MEMF(PLAYER+0x5b8+12*i)-.293f)<.0001f);
    }
    wallProbe=0;
    handTracked=0;
    hand=identity;
    MEM16(PLAYER+0x4a0)=saved;
    MEM32(PLAYER+0x1e8)=0;
    swing=(Swing){0};
}

static void offhand_contacts(void) {
    const uint32_t npc=0xc000, first=0x25200, second=0x25400;
    uint16_t saved=MEM16(PLAYER+0x4a0);
    MEM32(PLAYER+0x570)=first;
    MEM32(PLAYER+0x56c)=second;
    MEM32(first+0xac)=MEM32(second+0xac)=0x21;
    fam_mat_identity(hle_ptr(first+0x10));
    fam_mat_identity(hle_ptr(second+0x10));
    MEM8(CONTACT_FRAME)=0x40;
    MEM32(CONTACT_FRAME+0x44)=npc;
    tracked=leftHand=identity;
    thirdPerson=handTracked=0;
    leftTracked=1;
    hitSide=0;
    healthLoss=4;
    fingerInput[0].grip=1;
    for (unsigned kind=1;kind<=ITEM_BAT;++kind) {
        swing=(Swing){0};
        MEM32(PLAYER+0x1e8)=kind;
        MEM16(PLAYER+0x4a0)=20+kind;
        unsigned count=kind==ITEM_BAT ? 4 : kind==ITEM_BLADE ? 3 : kind==ITEM_KNUCKLES ? 2 : 0;
        MEM32(PLAYER+0x59c)=count;
        for (int i=0;i<4;++i) MEM32(PLAYER+0x5a0+i*4)=0x26000+i*0x200;
        MEMF(npc+0x644)=100;
        unsigned start=contactTicks, pulses=applied;
        for (int i=-4;i<=14;++i) {
            leftHand.position=(XrVector3f){-.19f,-.2f,-.30f-.035f*fmaxf(0,i)};
            float axis[SDL_CONTROLLER_AXIS_MAX]={0};
            swing_control(PLAYER,axis,.014f);
            assert(!axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]);
            contactProbe=probes+2;
            g_ecx=PLAYER;
            g_esi=0xabab;
            g_esp=0x4000;
            __wrap_recomp_game_005937B0();
            assert(g_esi==0xabab && g_esp==0x4000);
            assert(MEM16(PLAYER+0x4a0)==20+kind && MEM32(PLAYER+0x1e8)==kind);
            assert(MEM32(PLAYER+0x59c)==count);
            for (unsigned j=0;j<4;++j) assert(MEM32(PLAYER+0x5a0+j*4)==0x26000+j*0x200);
        }
        assert(contactTicks==start+1 && swing.strike.hit && !swing.strike.side);
        assert(applied==pulses+1 && MEMF(npc+0x644)==96);
        assert(fabsf(meleeDamage-4*strike_power(ITEM_FISTS,2.5f))<.001f);
        update_haptics(0);
    }
    hitSide=-1;
    leftTracked=healthLoss=contactProbe=0;
    fingerInput[0].grip=0;
    MEM8(CONTACT_FRAME)=MEM32(CONTACT_FRAME+0x44)=0;
    MEM32(PLAYER+0x570)=MEM32(PLAYER+0x56c)=0;
    MEM32(PLAYER+0x1e8)=MEM32(PLAYER+0x59c)=0;
    memset(hle_ptr(PLAYER+0x5a0),0,16);
    MEM16(PLAYER+0x4a0)=saved;
    swing=(Swing){0};
}

static void bare_fist_controls(void) {
    assert(MEM32(GAME+0x5c)==WALK_VIEW && active_character()==PLAYER);
    MEM32(PLAYER+0x40c)=1;
    MEM32(PLAYER+0x234)=UINT32_MAX;
    tracked=identity;
    // Even with no tracking, pressing or releasing the trigger never
    // attacks. Drawing a gun still requires releasing a held trigger.
    int melee[]={ITEM_FISTS,ITEM_KNUCKLES,ITEM_BLADE,ITEM_BAT};
    for (int i=0;i<4;++i) {
        MEM32(PLAYER+0x1e8)=melee[i];
        analog[1]=1;
        step(0);
        assert(padFire==-32767 && fingerInput[1].trigger==1);
        MEM32(PLAYER+0x1e8)=1;
        step(0);
        assert(padFire==-32767);
        analog[1]=0;
        step(0);
        analog[1]=1;
        step(0);
        assert(padFire==32767);
        analog[1]=0;
        step(0);
    }
    for (int item=0;item<4;++item) for (int side=0;side<2;++side) {
        int kind=melee[item];
        MEM32(PLAYER+0x1e8)=kind;
        for (int closed=0;closed<2;++closed) {
            swing=(Swing){0};
            handTracked=side;
            leftTracked=!side;
            int wasDown=0,pressed=0,released=0;
            fingerInput[side].grip=closed;
            for (int i=0;i<16;++i) {
                float reach=.055f*fmaxf(0,fminf(i-3,13-i));
                hand=leftHand=identity;
                hand.position=leftHand.position=(XrVector3f){side ? .18f : -.18f,-.2f,-.30f-reach};
                float axis[SDL_CONTROLLER_AXIS_MAX]={[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]=1};
                swing_control(PLAYER,axis,.014f);
                int down=axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]>0;
                pressed+=down && !wasDown;
                released+=!down && wasDown;
                wasDown=down;
            }
            int expected=side && kind!=ITEM_FISTS ? 1 : closed;
            assert(!pressed && !released);
            assert(!!swing.strike.speed==expected && !swing.pending);
            if (kind==ITEM_FISTS && closed) fist_contacts(side);
        }
    }
    handTracked=leftTracked=0;
    MEM32(PLAYER+0x1e8)=ITEM_FISTS;
    swing=(Swing){0};
    step(0);
}

static void hand_tracking(void) {
    const XrSpaceLocationFlags valid = XR_SPACE_LOCATION_POSITION_VALID_BIT |
                                      XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    const XrSpaceLocationFlags pos = XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    const XrSpaceLocationFlags rot = XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    MEM32(PLAYER + 0x1e8) = 1;
    check_fire(valid | pos | rot, 1);
    assert(!leftTracked);
    leftFlags=valid | pos | rot;
    check_fire(valid, 0);
    assert(leftTracked && leftHand.position.x==-.25f);
    leftFlags=valid;
    check_fire(valid | pos, 0);
    assert(!leftTracked);
    check_fire(valid | rot, 0);
    check_fire(0, 0);
    check_fire(valid | pos | rot, 1);
    MEM32(PLAYER + 0x1e8) = 0;
    analog[0]=.27f; analog[1]=.44f;
    analog[2]=.18f; analog[3]=.32f;
    input();
    assert(fingerInput[0].trigger==.27f && fingerInput[1].trigger==.44f);
    assert(fingerInput[0].grip==.18f && fingerInput[1].grip==.32f);
    memset(analog,0,sizeof analog);
    input();
    assert(!fingerInput[0].grip && !fingerInput[1].trigger);
}

static void focus_loss(void) {
    rightStick.x = 1;
    step(0);
    assert(fabsf(heading() - 45) < .001f);
    state = XR_SESSION_STATE_VISIBLE;
    step(0);
    state = XR_SESSION_STATE_FOCUSED;
    stickActive = 0;
    step(0);
    stickActive = 1;
    step(0);
    assert(fabsf(heading() - 45) < .001f);
    // Rolling the stick around the edge is not a release.
    rightStick = (XrVector2f){0, 1};
    step(0);
    rightStick = (XrVector2f){-1, 0};
    step(0);
    assert(fabsf(heading() - 45) < .001f);
    rightStick.x = 0;
    step(0);
    rightStick.x = -1;
    step(0);
    assert(fabsf(heading()) < .001f);
    syncResult = XR_SESSION_NOT_FOCUSED;
    step(0);
    syncResult = XR_SUCCESS;
    step(0);
    assert(fabsf(heading()) < .001f);
    // Both state changes may arrive before the next input sample.
    rightStick.x = 0;
    step(0);
    static const XrSessionState overlay[] = {XR_SESSION_STATE_VISIBLE, XR_SESSION_STATE_FOCUSED, 0};
    strcpy(testKey, "stickdown");
    sessionEvents = overlay;
    assert(events());
    assert(!testKey[0]);
    rightStick.x = 1;
    step(0);
    assert(fabsf(heading()) < .001f);
    rightStick.x = 0;
    step(0);
}

int main(void) {
    g_mem_base = (ptrdiff_t)guest;
    touch_profile();
    MEM32(0x63788c) = MISSION;
    MEM32(MISSION + 0x24) = GAME;
    MEM32(GAME + 0xe4) = MEM32(GAME + 0x54) = PLAYER;
    MEM32(GAME + 0x50) = CAM;
    MEM32(GAME + 0x5c) = WALK_VIEW;
    MEM32(PLAYER + 0x68) = MODEL;
    MEM8(PLAYER + 0x5d) = 1;
    MEMF(PLAYER + 0x38) = 1;
    MEM32(MODEL + 0xac) = MEM32(CAM + 0xac) = 0x21;
    for (int i = 0; i < 4; ++i)
        MEMF(MODEL + 0x10 + i * 20) = MEMF(CAM + 0x10 + i * 20) = 1;
    for (int i = 0; i < ActionCount; ++i)
        actions[i] = (XrAction)(uintptr_t)(i + 1);
    pad = (SDL_Joystick *)guest;
    session = (XrSession)(uintptr_t)1;
    head = (XrSpace)(uintptr_t)2;
    rightAim = (XrSpace)(uintptr_t)3;
    leftAim = (XrSpace)(uintptr_t)4;
    stereo = frame.shouldRender = 1;
    frame.predictedDisplayPeriod = 14000000;
    state = XR_SESSION_STATE_FOCUSED;
    anchor = identity;
    controls_restore(&display,1,-1);
    actor_shadow();
    steering_after_transfer();
    crosshair_aim();
    third_person_aim();
    lens_flares();
    newspaper_cuts();
    armory_chair();
    port_cargo();
    checkpoint_fade();
    dialogue_subtitles();
    blood_effects();
    hit_reactions();
    jump_launch();
    jump_feedback();
    jump_camera();
    jump_items();
    foot_actions();
    camera_switch();
    scripted_camera();
    pickup_camera();
    pickup_items();
    wagon_exit();
    for (int third = 0; third < 2; ++third) {
        assert(thirdPerson == third);
        scripted_turns();
        stick_turns();
        step(1);
        step(0);
    }
    assert(!thirdPerson);
    gunner_camera();
    takeoff_timer();
    airport_camera();
    scope_camera();
    hand_tracking();
    focus_loss();
    touch_haptics();
    bare_fist_controls();
    hook_contacts();
    follow_through();
    weapon_contacts();
    support_controls();
    brass_contacts();
    direct_contacts();
    offhand_contacts();
    XrSwapchainImageOpenGLESKHR image = {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR, .image=5};
    images = &image;
    attach = mock_attach;
    running = 1;
    nextTime = frame.predictedDisplayTime + frame.predictedDisplayPeriod;
    start_renderer();
    recenter();
    third_person_turn_frame();
    hidden_frames();
    puts("Quest OpenXR checks passed");
}
