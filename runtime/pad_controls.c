/*
 * pad_controls.c - gamepad bindings in the game's own controls table.
 *
 * Mafia binds each of its 60 controls to a key, a mouse input or a joystick
 * input (G_LoadSaveClass::bindings, a profile's table; ApplyControls hands it
 * to C_controls). Its defaults are keyboard and mouse only. Before each
 * ApplyControls (Game.exe 0x607A60) this fills in the gamepad's bindings for
 * a group that has none: the on-foot controls when none of them uses the
 * joystick, the car controls while they still hold the stock joystick
 * defaults. Keyboard primaries stay; the gamepad takes the second column, and
 * the one-column controls. Anything the player rebinds in Options > Controls
 * is kept, since a group is filled only once. Quest remaps physical inputs
 * before the virtual pad and supplies its own fixed pad table at apply time.
 *
 * The layout follows the console one (and the community Steam Input layout
 * for the PC game): the controller is an Xbox 360 pad (dinput8.c's joystick).
 */
#include <stdio.h>
#include <stdlib.h>
#include "win32hle.h"
#include "recomp_types.h"
#ifdef FAMILIA_QUEST
#include <math.h>
#include <string.h>
#include "quest.h"
#endif

void recomp_game_00607A60_orig(void);

/* the controls' indices (CTRL_*, after the controls menus) */
enum {
    C_FORWARD = 0x00, C_BACKWARD = 0x02, C_LEFT = 0x04, C_RIGHT = 0x06, C_WALK = 0x08, C_ACTION = 0x0A,
    C_FIRE = 0x0C, C_CROUCH = 0x0E, C_JUMP = 0x10, C_AIM = 0x12, C_CYCLE_UP = 0x14, C_CYCLE_DOWN = 0x16,
    C_INVENTORY = 0x18, C_HIDE_WEAPON = 0x19, C_DROP_WEAPON = 0x1A, C_TOGGLE_RUN = 0x1B, C_RELOAD = 0x1C,
    C_SNIPER = 0x1D, C_OBJECTIVES = 0x1E, C_MAP = 0x1F,
    C_ACCELERATE = 0x21, C_BRAKE = 0x23, C_STEER_LEFT = 0x25, C_STEER_RIGHT = 0x27, C_HANDBRAKE = 0x29,
    C_LIMITER = 0x2B, C_GEAR_UP = 0x2D, C_GEAR_DOWN = 0x2F, C_HORN = 0x31, C_LOOK_LEFT = 0x33,
    C_LOOK_RIGHT = 0x35, C_CLUTCH = 0x37, C_GEARING = 0x39, C_CAMERA = 0x3A,
    SECOND = 1, CAR_FIRST = 0x21, NUM = 60,
};
#define DEV_NONE 0
#define DEV_JOY 3
#define HALF_FULL 0
#define HALF_POS 1
#define HALF_NEG 2
/* joystick codes: an axis is its JOY_* (X Y Z Rx Ry Rz), a button 0x100 + n, POV 0's directions 0x200 + bits */
enum { AX_LX = 0, AX_LY = 1, AX_LT = 2, AX_RX = 3, AX_RY = 4, AX_RT = 5 };
#define BTN(n) (0x100 + (n))
enum { B_A, B_B, B_X, B_Y, B_LB, B_RB, B_BACK, B_START, B_L3, B_R3, B_LT, B_RT };
#define POV_UP 0x201
#define POV_RIGHT 0x202
#define POV_DOWN 0x204
#define POV_LEFT 0x208

