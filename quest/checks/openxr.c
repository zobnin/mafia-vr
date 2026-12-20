/* Exercise the actual Quest input and player tick on Linux. Only the VR
 * wrapper changes the guest's heading. No game files or headset needed. */
#include <assert.h>
const char *SDL_AndroidGetExternalStoragePath(void);
void *SDL_AndroidGetJNIEnv(void);
void *SDL_AndroidGetActivity(void);
#include "../native/quest.c"

static uint8_t guest[0x700000];
ptrdiff_t g_mem_base;
uint32_t g_ecx, g_esp;
enum { MISSION = 0x1000, GAME = 0x2000, PLAYER = 0x6000, CAM = 0x8000, MODEL = 0xa000 };

void __real_recomp_game_005937B0(void) {}
uint32_t hle_call_guest(uint32_t addr, int n, const uint32_t *args) { return 0; }
enum TouchMode fam_touch_mode(void) { return TOUCH_FOOT; }
int fam_cutscene_playing(void) { return 0; }
int fam_analog_walk(void) { return 0; }
int fam_car_glance(void) { return 0; }

static int r3;
Uint32 SDL_GetTicks(void) { return frame.predictedDisplayTime / 1000000; }
int SDL_JoystickSetVirtualButton(SDL_Joystick *j, int key, Uint8 value) { return 0; }
int SDL_JoystickSetVirtualAxis(SDL_Joystick *j, int axis, Sint16 value) { return 0; }
XrResult xrSyncActions(XrSession s, const XrActionsSyncInfo *info) { return XR_SUCCESS; }
XrResult xrGetActionStateBoolean(XrSession s, const XrActionStateGetInfo *info, XrActionStateBoolean *v) {
    v->isActive = 1;
    v->currentState = info->action == actions[R3] && r3;
    return XR_SUCCESS;
}
XrResult xrGetActionStateFloat(XrSession s, const XrActionStateGetInfo *info, XrActionStateFloat *v) {
    return XR_SUCCESS;
}
XrResult xrGetActionStateVector2f(XrSession s, const XrActionStateGetInfo *info, XrActionStateVector2f *v) {
    return XR_SUCCESS;
}
XrResult xrGetActionStatePose(XrSession s, const XrActionStateGetInfo *info, XrActionStatePose *v) {
    return XR_SUCCESS;
}
XrResult xrLocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation *loc) {
    return XR_SUCCESS;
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

int main(void) {
    g_mem_base = (ptrdiff_t)guest;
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
    stereo = frame.shouldRender = 1;
    frame.predictedDisplayPeriod = 14000000;
    state = XR_SESSION_STATE_FOCUSED;
    anchor = identity;
    camera_switch();
    puts("Quest OpenXR checks passed");
}