typedef struct { int index; int code; int half; } pad_bind;
static const pad_bind k_foot[] = {
    { C_FORWARD + SECOND, AX_LY, HALF_NEG }, { C_BACKWARD + SECOND, AX_LY, HALF_POS },
    { C_LEFT + SECOND, AX_LX, HALF_NEG },    { C_RIGHT + SECOND, AX_LX, HALF_POS },
    { C_ACTION + SECOND, BTN(B_Y), 0 },      /* use, enter and leave cars */
    { C_FIRE + SECOND, BTN(B_RT), 0 },
    { C_CROUCH + SECOND, BTN(B_RB), 0 },
    { C_JUMP + SECOND, BTN(B_X), 0 },
    { C_CYCLE_UP + SECOND, POV_RIGHT, 0 },   { C_CYCLE_DOWN + SECOND, POV_LEFT, 0 },
    { C_INVENTORY, BTN(B_LB), 0 },
    { C_HIDE_WEAPON, POV_UP, 0 },            { C_DROP_WEAPON, POV_DOWN, 0 },
    { C_TOGGLE_RUN, BTN(B_L3), 0 },
    { C_RELOAD, BTN(B_B), 0 },
    { C_SNIPER, BTN(B_LT), 0 },
    { C_OBJECTIVES, BTN(B_R3), 0 },
    { C_MAP, BTN(B_BACK), 0 },
};
static const pad_bind k_car[] = {
    { C_ACCELERATE + SECOND, AX_RT, HALF_POS }, { C_BRAKE + SECOND, AX_LT, HALF_POS },
    { C_STEER_LEFT + SECOND, AX_LX, HALF_NEG }, { C_STEER_RIGHT + SECOND, AX_LX, HALF_POS },
    { C_HANDBRAKE + SECOND, BTN(B_X), 0 },
    { C_LIMITER + SECOND, BTN(B_B), 0 },
    { C_GEAR_UP + SECOND, POV_RIGHT, 0 },       { C_GEAR_DOWN + SECOND, POV_LEFT, 0 },
    { C_HORN + SECOND, BTN(B_L3), 0 },
    { C_LOOK_LEFT + SECOND, BTN(B_LB), 0 },     { C_LOOK_RIGHT + SECOND, BTN(B_RB), 0 },
    { C_GEARING, POV_DOWN, 0 },
    { C_CAMERA, BTN(B_R3), 0 },
};

/* S_control: int half; ushort device; ushort code; int joy */
#define BIND(t, i) ((t) + (uint32_t)(i) * 12u)
static void set(uint32_t table, const pad_bind *b) {
    uint32_t e = BIND(table, b->index);
    MEM32(e) = (uint32_t)b->half;
    MEM16(e + 4) = DEV_JOY;
    MEM16(e + 6) = (uint16_t)b->code;
    MEM32(e + 8) = 0;
}

/* void G_LoadSaveClass::ApplyControls()  -- Game.exe 0x607A60, thiscall */
void fam_native_apply_controls(void) {
    uint32_t table = g_ecx + 0x1F4;                       /* bindings[NUM_CONTROLS] */
#ifdef FAMILIA_QUEST
    /* ApplyControls copies the entries to C_controls. Old PC joystick
     * overrides must not trigger a second action or bypass the Touch editor.
     * Restore the profile immediately so its saved bindings stay intact. */
    unsigned char saved[NUM * 12];
    memcpy(saved, hle_ptr(table), sizeof saved);
    for (int i = 0; i < NUM; ++i) {
        uint32_t e = BIND(table, i);
        if (MEM16(e + 4) == DEV_JOY) memset(hle_ptr(e), 0, 12);
    }
    for (size_t i = 0; i < sizeof k_foot / sizeof *k_foot; ++i) set(table, &k_foot[i]);
    for (size_t i = 0; i < sizeof k_car / sizeof *k_car; ++i) set(table, &k_car[i]);
    recomp_game_00607A60_orig();
    memcpy(hle_ptr(table), saved, sizeof saved);
#else
    int foot_has_pad = 0;
    for (int i = 0; i < CAR_FIRST; i++) if (MEM16(BIND(table, i) + 4) == DEV_JOY) foot_has_pad = 1;
    /* the car's stock second column binds the joystick's Y axis to the pedals */
    uint32_t acc = BIND(table, C_ACCELERATE + SECOND);
    int car_stock = MEM16(acc + 4) == DEV_JOY && MEM16(acc + 6) == AX_LY && MEM32(acc) == HALF_NEG;
    if (!foot_has_pad) for (size_t i = 0; i < sizeof k_foot / sizeof *k_foot; i++) set(table, &k_foot[i]);
    if (car_stock) for (size_t i = 0; i < sizeof k_car / sizeof *k_car; i++) set(table, &k_car[i]);
    if (!foot_has_pad || car_stock)
        fprintf(stderr, "[controls] gamepad bindings added:%s%s\n", !foot_has_pad ? " on foot" : "", car_stock ? " car" : "");
    recomp_game_00607A60_orig();
#endif
}

#ifdef FAMILIA_QUEST
/* The cabin view follows the vehicle, so apply the two native side-view
 * actions separately. Respect the player's primary and secondary bindings. */
static int glance;
int fam_car_glance(void) { return glance; }
static int default_axis(uint32_t table, int action, int axis, int half) {
    uint32_t e = BIND(table, action + SECOND);
    return MEM16(e+4) == DEV_JOY && MEM16(e+6) == axis && MEM32(e) == (uint32_t)half;
}

/* Preserve analog travel through IJoy's dead zone. Only replace default
 * secondary axes. Keep the original keyboard column and custom mappings. */
static int analog_walk;
int fam_analog_walk(void) { return analog_walk; }
static void touch_axes(uint32_t table, uint32_t held, enum TouchMode mode, int debug) {
    QuestAxes a = quest_axes();
    if (mode == TOUCH_CAR) {
        const float input[] = {a.gas, a.brake, fmaxf(0,-a.steer), fmaxf(0,a.steer)};
        for (int i=0; i<4; ++i) {
            const pad_bind *b = &k_car[i];
            if (default_axis(table, b->index-SECOND, b->code, b->half))
                memcpy(hle_ptr(held + b->index*4), input+i, sizeof(float));
        }
        if (debug) {
            static unsigned tick;
            if (!(tick++ % 12) && (a.gas || a.brake || a.steer)) {
                float levels[8];
                memcpy(levels, hle_ptr(held + C_ACCELERATE*4), sizeof levels);
                fprintf(stderr,"[axes] steering %.3f gas %.3f brake %.3f\n",
                    levels[7]-levels[5], levels[1], levels[3]);
            }
        }
    } else if (mode == TOUCH_FOOT && quest_character_view()) {
        for (int i=0; i<4; ++i) {
            const pad_bind *b = &k_foot[i];
            if (!default_axis(table, b->index-SECOND, b->code, b->half) ||
                MEM32(held+(b->index-SECOND)*4)) return;
        }
        /* 0x58fa2c chooses one of eight animations at a 0.25 threshold.
         * Choose the nearest animation even for a gentle stick deflection.
         * The actual velocity is continuous (see the player tick). */
        const float input[] = {-a.y,a.y,-a.x,a.x};
        float edge = fmaxf(.002f, hypotf(a.x,a.y)*.38268343f);
        for (int i=0; i<4; ++i)
            MEM32(held+k_foot[i].index*4) = input[i] > edge ? 0x3f800000u : 0;
        analog_walk = 1;
    }
}

/* C_controls::Update polls both sets of bindings. The game reads some
 * actions, e.g. objectives, even when the corresponding layout is inactive.
 * Filter both the level and edge before the game consumes this frame.
 * Leave the profile, rebinding UI and keyboard/mouse inputs intact. */
extern void __real_recomp_game_004F0620(void);
void __wrap_recomp_game_004F0620(void) {
    uint32_t c = g_ecx;
    __real_recomp_game_004F0620();
    if (c != 0x647c30) return;
    glance = 0;
    analog_walk = 0;
    enum TouchMode mode = fam_touch_mode();
    if (mode == TOUCH_MENU) return;
    uint32_t table = MEM32(c + 0xb4), held = MEM32(c + 0xc4), pressed = MEM32(c + 0xd4);
    if (!table || !held || !pressed || MEM32(c + 0xb8) < table + NUM * 12 ||
        MEM32(c + 0xc8) < held + NUM * 4 || MEM32(c + 0xd8) < pressed + NUM * 4) return;
    int car = mode == TOUCH_CAR;
    if (quest_first_person()) {
        MEM32(held + C_SNIPER * 4) = MEM32(pressed + C_SNIPER * 4) = 0;
        if (quest_block_fire()) {
            for (int i=C_FIRE; i<=C_FIRE+SECOND; i++)
                MEM32(held+i*4) = MEM32(pressed+i*4) = 0;
        }
    }
    if (car) {
        int left = (MEM32(held + C_LOOK_LEFT * 4) | MEM32(held + (C_LOOK_LEFT + SECOND) * 4)) & 0x7fffffff;
        int right = (MEM32(held + C_LOOK_RIGHT * 4) | MEM32(held + (C_LOOK_RIGHT + SECOND) * 4)) & 0x7fffffff;
        glance = car_glance(left, right);
    }
    static int debug = -1;
    if (debug < 0) debug = getenv("FAMILIA_PADDBG") != NULL;
    touch_axes(table, held, mode, debug);
    uint64_t active = 0;
    for (int i = 0; i < NUM; ++i) {
        if (MEM16(BIND(table, i) + 4) != DEV_JOY) continue;
        int shared = i == C_ACTION || i == C_ACTION + SECOND || i == C_MAP || i == C_MAP + SECOND;
        if (!shared && (i >= CAR_FIRST) != car)
            MEM32(held + i * 4) = MEM32(pressed + i * 4) = 0;
        if (debug && ((MEM32(held + i * 4) | MEM32(pressed + i * 4)) & 0x7fffffff))
            active |= UINT64_C(1) << i;
    }
    if (debug) {
        static uint64_t previous;
        if (active && active != previous) {
            fprintf(stderr, "[touch] %s", car ? "car" : mode == TOUCH_GUNNER ? "gunner" : "foot");
            for (int i = 0; i < NUM; ++i) if (active & (UINT64_C(1) << i)) fprintf(stderr, " %02x", i);
            fprintf(stderr, "\n");
        }
        previous = active;
    }
}
#endif
