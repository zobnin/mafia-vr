/* SDL starts the activity and creates the context. After startup the GLES
 * thread owns the pbuffer and swapchain. SDL events and input stay on the game thread. */
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <jni.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <openxr/openxr_platform.h>
#include <android/log.h>
#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/system_properties.h>
#define FAM_GL_NO_REDIRECT
#include "gl_funcs.h"
#include "gl_thread.h"
#include "display.h"
#include "input.h"
#include "quest.h"
#include "haptics.h"
#include "touch.h"
#include "pov.h"
#include "item_motion.h"
#include "dashboard.h"
#include "grip.h"
#include "body.h"
#include "costume.h"

static XrInstance instance;
static XrSession session;
static XrSessionState state;
static XrSpace local, head;
static XrSwapchain chain;
static XrSwapchainImageOpenGLESKHR *images;
static XrFrameState frame;
static XrView views[2];
static XrPosef anchor;
static XrTime recenterAt;
static XrPosef tracked;
static XrSpace rightAim, leftAim;
static XrPosef hand, leftHand;
static int handTracked, leftTracked, handTest;
static BodyMotion bodyMotion;
static BodyHand fingerInput[2];
static Swing swing;
static void swing_control(uint32_t player, float *axis, float dt);
static QuestPulse hitPulse[2];
static struct {
    uint32_t player, root, target;
    unsigned count;
    int samples, checked[MAX_MARKERS];
    float checkedEnd[MAX_MARKERS][3];
    MeleePath path[MAX_MARKERS];
    float offset[MAX_MARKERS][3];
} meleeTrace;
static uint32_t active_character(void);
static int player_in_control(uint32_t player);
static int scope_view(void);
static int fixed_first_person(void);
static float testYaw, testPitch, testReach, testSide;
static XrPosef seriesOrigin;
static XrPosef tracking_origin(void);
static int inSeries;
static float testRay[6], testTarget[3], testCamera[16];
static int testShot, testWound;
static int running, acquired, stereo, anchored, test;
int quest_stereo(void) { return stereo; }
static int levelTest;
static int turnTest, tiltTest, rollTest;
static float leanTest[3];
static float offhandTest[3], offhandRoll;
static int showOffhand;
static char testVehicle[32];
static float bodyYaw;
static TouchState touch;
static int waitForStick;
static float pendingTurn; // Stick yaw in degrees, consumed once by the player tick.
static int thirdPerson;
static int scopeZoom = 4, scopeFrame;
QuestAxes quest_axes(void) {
    return (QuestAxes){touch.steer, touch.gas, touch.brake, touch.walk_x, touch.walk_y};
}
static DoorView door;
static CrouchView crouch;
typedef struct {
    uint32_t player, model, pose, ticks;
} ClimbMotion;
static ClimbMotion climb;
static Dashboard dash;
static FadeSkip skip;
static int frameFade;
static int trackedGun;
static float reticleGap;
enum CargoHint { CARGO_NONE, CARGO_DOWN, CARGO_LEFT, CARGO_RIGHT, CARGO_PLACE };
static enum CargoHint cargoHint;
static float cargoRect[2][4];
// Snapshot the source at impact. A later head turn changes its bearing,
// but walking away or a moving attacker must not drag the cue along.
static struct {
    uint32_t start;
    float dx, dz, peak;
} damage;
static float damageScreen[3]; // right, forward, opacity for this frame

static void damage_cue(float loss, float dx, float dz) {
    damage.start = SDL_GetTicks();
    damage.dx = dx;
    damage.dz = dz;
    damage.peak = .72f + fminf(.22f, loss * .008f);
}

static void damage_bearing(const float camera[16]) {
    float t = (SDL_GetTicks() - damage.start) / 800.f;
    if (t >= 1) {
        damage.peak = damageScreen[2] = 0;
        return;
    }
    damageScreen[2] = damage.peak * (1 - t*t*(3 - 2*t));
    float x = camera[8], z = camera[10];
    float length = hypotf(x,z) * hypotf(damage.dx,damage.dz);
    if (!(length > .01f) || !isfinite(length)) {
        damageScreen[0] = damageScreen[1] = 0;
        return;
    }
    damageScreen[0] = (z*damage.dx - x*damage.dz) / length;
    damageScreen[1] = (x*damage.dx + z*damage.dz) / length;
}

static void draw_overlays(void);
static GLuint target, single, depth, color, scratch;
static PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC attach;
static SDL_Joystick *pad;
static const char *storage;
static const XrPosef identity = { .orientation.w = 1.0f };

static int check(XrResult result, const char *call) {
    if (XR_SUCCEEDED(result)) return 1;
    fprintf(stderr, "[xr] %s failed (%d)\n", call, result);
    return 0;
}
#define XR(call) do { if (!check((call), #call)) return 0; } while (0)

int quest_boot(int argc, char **argv) {
    storage = SDL_AndroidGetExternalStoragePath();
    if (!storage) return 0;
    char path[1024];
    snprintf(path, sizeof path, "%s/familia.log", storage);
    if (!freopen(path, "w", stderr)) {
        __android_log_print(ANDROID_LOG_ERROR, "Familia", "Cannot open %s", path);
        return 0;
    }
    setvbuf(stderr, NULL, _IONBF, 0);
    snprintf(path, sizeof path, "%s/data", storage);
    setenv("FAMILIA_GAME_DIR", path, 1);
    setenv("FAMILIA_STREAM", "1", 1);
    setenv("FAMILIA_STATS", "1", 1);
    setenv("FAMILIA_TEX_EVICT", "0", 1);
    if (argc == 3) {
        test = 1;
        setenv("FAMILIA_USER_DIR", argv[2], 1);
        setenv("FAMILIA_MOVIES", "0", 1);
        setenv("FAMILIA_PADDBG", "1", 1);
        if (strcmp(argv[1], "ride") == 0)
            setenv("FAMILIA_INPUT_SCRIPT", "8:enter,13:down,14:down,15:down,16:down,18:enter,24:enter,40:pad_rt:12", 1);
        if (!strcmp(argv[1], "park"))
            setenv("FAMILIA_INPUT_SCRIPT", "4:enter,7:down,7.6:down,8.2:down,8.8:down,9.5:enter,11:enter", 1);
    }
    fprintf(stderr, "[quest] data %s, launch %s\n", path, test ? argv[1] : "normal");
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
    if (SDL_Init(SDL_INIT_GAMECONTROLLER) < 0) return 0;
    // The original DirectInput/keyboard mappings also handle menu navigation,
    // short presses and the game's separate controls on foot and in a car.
    SDL_VirtualJoystickDesc desc = {
        .version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION, .type = SDL_JOYSTICK_TYPE_GAMECONTROLLER,
        .naxes = SDL_CONTROLLER_AXIS_MAX, .nbuttons = SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1,
        .name = "Quest Touch", .vendor_id = 0x045e, .product_id = 0x028e
    };
    int index = SDL_JoystickAttachVirtualEx(&desc);
    if (index >= 0) pad = SDL_JoystickOpen(index);
    if (!pad) fprintf(stderr, "[quest] Touch pad unavailable: %s\n", SDL_GetError());
    return 1;
}

static XrActionSet controls;
enum { A, B, X, Y, Menu, L3, R3, LT, RT, LG, RG, LS, RS, Aim, LeftAim, LeftHaptic, RightHaptic, ActionCount };
static const struct {
    const char *name, *binding;
} bindings[ActionCount] = {
    {"a","right/input/a/click"}, {"b","right/input/b/click"},
    {"x","left/input/x/click"}, {"y","left/input/y/click"},
    {"menu","left/input/menu/click"},
    {"left_click","left/input/thumbstick/click"}, {"right_click","right/input/thumbstick/click"},
    {"left_trigger","left/input/trigger/value"}, {"right_trigger","right/input/trigger/value"},
    {"left_grip","left/input/squeeze/value"}, {"right_grip","right/input/squeeze/value"},
    {"left_stick","left/input/thumbstick"}, {"right_stick","right/input/thumbstick"},
    {"right_aim","right/input/aim/pose"}, {"left_aim","left/input/aim/pose"},
    {"left_haptic","left/output/haptic"}, {"right_haptic","right/output/haptic"}
};
static XrAction actions[ActionCount];

static int setup_controls(void) {
    XrActionSetCreateInfo set = {XR_TYPE_ACTION_SET_CREATE_INFO, .actionSetName="controls",
                                 .localizedActionSetName="Controls"};
    XR(xrCreateActionSet(instance, &set, &controls));
    XrActionSuggestedBinding paths[ActionCount];
    for (int i = 0; i < ActionCount; ++i) {
        XrActionCreateInfo info = {XR_TYPE_ACTION_CREATE_INFO};
        info.actionType = i < LT ? XR_ACTION_TYPE_BOOLEAN_INPUT :
                          i < LS ? XR_ACTION_TYPE_FLOAT_INPUT :
                          i < Aim ? XR_ACTION_TYPE_VECTOR2F_INPUT :
                          i < LeftHaptic ? XR_ACTION_TYPE_POSE_INPUT : XR_ACTION_TYPE_VIBRATION_OUTPUT;
        snprintf(info.actionName, sizeof info.actionName, "%s", bindings[i].name);
        snprintf(info.localizedActionName, sizeof info.localizedActionName, "%s", bindings[i].name);
        XR(xrCreateAction(controls, &info, &actions[i]));
        char path[128];
        snprintf(path, sizeof path, "/user/hand/%s", bindings[i].binding);
        paths[i].action = actions[i];
        XR(xrStringToPath(instance, path, &paths[i].binding));
    }
    XrInteractionProfileSuggestedBinding profile = { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING,
        .countSuggestedBindings=ActionCount, .suggestedBindings=paths };
    XR(xrStringToPath(instance, "/interaction_profiles/oculus/touch_controller", &profile.interactionProfile));
    XR(xrSuggestInteractionProfileBindings(instance, &profile));
    XrSessionActionSetsAttachInfo link = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO,
        .countActionSets=1, .actionSets=&controls};
    XR(xrAttachSessionActionSets(session, &link));
    XrActionSpaceCreateInfo space = {XR_TYPE_ACTION_SPACE_CREATE_INFO,
        .action=actions[Aim], .poseInActionSpace=identity};
    XR(xrCreateActionSpace(session, &space, &rightAim));
    space.action=actions[LeftAim];
    XR(xrCreateActionSpace(session, &space, &leftAim));
    return 1;
}

// Exercise the same SDL joystick path when running unattended smoke tests.
static char testKey[24];
static void test_input(int *buttons, float *axis) {
    static unsigned tick, until;
    static XrTime seriesStart;
    static float seriesTravel, seriesDuration;
    static float analog[3];
    char *key = testKey;
    if ((tick++ % 6) == 0) {
        char path[1024];
        snprintf(path, sizeof path, "%s/control", storage);
        FILE *f = fopen(path, "r");
        if (f) {
            int x, y;
            if (fscanf(f, "%23s", key) == 1) {
                until = tick + 10;
                if (!strcmp(key, "level")) levelTest = 1;
                if (!strcmp(key, "track")) levelTest = handTest = showOffhand = 0;
                if (!strcmp(key, "hand") && fscanf(f, "%f%f", &testYaw, &testPitch) == 2) handTest = 1;
                if (!strcmp(key, "lost")) handTest = -1;
                if (!strcmp(key, "offhand")) {
                    offhandRoll=0;
                    showOffhand = fscanf(f, "%f%f%f%f", offhandTest,offhandTest+1,offhandTest+2,&offhandRoll)>=3;
                }
                if (!strcmp(key, "tilt") && fscanf(f, "%d", &x) == 1) tiltTest = x % 180;
                if (!strcmp(key, "roll") && fscanf(f, "%d", &x) == 1) rollTest = x % 360;
                if (!strcmp(key, "turn") && fscanf(f, "%d", &x) == 1) turnTest = x % 360;
                if (!strcmp(key, "wound") && quest_character_view()) testWound = 1;
                if (!strcmp(key, "hurt") && quest_first_person()) {
                    float dx = 0, dz = 0;
                    if (fscanf(f, "%d", &x) == 1) {
                        float a = x * .017453293f;
                        dx = testCamera[8]*cosf(a) + testCamera[10]*sinf(a);
                        dz = testCamera[10]*cosf(a) - testCamera[8]*sinf(a);
                    }
                    damage_cue(20,dx,dz);
                }
                if (!strcmp(key, "lean")) {
                    float offset[3];
                    if (fscanf(f,"%f%f%f",offset,offset+1,offset+2)==3)
                        memcpy(leanTest,offset,sizeof offset);
                }
                if (!strcmp(key, "wheel") && fscanf(f, "%31s", testVehicle) == 1 &&
                    !strcmp(testVehicle, "auto")) testVehicle[0] = 0;
                if (!strcmp(key, "axes") && fscanf(f, "%f%f%f", analog, analog+1, analog+2) == 3)
                    until = tick + 72;
                if (!strcmp(key, "snap")) until = tick + 60;
                if (!strcmp(key, "sidestep")) until = tick + 40;
                if (!strcmp(key, "runjump")) until = tick + 96;
                if (!strcmp(key, "jump")) {
                    analog[0] = analog[1] = 0;
                    if (fscanf(f, "%f%f", analog, analog+1) == 2) until = tick + 28;
                }
                if (!strcmp(key, "series")) {
                    seriesStart = frame.predictedDisplayTime;
                    // Keep the simulated displacement independent of head
                    // tracking noise, especially at the travel threshold.
                    seriesOrigin = tracking_origin();
                    seriesTravel = .24f;
                    seriesDuration = .065f;
                    if (fscanf(f,"%d%d",&x,&y)==2 && x>=0 && x<=100 && y>0 && y<=780) {
                        seriesTravel = x*.01f;
                        seriesDuration = y*.001f;
                    }
                    fprintf(stderr,"[quest] series %.0f cm %.0f ms\n",seriesTravel*100,seriesDuration*1000);
                }
                if (!strcmp(key, "holdr3") || !strcmp(key, "stickup") || !strcmp(key, "stickdown"))
                    until = tick + 60;
                if (!strcmp(key, "duck") || !strcmp(key, "drive") || !strcmp(key, "glance") ||
                    !strcmp(key, "rear") || !strcmp(key, "walk"))
                    until = tick + 120;
                if (!strcmp(key, "move") && fscanf(f, "%d%d", &x, &y) == 2) {
                    SDL_Event e = {.motion={.type=SDL_MOUSEMOTION, .xrel=x, .yrel=y}};
                    SDL_PushEvent(&e);
                }
                fprintf(stderr, "[quest] test input %s\n", key);
            }
            fclose(f);
            unlink(path);
        }
    }
    testReach = testSide = 0;
    inSeries = 0;
    if (!strcmp(key, "series")) {
        // Four sweeps with independent wrist rotation on the OpenXR clock.
        float t = (frame.predictedDisplayTime-seriesStart)*1.e-9f;
        if (t>=0 && t<4*.78f) {
            int n = (int)(t/.78f);
            float u = fminf(1.f,(t-n*.78f)/.13f);
            float v = fminf(1.f,(t-n*.78f)/seriesDuration);
            handTest = inSeries = 1;
            testPitch = 0;
            testYaw = -38.f * (n%2 ? 1.f-u : u);
            testSide = -seriesTravel * (n%2 ? 1.f-v : v);
        }
        return;
    }
    if (tick >= until) return;
    if (!strcmp(key, "axes")) {
        axis[0] = analog[0];
        if (fam_touch_mode() == TOUCH_CAR) {
            axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] = analog[1];
            axis[SDL_CONTROLLER_AXIS_TRIGGERLEFT] = analog[2];
        } else axis[1] = analog[1];
    }
    if (!strcmp(key, "snap")) axis[2] = -1;
    if (!strcmp(key, "sidestep")) {
        // Two quick left taps, then A while still strafing.
        unsigned t = 40 - (until-tick);
        if (t < 6 || t >= 12) axis[0] = -1;
        if (t >= 30) buttons[SDL_CONTROLLER_BUTTON_A] = 1;
    }
    if (!strcmp(key, "walk")) axis[1] = -1;
    if (!strcmp(key, "runjump")) {
        axis[1] = -1;
        if (until-tick <= 72 && until-tick > 62) buttons[SDL_CONTROLLER_BUTTON_A] = 1;
    }
    if (!strcmp(key, "jump")) {
        axis[0] = analog[0];
        axis[1] = analog[1];
        if (until-tick <= 10) buttons[SDL_CONTROLLER_BUTTON_A] = 1;
    }
    if (!strcmp(key, "duck")) {
        buttons[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = 1;
        if (!display.flat) buttons[SDL_CONTROLLER_BUTTON_X] = 1;
    }
    if (!strcmp(key, "drive")) axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] = 1;
    if (!strcmp(key, "glance")) buttons[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] = 1;
    if (!strcmp(key, "rear"))
        buttons[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] = buttons[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = 1;
    if (!strcmp(key, "tap") && until-tick >= 9) axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] = 1;
    if (!strcmp(key, "rt")) axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] = 1;
    if (!strcmp(key, "swing")) {
        handTest = 1;
        testYaw = -7.f * (10-(until-tick));
    }
    if (!strcmp(key, "punch")) {
        buttons[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = 1;
        handTest = 1;
        testReach = .055f * fminf(until-tick, 10-(until-tick));
    }
    if (!strcmp(key, "up")) axis[1] = -1;
    if (!strcmp(key, "down")) axis[1] = 1;
    if (!strcmp(key, "left")) axis[0] = -1;
    if (!strcmp(key, "right")) axis[0] = 1;
    if (!strcmp(key, "a")) buttons[SDL_CONTROLLER_BUTTON_A] = 1;
    if (!strcmp(key, "b")) buttons[SDL_CONTROLLER_BUTTON_B] = 1;
    if (!strcmp(key, "x") || !strcmp(key, "map")) buttons[SDL_CONTROLLER_BUTTON_X] = 1;
    if (!strcmp(key, "y")) buttons[SDL_CONTROLLER_BUTTON_Y] = 1;
    if (!strcmp(key, "lt")) axis[SDL_CONTROLLER_AXIS_TRIGGERLEFT] = 1;
    if (!strcmp(key, "lb")) buttons[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] = 1;
    if (!strcmp(key, "rb")) buttons[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = 1;
    if (!strcmp(key, "l3")) buttons[SDL_CONTROLLER_BUTTON_LEFTSTICK] = 1;
    if (!strcmp(key, "r3") || !strcmp(key, "holdr3")) buttons[SDL_CONTROLLER_BUTTON_RIGHTSTICK] = 1;
    if (!strcmp(key, "stickup")) axis[SDL_CONTROLLER_AXIS_RIGHTY] = -1;
    if (!strcmp(key, "stickdown")) axis[SDL_CONTROLLER_AXIS_RIGHTY] = 1;
    if (!strcmp(key, "look")) axis[2] = 1;
    if (!strcmp(key, "menu")) buttons[SDL_CONTROLLER_BUTTON_START] = 1;
    if (!strcmp(key, "both")) buttons[SDL_CONTROLLER_BUTTON_LEFTSTICK] = buttons[SDL_CONTROLLER_BUTTON_RIGHTSTICK] = 1;
    if (!strncmp(key, "a+", 2) || !strncmp(key, "x+", 2)) {
        buttons[key[0]=='a' ? SDL_CONTROLLER_BUTTON_A : SDL_CONTROLLER_BUTTON_X] = 1;
        if (!strcmp(key + 2, "left")) axis[2] = -1;
        if (!strcmp(key + 2, "right")) axis[2] = 1;
        if (!strcmp(key + 2, "up")) axis[3] = -1;
        if (!strcmp(key + 2, "down")) axis[3] = 1;
    }
}

// The game sends one DirectInput effect to both hands. A physical
// impact adds a short pulse on the striking controller only.
static void update_haptics(int enabled) {
    static QuestPulse sent[2];
    uint32_t now = SDL_GetTicks();
    if (!enabled) quest_cancel_haptics();
    QuestPulse shared = enabled ? quest_haptics(now) : (QuestPulse){0};
    for (int side=0;side<2;++side) {
        if (!enabled || (int32_t)(hitPulse[side].end_ms-now)<=0) hitPulse[side]=(QuestPulse){0};
        QuestPulse pulse=hitPulse[side].amplitude>shared.amplitude ? hitPulse[side] : shared;
        if (pulse.end_ms==sent[side].end_ms && pulse.amplitude==sent[side].amplitude) continue;
        sent[side]=pulse;
        int i=LeftHaptic+side;
        uint32_t ms = pulse.amplitude ? pulse.end_ms - now : 0;
        XrHapticVibration vibration = {XR_TYPE_HAPTIC_VIBRATION,
            .duration = (XrDuration)ms * 1000000,
            .frequency = XR_FREQUENCY_UNSPECIFIED, .amplitude = pulse.amplitude};
        XrHapticActionInfo info = {XR_TYPE_HAPTIC_ACTION_INFO, .action = actions[i]};
        XrResult result = pulse.amplitude > 0
            ? xrApplyHapticFeedback(session, &info, (const XrHapticBaseHeader *)&vibration)
            : xrStopHapticFeedback(session, &info);
        if (test || XR_FAILED(result))
            fprintf(stderr, "[haptic] %s %.3f %u ms result %d\n", bindings[i].name,
                    pulse.amplitude, ms, result);
    }
}

static void suspend_input(void) {
    update_haptics(0);
    waitForStick = 1;
    if (capture_button.state) capture_button.state=CAPTURE_RELEASE;
    // A simulated flick bypasses the hardware neutral check on resume.
    testKey[0] = 0;
    testWound = 0;
    touch = (TouchState){0};
    skip = (FadeSkip){0};
    swing = (Swing){0};
    damage.peak = 0;
    handTracked = leftTracked = frameFade = 0;
    bodyMotion = (BodyMotion){0};
    memset(fingerInput,0,sizeof fingerInput);
    pendingTurn = 0;
}

static void sample_input(int *b, float *axis) {
    XrActiveActionSet active = {controls, XR_NULL_PATH};
    XrActionsSyncInfo sync = {XR_TYPE_ACTIONS_SYNC_INFO, .countActiveActionSets=1, .activeActionSets=&active};
    XrVector2f stick[2] = {0};
    memset(fingerInput,0,sizeof fingerInput);
    handTracked = leftTracked = 0;
    int synced = state == XR_SESSION_STATE_FOCUSED && xrSyncActions(session, &sync) == XR_SUCCESS;
    if (!synced && !test) {
        suspend_input();
        return;
    }
    if (synced) {
        const int keys[] = {SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B,
            SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_START,
            SDL_CONTROLLER_BUTTON_LEFTSTICK, SDL_CONTROLLER_BUTTON_RIGHTSTICK};
        for (int i = 0; i < LeftHaptic; ++i) {
            XrActionStateGetInfo get = {XR_TYPE_ACTION_STATE_GET_INFO, .action=actions[i]};
            if (i < LT) {
                XrActionStateBoolean v = {XR_TYPE_ACTION_STATE_BOOLEAN};
                if (XR_SUCCEEDED(xrGetActionStateBoolean(session, &get, &v)) && v.isActive)
                    b[keys[i]] = v.currentState;
            } else if (i < LS) {
                XrActionStateFloat v = {XR_TYPE_ACTION_STATE_FLOAT};
                if (XR_SUCCEEDED(xrGetActionStateFloat(session, &get, &v)) && v.isActive) {
                    if (i < LG) axis[SDL_CONTROLLER_AXIS_TRIGGERLEFT + i - LT] = v.currentState;
                    else {
                        fingerInput[i-LG].grip = v.currentState;
                        b[SDL_CONTROLLER_BUTTON_LEFTSHOULDER + i - LG] = v.currentState > 0.5f;
                    }
                }
            } else if (i < Aim) {
                XrActionStateVector2f v = {XR_TYPE_ACTION_STATE_VECTOR2F};
                if (xrGetActionStateVector2f(session, &get, &v) == XR_SUCCESS && v.isActive) {
                    // Only a real neutral sample can rearm a flick after an overlay.
                    if (i == RS && touch_centered(v.currentState.x, v.currentState.y))
                        waitForStick = 0;
                    if (i != RS || !waitForStick) stick[i-LS] = v.currentState;
                } else if (i == RS && touch.stick_held) {
                    waitForStick = 1;
                }
            } else {
                XrActionStatePose pose = {XR_TYPE_ACTION_STATE_POSE};
                XrSpaceLocation loc = {XR_TYPE_SPACE_LOCATION};
                // A last known pose may still be valid after tracking is lost.
                const XrSpaceLocationFlags required = XR_SPACE_LOCATION_POSITION_VALID_BIT |
                    XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT |
                    XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
                if (xrGetActionStatePose(session, &get, &pose) == XR_SUCCESS && pose.isActive &&
                    xrLocateSpace(i==Aim ? rightAim : leftAim, local, frame.predictedDisplayTime, &loc) == XR_SUCCESS &&
                    (loc.locationFlags & required) == required) {
                    if (i==Aim) {
                        hand = loc.pose;
                        handTracked = 1;
                    } else {
                        leftHand = loc.pose;
                        leftTracked = 1;
                    }
                }
            }
        }
    }
    axis[0] = stick[0].x; axis[1] = -stick[0].y;
    axis[2] = stick[1].x; axis[3] = -stick[1].y;
    if (test) test_input(b, axis);
    for (int i=0;i<2;++i) {
        fingerInput[i].trigger=axis[SDL_CONTROLLER_AXIS_TRIGGERLEFT+i];
        if (test && b[SDL_CONTROLLER_BUTTON_LEFTSHOULDER+i]) fingerInput[i].grip=1;
    }
    touch_transition(&touch, b, axis, fam_touch_mode());
    update_haptics(synced && touch_playing(touch.mode));
    if (capture_button.state) {
        if (touch.mode==TOUCH_MENU) {
            touch_capture(&touch,b,axis);
            return;
        }
        capture_button.state=CAPTURE_IDLE;
    }
    Uint32 now = SDL_GetTicks();
    int queued = skip.pending;
    touch_fade(&skip, &touch, b, frameFade, now);
    if (test && queued != skip.pending)
        fprintf(stderr, "[skip] %s mode %d fade %d\n", skip.pending ? "queued" : "cleared", touch.mode, frameFade);
    frameFade = 0;
    uint32_t character = !display.flat && frame.shouldRender ? active_character() : 0;
    float rightY = axis[SDL_CONTROLLER_AXIS_RIGHTY]; // Before weapon selection consumes Y.
    enum TouchClick click = touch_clicks(&touch, b, axis, now, character);
    int scoped = character && scope_view();
    if (click == CLICK_SCREEN) {
        display.flat = !display.flat;
        anchored = 0;
        if (touch.mode == TOUCH_MENU) layout_labels();
    }
    int vrFoot=touch.mode==TOUCH_FOOT && !display.flat;
    touch_modifier(&touch, b, axis, now, character || vrFoot, scoped ? &scopeZoom : NULL);
    if (click == CLICK_VIEW && !fixed_first_person()) {
        thirdPerson = !thirdPerson;
        pendingTurn = 0;
        if (test) fprintf(stderr,"[pov] %s camera %s person\n",
                          touch.mode == TOUCH_GUNNER ? "gunner" : "walking",thirdPerson ? "third" : "first");
    }
    static XrTime last;
    float dt = last ? (frame.predictedDisplayTime-last)*1.e-9f : frame.predictedDisplayPeriod*1.e-9f;
    last = frame.predictedDisplayTime;
    int walking = character && touch.mode == TOUCH_FOOT && !display.flat;
    int controlled = walking && player_in_control(character);
    float sampleTime=dt;
    dt = fmaxf(.001f, fminf(dt, .05f));
    if (walking && !display.snap_degrees) {
        pendingTurn = touch_smooth_turn(axis[SDL_CONTROLLER_AXIS_RIGHTX], rightY, dt);
        axis[SDL_CONTROLLER_AXIS_RIGHTX] = 0;
    } else {
        int turn = touch_snap(&touch, axis, walking);
        if (turn) pendingTurn = turn * display.snap_degrees;
    }
    // Consume a flick even while scripted, so holding the stick through
    // the handoff cannot turn Tommy when the script releases him.
    if (!controlled) pendingTurn = 0;
    if (vrFoot) {
        // Never connect samples on opposite sides of an instantaneous
        // camera change. Keep the completed portion of an active strike.
        if (click==CLICK_VIEW || (pendingTurn && display.snap_degrees)) {
            memset(swing.hand,0,sizeof swing.hand);
            swing.pending=0;
            swing.strike.finished=1;
        }
        swing_control(controlled ? character : 0,axis,sampleTime);
    } else {
        swing=(Swing){0};
        touch_triggers(&touch,axis,0);
    }
    touch_analog(&touch, axis, dt);
}

static void input(void) {
    if (!pad) return;
    int b[SDL_CONTROLLER_BUTTON_MAX] = {0};
    float axis[SDL_CONTROLLER_AXIS_MAX] = {0};
    sample_input(b, axis);
    for (int i = 0; i <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT; ++i)
        SDL_JoystickSetVirtualButton(pad, i, b[i]);
    for (int i = 0; i < SDL_CONTROLLER_AXIS_MAX; ++i) {
        float a = i >= SDL_CONTROLLER_AXIS_TRIGGERLEFT ? 2.f * axis[i] - 1.f : axis[i];
        SDL_JoystickSetVirtualAxis(pad, i, (Sint16)(32767.f * fmaxf(-1.f, fminf(a, 1.f))));
    }
}

static PFN_xrRequestDisplayRefreshRateFB requestRate;
static PFN_xrGetDisplayRefreshRateFB getRate;
static int rateExtension, activeSize=-1, activeRate=-1;
int quest_width, quest_height;
extern void fam_update_output_rect(void);

static int supports_rates(void) {
    uint32_t count=0;
    if (XR_FAILED(xrEnumerateInstanceExtensionProperties(NULL,0,&count,NULL))) return 0;
    XrExtensionProperties *p=calloc(count,sizeof *p);
    if (!p) return 0;
    for (uint32_t i=0;i<count;i++) p[i].type=XR_TYPE_EXTENSION_PROPERTIES;
    int found=0;
    if (XR_SUCCEEDED(xrEnumerateInstanceExtensionProperties(NULL,count,&count,p))) {
        for (uint32_t i=0;i<count;i++)
            if (!strcmp(p[i].extensionName,XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME)) found=1;
    }
    free(p);
    return found;
}

static void query_rates(void) {
    PFN_xrEnumerateDisplayRefreshRatesFB enumerate;
    uint32_t n=0;
    float current=0;
    if (!rateExtension ||
        XR_FAILED(xrGetInstanceProcAddr(instance,"xrEnumerateDisplayRefreshRatesFB",(PFN_xrVoidFunction *)&enumerate)) ||
        XR_FAILED(xrGetInstanceProcAddr(instance,"xrRequestDisplayRefreshRateFB",(PFN_xrVoidFunction *)&requestRate)) ||
        XR_FAILED(xrGetInstanceProcAddr(instance,"xrGetDisplayRefreshRateFB",(PFN_xrVoidFunction *)&getRate)) ||
        XR_FAILED(enumerate(session,MAX_RATES,&n,display.rates)) || !n ||
        XR_FAILED(getRate(session,&current))) {
        fprintf(stderr,"[display] using system refresh rate\n");
        return;
    }
    display.rate_count=n;
    display.default_rate=rate_index(&display,current);
    if (display.default_rate<0) display.default_rate=0;
    fprintf(stderr,"[display] system %.2f Hz, available:",current);
    for (uint32_t i=0;i<n;i++) fprintf(stderr," %.2f",display.rates[i]);
    fprintf(stderr,"\n");
}

static int query_sizes(XrSystemId device) {
    XrViewConfigurationView v[2]={{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    uint32_t n=0;
    XR(xrEnumerateViewConfigurationViews(instance,device,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,2,&n,v));
    if (n!=2) return 0;
    char model[PROP_VALUE_MAX]={0};
    __system_property_get("ro.product.model",model);
    EyeSize suggested={v[0].recommendedImageRectWidth,v[0].recommendedImageRectHeight};
    EyeSize limit={v[0].maxImageRectWidth,v[0].maxImageRectHeight};
    if (v[1].maxImageRectWidth<v[0].maxImageRectWidth) limit.width=v[1].maxImageRectWidth;
    if (v[1].maxImageRectHeight<v[0].maxImageRectHeight) limit.height=v[1].maxImageRectHeight;
    display_sizes(&display,model,suggested,limit);
    fprintf(stderr,"[display] %s, suggested %dx%d, limit %dx%d\n",
            model,suggested.width,suggested.height,limit.width,limit.height);
    return display.count>0;
}

static int create_instance(JNIEnv *env, jobject activity) {
    JavaVM *vm = NULL;
    if (!activity || (*env)->GetJavaVM(env, &vm) != JNI_OK) return 0;
    PFN_xrInitializeLoaderKHR init;
    XR(xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction *)&init));
    XrLoaderInitInfoAndroidKHR loader = {XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR,
        .applicationVM=vm, .applicationContext=activity};
    XR(init((const XrLoaderInitInfoBaseHeaderKHR *)&loader));
    const char *extensions[] = {XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
                                XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
                                XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME};
    rateExtension=supports_rates();
    XrInstanceCreateInfoAndroidKHR android = {XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR,
        .applicationVM=vm, .applicationActivity=activity};
    XrInstanceCreateInfo info = {XR_TYPE_INSTANCE_CREATE_INFO, .next=&android,
        .applicationInfo={.applicationName="The Familia", .apiVersion=XR_MAKE_VERSION(1,0,0)},
        .enabledExtensionCount=rateExtension ? 3 : 2, .enabledExtensionNames=extensions};
    XR(xrCreateInstance(&info, &instance));
    return 1;
}

static GLuint texture(GLenum format, EyeSize s) {
    GLuint id;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D_ARRAY, id);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, format, s.width, s.height, 2);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    return id;
}

static int bind_target(GLuint image) {
    color = image;
    glBindFramebuffer(GL_FRAMEBUFFER, target);
    attach(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, image, 0, 0, 2);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) return 1;
    fprintf(stderr, "[xr] incomplete multiview framebuffer, GL %x\n", glGetError());
    return 0;
}

static int movie_target(void *unused) {
    glBindFramebuffer(GL_FRAMEBUFFER, single);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, color, 0, 0);
    return 1;
}

void quest_movie_target(void) {
    fam_glt_call(movie_target, NULL);
}

// Replace a complete stereo target between xrEndFrame and xrWaitFrame.
// Keep the old chain usable if allocation of the new extent fails.
static int change_size(int index) {
    EyeSize s=display.sizes[index];
    XrSwapchain next=XR_NULL_HANDLE;
    XrSwapchainImageOpenGLESKHR *newImages=NULL;
    GLuint z=0, temp=0, fbo=0;
    XrSwapchainCreateInfo ci={XR_TYPE_SWAPCHAIN_CREATE_INFO,
        .usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT,
        .format=GL_SRGB8_ALPHA8, .sampleCount=1, .width=s.width, .height=s.height,
        .faceCount=1, .arraySize=2, .mipCount=1};
    uint32_t n=0;
    if (XR_FAILED(xrCreateSwapchain(session,&ci,&next)) ||
        XR_FAILED(xrEnumerateSwapchainImages(next,0,&n,NULL)) || !n) goto failed;
    newImages=calloc(n,sizeof *newImages);
    if (!newImages) goto failed;
    for (uint32_t i=0;i<n;++i) newImages[i].type=XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
    if (XR_FAILED(xrEnumerateSwapchainImages(next,n,&n,(XrSwapchainImageBaseHeader *)newImages))) goto failed;
    glGenFramebuffers(1,&fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    z=texture(GL_DEPTH24_STENCIL8,s);
    temp=texture(GL_SRGB8_ALPHA8,s);
    attach(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,z,0,0,2);
    attach(GL_FRAMEBUFFER,GL_STENCIL_ATTACHMENT,z,0,0,2);
    attach(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,temp,0,0,2);
    if (!fbo || !z || !temp || glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE ||
        glGetError()!=GL_NO_ERROR) goto failed;
    if (chain) {
        glDeleteFramebuffers(1,&single);
        glDeleteFramebuffers(1,&target);
        glDeleteTextures(1,&depth);
        glDeleteTextures(1,&scratch);
        xrDestroySwapchain(chain);
        free(images);
    }
    glGenFramebuffers(1,&single);
    target=fbo;
    chain=next;
    images=newImages;
    depth=z;
    color=scratch=temp;
    quest_width=s.width;
    quest_height=s.height;
    activeSize=index;
    fam_update_output_rect();
    fprintf(stderr,"[xr] %u images %dx%d, multiview2 GL %x\n",n,quest_width,quest_height,glGetError());
    return 1;
failed:
    fprintf(stderr,"[display] could not allocate %dx%d, GL %x\n",s.width,s.height,glGetError());
    glDeleteFramebuffers(1,&fbo);
    glDeleteTextures(1,&z);
    glDeleteTextures(1,&temp);
    if (next) xrDestroySwapchain(next);
    free(newImages);
    glBindFramebuffer(GL_FRAMEBUFFER,target);
    return 0;
}

static void apply_display(void) {
    if (display.selected!=activeSize && !change_size(display.selected)) display.selected=activeSize;
    if (display.rate_count && display.rate!=activeRate) {
        float hz=display.rates[display.rate], current=0;
        XrResult result=requestRate(session,hz);
        if (XR_FAILED(result)) {
            if (XR_SUCCEEDED(getRate(session,&current))) display.rate=rate_index(&display,current);
            if (display.rate<0 || current<=0) display.rate=display.default_rate;
            fprintf(stderr,"[display] %.2f Hz request rejected (%d)\n",hz,result);
        } else fprintf(stderr,"[display] requested %.2f Hz\n",hz);
        activeRate=display.rate;
    }
    display_labels();
    if (display.changed) display_save();
    display.changed=0;
}

static int setup_graphics(void) {
    attach = (PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC)eglGetProcAddress("glFramebufferTextureMultiviewOVR");
    if (!attach || !SDL_GL_ExtensionSupported("GL_OVR_multiview2")) return 0;
    XrSystemGetInfo system = {XR_TYPE_SYSTEM_GET_INFO, .formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY};
    XrSystemId device;
    XR(xrGetSystem(instance, &system, &device));
    PFN_xrGetOpenGLESGraphicsRequirementsKHR requirements;
    XR(xrGetInstanceProcAddr(instance, "xrGetOpenGLESGraphicsRequirementsKHR", (PFN_xrVoidFunction *)&requirements));
    XrGraphicsRequirementsOpenGLESKHR caps = {XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    XR(requirements(instance, device, &caps));

    XrGraphicsBindingOpenGLESAndroidKHR binding = {XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR,
        .display=eglGetCurrentDisplay(), .context=eglGetCurrentContext()};
    EGLint id, count;
    if (!eglQueryContext(binding.display, binding.context, EGL_CONFIG_ID, &id)) return 0;
    EGLint config[] = {EGL_CONFIG_ID, id, EGL_NONE};
    if (!eglChooseConfig(binding.display, config, &binding.config, 1, &count) || count != 1) return 0;
    // SDL's window can be destroyed during sleep. The game never presents to it.
    EGLint size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    EGLSurface surface = eglCreatePbufferSurface(binding.display, binding.config, size);
    if (!surface || !eglMakeCurrent(binding.display, surface, surface, binding.context)) return 0;
    SDL_SetHint(SDL_HINT_VIDEO_EXTERNAL_CONTEXT, "1");
    XrSessionCreateInfo si = {XR_TYPE_SESSION_CREATE_INFO, .next=&binding, .systemId=device};
    XR(xrCreateSession(instance, &si, &session));
    XrReferenceSpaceCreateInfo space = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO,
        .referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL, .poseInReferenceSpace=identity};
    XR(xrCreateReferenceSpace(session, &space, &local));
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    XR(xrCreateReferenceSpace(session, &space, &head));
    if (SDL_GL_ExtensionSupported("GL_EXT_sRGB_write_control")) glDisable(GL_FRAMEBUFFER_SRGB_EXT);
    if (!query_sizes(device)) return 0;
    query_rates();
    display_load();
    for (int i=display.selected; i<display.count; ++i) {
        if (change_size(i)) {
            display.selected=i;
            return 1;
        }
    }
    return 0;
}

int quest_start(void) {
    JNIEnv *env = SDL_AndroidGetJNIEnv();
    jobject activity = SDL_AndroidGetActivity();
    int ok = env && create_instance(env, activity);
    if (env && activity) (*env)->DeleteLocalRef(env, activity);
    if (!ok || !setup_graphics() || !setup_controls()) {
        fprintf(stderr, "[xr] startup failed, EGL %x, SDL %s\n", eglGetError(), SDL_GetError());
        return 0;
    }
    return 1;
}

static int events(void) {
    XrEventDataBuffer e = {XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(instance, &e) == XR_SUCCESS) {
        if (e.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) return 0;
        if (e.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
            const XrEventDataReferenceSpaceChangePending *change =
                (const XrEventDataReferenceSpaceChangePending *)&e;
            if (change->session == session && change->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL)
                recenterAt = change->changeTime;
        }
        if (e.type == XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB) {
            XrEventDataDisplayRefreshRateChangedFB *hz=(XrEventDataDisplayRefreshRateChangedFB *)&e;
            fprintf(stderr,"[display] active %.2f Hz\n",hz->toDisplayRefreshRate);
        }
        if (e.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            XrSessionState next = ((XrEventDataSessionStateChanged *)&e)->state;
            if (state == XR_SESSION_STATE_FOCUSED && next != state) suspend_input();
            state = next;
            fprintf(stderr, "[xr] session state %d\n", state);
            if (state == XR_SESSION_STATE_READY && !running) {
                XrSessionBeginInfo info = {XR_TYPE_SESSION_BEGIN_INFO,
                    .primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO};
                XR(xrBeginSession(session, &info));
                running = 1;
                activeRate = -1;
                anchored = 0;
            } else if (state == XR_SESSION_STATE_STOPPING && running) {
                XR(xrEndSession(session));
                running = 0;
            } else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING) {
                return 0;
            }
        }
        e.type = XR_TYPE_EVENT_DATA_BUFFER;
    }
    return 1;
}

static void center(XrPosef pose) {
    // Remove pitch and roll so that leaning at a menu doesn't tilt the horizon.
    XrQuaternionf q = pose.orientation;
    float yaw = atan2f(2.f*(q.x*q.z + q.w*q.y), 1.f-2.f*(q.x*q.x + q.y*q.y));
    anchor = (XrPosef){{0, sinf(yaw*.5f), 0, cosf(yaw*.5f)}, pose.position};
    // A synthetic test turn is already relative to the current pose.
    if (!levelTest) bodyYaw = 0;
    anchored = 1;
}

static void update_anchor(XrPosef pose) {
    // If the headset was lying face down at launch, yaw was unreliable.
    // Center again once the wearer raises it, then allow unrestricted motion.
    static int waiting;
    XrQuaternionf q = pose.orientation;
    float vertical = fabsf(2.f * (q.y*q.z - q.x*q.w));
    if (!anchored) {
        center(pose);
        waiting = vertical > .9f;
    } else if (waiting && vertical < .5f) {
        center(pose);
        waiting = 0;
    }
}

static int finish(int movie);

// One synchronous handoff per visible frame. All queued draws precede the
// overlay and release. The game cannot overwrite the poses while we submit.
static int advance_frame(void *arg) {
    if (acquired && !finish(*(int *)arg)) return 0;
    if (!events()) return 0;
    if (!running) return 1;
    if (display.changed || (activeRate<0 && display.rate_count)) apply_display();
    XrFrameWaitInfo wait = {XR_TYPE_FRAME_WAIT_INFO};
    XrFrameBeginInfo start = {XR_TYPE_FRAME_BEGIN_INFO};
    frame = (XrFrameState){XR_TYPE_FRAME_STATE};
    XR(xrWaitFrame(session, &wait, &frame));
    XR(xrBeginFrame(session, &start));
    if (!frame.shouldRender) {
        // No image acquired. Submit zero layers and let SDL pump events.
        if (!finish(0)) return 0;
        suspend_input();
        return 1;
    }
    XrSwapchainImageAcquireInfo acquire = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    uint32_t i;
    XR(xrAcquireSwapchainImage(chain, &acquire, &i));
    XrSwapchainImageWaitInfo imageWait = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO, .timeout=XR_INFINITE_DURATION};
    XR(xrWaitSwapchainImage(chain, &imageWait));
    acquired = 1;
    return bind_target(images[i].image);
}

static int begin(int movie) {
    for (;;) {
        if (!fam_glt_call(advance_frame, &movie)) return 0;
        if (acquired) break;
        SDL_PumpEvents();
        SDL_FlushEvents(SDL_APP_WILLENTERBACKGROUND, SDL_APP_DIDENTERFOREGROUND);
        if (SDL_HasEvent(SDL_QUIT)) return 0;
        if (!running) SDL_Delay(10);
    }
    // Locate calls before changeTime still use the old LOCAL coordinates.
    // Recenter on the first valid head pose in the new space and never
    // measure a swing across the discontinuity.
    if (recenterAt && frame.predictedDisplayTime >= recenterAt) {
        recenterAt = 0;
        anchored = 0;
        swing = (Swing){0};
    }
    trackedGun = 0;
    cargoHint = CARGO_NONE;
    scopeFrame = 0;
    reticleGap = 0;
    testShot = 0;
    dash.ready = 0;
    XrSpaceLocation loc = {XR_TYPE_SPACE_LOCATION};
    XR(xrLocateSpace(head, local, frame.predictedDisplayTime, &loc));
    const uint64_t valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    // Sample head and controller displacement at the same predicted time.
    int previous = stereo;
    if ((loc.locationFlags & valid) == valid) tracked=loc.pose;
    else stereo=0; // A lost head pose must not complete a partial swing.
    input();
    stereo = 0;
    if ((loc.locationFlags & valid) == valid) update_anchor(loc.pose);
    if (anchored && !display.flat && (loc.locationFlags & valid) == valid && fam_in_game()) {
        XrViewLocateInfo vi = {XR_TYPE_VIEW_LOCATE_INFO,
            .viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
            .displayTime=frame.predictedDisplayTime, .space=local};
        XrViewState vs = {XR_TYPE_VIEW_STATE};
        views[0].type = views[1].type = XR_TYPE_VIEW;
        uint32_t n;
        XR(xrLocateViews(session, &vi, &vs, 2, &n, views));
        const uint64_t flags = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
        stereo = n == 2 && (vs.viewStateFlags & flags) == flags;
    }
    enum TouchMode mode = fam_touch_mode();
    if (!stereo || mode == TOUCH_CUTSCENE || mode == TOUCH_GUNNER) door = (DoorView){0};
    if (mode == TOUCH_CAR || mode == TOUCH_GUNNER) bodyYaw = 0;
    damageScreen[2] = 0;
    if (damage.peak && !quest_first_person()) damage.peak = 0;
    if (pendingTurn && (mode != TOUCH_FOOT || !quest_character_view())) pendingTurn = 0;
    if (mode != TOUCH_FOOT || !quest_first_person()) {
        crouch = (CrouchView){0};
        climb = (ClimbMotion){0};
    }
    if (previous != stereo) fprintf(stderr, "[xr] %s\n", stereo ? "stereo" : "panel");
    return 1;
}

// Debug smoke runs can request a single readback without recording the
// passthrough or system UI. Read one layer at a time from a non-multiview FBO.
static void capture(int eyes) {
    static unsigned frameNumber;
    if ((frameNumber++ % 12) != 0 && !testShot) return;
    char path[1024];
    snprintf(path, sizeof path, "%s/capture-shot", storage);
    if (!testShot || access(path, F_OK))
        snprintf(path, sizeof path, "%s/capture", storage);
    if (access(path, F_OK) || unlink(path)) return;
    size_t size = quest_width * quest_height * 4;
    void *px = malloc(size);
    if (!px) return;
    glBindFramebuffer(GL_FRAMEBUFFER, single);
    for (int eye = 0; eye < eyes; ++eye) {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, color, 0, eye);
        glReadPixels(0, 0, quest_width, quest_height, GL_RGBA, GL_UNSIGNED_BYTE, px);
        snprintf(path, sizeof path, "%s/%s.rgba", storage, eye ? "right" : "left");
        FILE *out = fopen(path, "wb");
        size_t written = out ? fwrite(px, 1, size, out) : 0;
        if (out) fclose(out);
        fprintf(stderr, "[xr] captured eye %d, %zu bytes, GL %x\n", eye, written, glGetError());
    }
    glBindFramebuffer(GL_FRAMEBUFFER, target);
    free(px);
}

static int finish(int movie) {
    XrFrameEndInfo end = {XR_TYPE_FRAME_END_INFO, .displayTime=frame.predictedDisplayTime,
        .environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE};
    XrSwapchainSubImage image = {chain, {{0,0},{quest_width,quest_height}}, 0};
    XrCompositionLayerProjectionView eyes[2];
    XrCompositionLayerProjection projection = {XR_TYPE_COMPOSITION_LAYER_PROJECTION,
        .space=local, .viewCount=2, .views=eyes};
    XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD, .space=local,
        .eyeVisibility=XR_EYE_VISIBILITY_BOTH, .subImage=image, .pose=anchor, .size={2.4f,1.8f}};
    const XrCompositionLayerBaseHeader *layer;
    if (acquired) {
        if (!movie) draw_overlays();
        if (test) capture(stereo && !movie ? 2 : 1);
        glFlush();
        XrSwapchainImageReleaseInfo release = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        XR(xrReleaseSwapchainImage(chain, &release));
        acquired = 0;
        if (stereo && !movie) {
            for (int i = 0; i < 2; ++i) {
                image.imageArrayIndex = i;
                eyes[i] = (XrCompositionLayerProjectionView){XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW,
                    .pose=views[i].pose, .fov=views[i].fov, .subImage=image};
            }
            layer = (const XrCompositionLayerBaseHeader *)&projection;
        } else {
            const XrQuaternionf q = anchor.orientation;
            quad.pose.position.x -= 1.8f * (2.f*q.y*q.w);
            quad.pose.position.z -= 1.8f * (1.f-2.f*q.y*q.y);
            layer = (const XrCompositionLayerBaseHeader *)&quad;
        }
        if (anchored) { end.layerCount = 1; end.layers = &layer; }
    }
    XR(xrEndFrame(session, &end));
    return 1;
}

static int shutdown_xr(void *unused) {
    update_haptics(0);
    if (session) xrDestroySession(session);
    if (instance) xrDestroyInstance(instance);
    return 1;
}

void quest_present(int movie) {
    if (!begin(movie)) {
        fprintf(stderr, "[xr] leaving game\n");
        fam_glt_call(shutdown_xr, NULL);
        exit(0);
    }
}

#include "win32hle.h"

// Read through the running game's own rw_data.dll mounts on the game thread.
// The buffer is in guest memory. dtaRead stops at EOF and returns the byte count.
unsigned quest_read_asset(void *buf, unsigned limit, const char *name) {
    uint32_t va = hle_va(buf);
    SDL_strlcpy(buf,name,limit);
    uint32_t file = hle_call_guest(0x110018a0,2,(uint32_t[]){va,1});
    if (file == UINT32_MAX) return 0;
    uint32_t n = hle_call_guest(0x110025c0,3,(uint32_t[]){file,va,limit});
    hle_call_guest(0x110023e0,1,&file);
    return n < limit ? n : 0;
}

static uint32_t player_game(void) {
    uint32_t mission = MEM32(0x63788c);
    return mission ? MEM32(mission + 0x24) : 0;
}

// Game 1.2 at 0x591682 checks the current weapon's scope flag and
// toggles camera 5. Follow that camera across hits, reloads and holstering
// without changing the player's preferred walking view.
static int scope_view(void) {
    uint32_t game = player_game();
    return game && MEM32(game + 0x5c) == SCOPE_VIEW;
}

// Like the scope, the wagon has only an eye-level camera (0x5f10a6).
// Keep the selected walking view for when Tommy steps out.
static int fixed_first_person(void) {
    uint32_t game = player_game(), view = game ? MEM32(game + 0x5c) : 0;
    return view == SCOPE_VIEW || view == WAGON_VIEW;
}

// Keep the game's camera in the second chase mode while rendering the
// cockpit. Cycling once exposes that chase view, then the original cycle
// continues. No extra mode number is written to game memory or saves.
static int cockpit = 1;
extern void __real_recomp_game_005ED190(void);
void __wrap_recomp_game_005ED190(void) {
    uint32_t game = player_game();
    if (game && g_ecx == game + 0x4c && MEM32(g_esp + 4)) {
        MEM32(0x6d4b20) = CHASE_VIEW;
        cockpit = 1;
    }
    __real_recomp_game_005ED190();
}

extern void __real_recomp_game_005ED400(void);
void __wrap_recomp_game_005ED400(void) {
    uint32_t game = player_game();
    // SetMode(-1, true) is the regular cycle command at 0x59398c.
    if (game && g_ecx == game + 0x4c && MEM32(game + 0x58) &&
        MEM32(g_esp + 4) == UINT32_MAX && MEM8(g_esp + 8)) {
        if (MEM32(game + 0x5c) == CHASE_VIEW && cockpit && stereo) {
            MEM32(g_esp + 4) = CHASE_VIEW;
            cockpit = 0;
        } else if (MEM32(game + 0x60) == CHASE_VIEW) {
            cockpit = 1;
        }
    }
    __real_recomp_game_005ED400();
}

// Game.exe requests a 16..83 ms frame at 0x5BE7D1. While xrWaitFrame
// paces the game, remove the extra 16 ms floor. Keep LS3D's elapsed time
// calculation and its 83 ms clamp across stalls and headset sleep.
extern void __real_recomp_ls3df_10072100(void);
void __wrap_recomp_ls3df_10072100(void) {
    if (running && frame.shouldRender && MEM32(g_esp + 8) == 16 && MEM32(g_esp + 12) == 83)
        MEM32(g_esp + 8) = 1;
    __real_recomp_ls3df_10072100();
}

// LS3DF 1.2 I3D_driver::Render(driver, scene). The camera must move before
// ProcessPortals and occluder selection. Keep simulation and scripted cameras
// independent of head movement, including when the same frame is drawn twice.
static const float *trackingCamera;
static const float *spriteCamera;
static const CabinGlass *cabin;
static const float *steering;
static uint32_t flareFrame;

const float *quest_sprite_camera(void) {
    return spriteCamera;
}

// I3D_lensflare draws one local glow at 0x1000a2cc or a sequence of
// lens reflections at 0x1000a9fe. The first argument is its scene node.
extern void __real_recomp_ls3df_10009890(void);
void __wrap_recomp_ls3df_10009890(void) {
    uint32_t previous = flareFrame;
    flareFrame = MEM32(g_esp + 4);
    if (!display.lens_flare && quest_flare_count() > 1)
        g_esp += 12; // ret 8 at 0x1000aa20
    else
        __real_recomp_ls3df_10009890();
    flareFrame = previous;
}

uint32_t quest_flare_count(void) {
    return flareFrame ? MEM32(flareFrame + 0x264) : 0;
}

int quest_flare_uniforms(int matrix, const void *vertices, const float projection[16],
                         unsigned width, unsigned height) {
    // Only a local glow has one quad centred on the light.
    if (!trackingCamera || quest_flare_count() != 1) return 0;
    const ScreenVertex *v = vertices;
    float source[3], m[2][16];
    memcpy(source,hle_ptr(flareFrame+0x40),sizeof source);
    if (!flare_projection(m,tracked,views,trackingCamera,source,projection,
                          .5f*(v[0].x+v[3].x),.5f*(v[0].y+v[3].y),width,height,scopeFrame)) return 0;
    fam_glUniformMatrix4fv(matrix,2,GL_FALSE,&m[0][0]);
    return 1;
}

int quest_steering_matrix(const float world[16]) {
    return steering && !memcmp(world,steering,3*sizeof(float)) &&
           !memcmp(world+12,steering+12,3*sizeof(float));
}

// Game 1.2 builds the vehicle's deformation list at 0x4c0570. Each
// 0x34-byte entry points at a visual, with its kind at +0xc (0x4d1b74,
// 0x4d1c35). The game hides the roof at 0x42bae6 when the top is down.
static void cabin_parts(CabinGlass *glass, uint32_t car) {
    uint32_t first = MEM32(car+0x70+0x218), end = MEM32(car+0x70+0x21c);
    if (!first || end <= first || (end-first)%0x34) return;
    for (uint32_t p=first; p<end; p+=0x34) {
        unsigned kind = MEM16(p+0xc);
        if (kind != DEFORM_GLASS && kind != DEFORM_ROOF) continue;
        uint32_t node = MEM32(p);
        if (node) cabin_part(glass,kind,MEM32(node+0xac)&1,hle_ptr(node+0x10));
    }
}

float quest_glass_opacity(const float world[16]) {
    float opacity = glass_opacity(cabin,world);
    static unsigned count;
    if (test && opacity < 1.f && count++ % 360 == 0)
        fprintf(stderr,"[glass] cabin opacity x%.2f\n",opacity);
    return opacity;
}
extern void __real_recomp_ls3df_10062030(void);
static void camera_call(uint32_t camera, uint32_t method) {
    uint32_t saved = g_ecx;
    g_ecx = camera;
    hle_call_guest(method, 0, NULL);
    g_ecx = saved;
}

static void frame_matrix(uint32_t node, float world[16]) {
    if (!(MEM32(node + 0xac) & 0x20)) camera_call(node, 0x1001c7d0);
    memcpy(world, hle_ptr(node + 0x10), 16*sizeof(float));
}

// In 15a the newspapers land under the table. In i04 and 20x the
// backdrop stays in the level while the camera cuts to another set.
// Use the recorded camera, independent of head motion and visibility.
enum { MAX_PAGES = 4 };
typedef struct {
    uint32_t pages[MAX_PAGES], stack;
    unsigned count;
    int shot, menu;
} Newspapers;
static const Newspapers *newspapers;

// 15a parks two papers outside the original camera's narrow field of
// view. Each model jumps onto the stack when its child starts spinning.
// The model origins are up to 4 cm apart on the stack, over 30 cm off it.
static int on_stack(uint32_t model, uint32_t stack) {
    float delta[3];
    for (int i=0; i<3; ++i) delta[i] = MEMF(model + 0x40 + 4*i) - MEMF(stack + 0x40 + 4*i);
    return dot3(delta,delta) < .1f*.1f;
}

static Newspapers newspaper_scene(const float camera[16]) {
    static const char *const bar[MAX_PAGES] = {
        "FMVnoviny_slozene5.Base", "FMVnoviny_slozene4.Base", "FMVnoviny_slozene2.Base"
    };
    static const char *const interlude[MAX_PAGES] = {"FMV nov_I4.Base"};
    static const char *const ending[MAX_PAGES] = {
        "FMV noviny_1.Base", "FMV noviny_2.Base", "FMV noviny_3.Base", "FMV noviny_4.Base"
    };
    Newspapers set = {0};
    uint32_t box = fam_find_frame("FMVBox-cerny");
    const char *const *names = bar;
    if (!box) {
        box = fam_find_frame("FMV Box-cerny");
        if (!box) return set;
        names = fam_find_frame(interlude[0]) ? interlude : ending;
    }
    for (unsigned i=0; i<MAX_PAGES && names[i]; ++i) {
        uint32_t page = fam_find_frame(names[i]);
        if (!page || MEM32(page + 0x110) != 1) continue;
        if (names == bar && i == 0) set.stack = MEM32(page + 0x120);
        set.pages[set.count++] = page;
    }
    if (set.count && (MEM32(box + 0xac) & 1)) {
        float world[16], delta[3];
        frame_matrix(box, world);
        for (int i=0; i<3; ++i) delta[i] = camera[12+i] - world[12+i];
        // All three recorded cameras are within 6.5 model units of the
        // box pivot. The bar uses a scaled-down copy of the same box.
        set.shot = dot3(delta,delta) < 6.5f*6.5f*dot3(world,world);
        set.menu = MEM32(0x6bd890) != 0; // GM_Menu::activeMenuWindow
    }
    return set;
}

int quest_newspaper_shot(void) {
    return newspapers && newspapers->shot;
}

int quest_hide_newspaper_draw(const float world[16], int screen) {
    if (!newspapers) return 0;
    // Pause draws its controls inside the same LS3D pass as the frozen shot.
    if (newspapers->shot && newspapers->menu) return !screen;
    // Keep only the montage during the shot, then hide those same
    // pages. The handheld paper and table prop have separate visuals.
    if (!screen) {
        for (unsigned i=0; i<newspapers->count; ++i) {
            // LS3D updates the matrix during culling. In 20x a disabled
            // model can still have the same identity matrix as the sky.
            uint32_t page = newspapers->pages[i], model = MEM32(page + 0x120);
            if ((MEM32(page + 0xac) & 0x21) != 0x21 || !model || !(MEM32(model + 0xac) & 1))
                continue;
            if (!memcmp(world, hle_ptr(page + 0x10), 16*sizeof(float)))
                return !newspapers->shot || (newspapers->stack && !on_stack(model,newspapers->stack));
        }
    }
    return newspapers->shot;
}

static void render_cutscene(const float camera[16]) {
    Newspapers papers = newspaper_scene(camera);
    newspapers = papers.count ? &papers : NULL;
    if (test) {
        static int last;
        if (last != papers.shot)
            fprintf(stderr,"[papers] %s, %u pages at %.2f %.2f %.2f\n",
                    papers.shot ? "start" : "end",papers.count,camera[12],camera[13],camera[14]);
        last = papers.shot;
    }
    // In 15c the script hides the counter but leaves Vincenzo's room
    // chair behind the animated one. Their positions differ, so hide
    // the room model for the entire draw, even when the prop is offscreen.
    uint32_t prop = fam_find_frame("fmv@zidle02");
    uint32_t chair = prop && (MEM32(prop+0xac) & 1) ? fam_find_frame("@zidle02") : 0;
    if (chair && !(MEM32(chair+0xac) & 1)) chair = 0;
    if (chair) MEM32(chair+0xac) &= ~1u;
    __real_recomp_ls3df_10062030();
    if (chair) MEM32(chair+0xac) |= 1;
    newspapers = NULL;
}

// The bank keys and first aid kits use a skeletal clip without a motion
// track. Tommy can still report idle (action 1) while reaching for them.
// Follow the selected blend slot (0x40e890), ignoring the outgoing clip.
static int pickup_animation(uint32_t player) {
    uint32_t slot = MEM32(player + 0xd8);
    if (slot > 1 || !MEM8(player + 0xc8 + 3 * slot)) return 0;
    // 0x574293 passes a pose ID. person_playanim passes -1 at 0x585eec.
    uint32_t pose = MEM32(player + 0xe0 + 4 * slot);
    if (pose != UINT32_MAX) {
        pose &= 0x1ff;
        return pose >= 0xa4 && pose <= 0xa6; // Ground, waist and overhead (0x62ea58).
    }
    // LS3D GetAnimationSet (0x10033860) and the game's name cache (0x4104f0).
    uint32_t model = MEM32(player + 0x68);
    uint32_t slots = model ? MEM32(model + 0x150) : 0;
    uint32_t clip = slots ? MEM32(slots + 0x1c * slot + 8) : 0;
    uint32_t first = MEM32(0x647d88), end = MEM32(0x647d8c);
    if (!clip || !first || end <= first) return 0;
    for (uint32_t i = 0; i < (end - first) / 8; ++i) {
        if (MEM32(first + 8 * i) != clip) continue;
        uint32_t name = MEM32(first + 8 * i + 4);
        return name && !strncasecmp(hle_ptr(name + 8), "sbirani", 7);
    }
    return 0;
}

enum ScriptedView { SCRIPT_NONE, SCRIPT_MOTION, SCRIPT_PICKUP };
static enum ScriptedView scripted_third_person(uint32_t player) {
    if (pickup_animation(player)) return SCRIPT_PICKUP;
    // Doors can open before the kick ends. Follow action 4 and its motion
    // track at +0xe8 (0x573b39) until the animation stops.
    if (MEM32(player + 0x40c) != 4) return SCRIPT_NONE;
    uint32_t first = MEM32(0x63d2dc), end = MEM32(0x63d2e0);
    uint32_t index = MEM32(player + 0xe8);
    if (!first || end <= first || index >= (end - first) / 0x64) return SCRIPT_NONE;
    const char *track = hle_ptr(first + index * 0x64);
    if (!strcasecmp(track, "VykopnutiDveri.tck")) return SCRIPT_MOTION;
    if (strcasecmp(track, "ZradceZOkna.tck")) return SCRIPT_NONE;
    uint32_t name = MEM32(MEM32(0x63788c) + 0x68);
    return name && !strcasecmp(hle_ptr(name), "mise13-zradce") ? SCRIPT_MOTION : SCRIPT_NONE;
}

// Resolve the current model each frame. Mission changes and entering a
// vehicle can replace both the model and its parent.
static uint32_t camera_player(uint32_t game, enum TouchMode mode) {
    if (!game) return 0;
    uint32_t camera = MEM32(game + 0x50);
    uint32_t player = MEM32(game + 0xe4);
    if (!camera || !player || MEM32(game + 0x54) != player || !MEM32(player + 0x68)) return 0;
    // Input, aiming and rendering must agree on the current vehicle.
    if (MEM32(game + 0x5c) == WAGON_VIEW) {
        // The camera and Tommy must both be inside the same carriage.
        // A trailing carriage has its own frame, separate from the engine.
        uint32_t wagon = MEM32(player + 0x98), parent = MEM32(game + 0x4c);
        if (mode != TOUCH_FOOT || !wagon || MEM32(wagon + 0x10) != 8 || !parent ||
            MEM32(camera + 0x120) != parent || MEM32(MEM32(player + 0x68) + 0x120) != parent) return 0;
    } else if (mode == TOUCH_GUNNER) {
        uint32_t car = MEM32(game + 0x58);
        if (car) {
            uint32_t chassis = MEM32(car + 0x68);
            if (MEM32(car + 0x10) != 4 || !chassis ||
                MEM32(MEM32(player + 0x68) + 0x120) != chassis) return 0;
        } else {
            // Mode 23 can precede attachment to the truck bed.
            uint32_t parent = MEM32(game + 0x4c);
            if (!parent || MEM32(camera + 0x120) != parent) return 0;
        }
    }
    return player;
}

static uint32_t player_pov(uint32_t camera, float base[16], float actor[16], int rendering) {
    uint32_t game = player_game();
    if (!game || MEM32(game + 0x50) != camera || fam_cutscene_playing()) return 0;
    enum TouchMode mode = fam_touch_mode();
    uint32_t player = camera_player(game, mode);
    if (!player) return 0;
    uint32_t model = MEM32(player + 0x68), car = MEM32(player + 0x98);
    uint32_t attached = MEM32(game + 0x58);
    if (mode == TOUCH_GUNNER) {
        float vehicle[16];
        frame_matrix(attached ? MEM32(attached + 0x68) : MEM32(game + 0x4c), vehicle);
        if (!attached) gunner_view(base, vehicle, thirdPerson);
        if (thirdPerson) return 0;
        frame_matrix(model, actor);
        // The actor root stays in the passenger seat while the animated
        // pelvis leans out. Keep the headset and the gun inside together.
        if (attached) seated_view(base, vehicle, actor, .90f, 0);
        return model;
    }
    uint32_t cameraMode = MEM32(game + 0x5c);
    if (cameraMode != WAGON_VIEW && car && car != attached) return 0;
    if (attached && MEM32(attached + 0x10) != 4) return 0;
    uint32_t animation = MEM32(player + 0x70);
    enum PlayerView view = player_view(cameraMode, car != 0, attached != 0,
                                       cockpit, thirdPerson, animation);
    if (view == WALKING && scripted_third_person(player)) view = NATIVE_VIEW;
    if (rendering) {
        int outside = door.exterior;
        door_view(&door, view, SDL_GetTicks(), base);
        if (test && outside != door.exterior)
            fprintf(stderr, "[pov] door %s fade %.2f animation %#x\n",
                    door.exterior ? "third person" : "return", door.opacity, animation);
    }
    if (door.exterior || view == NATIVE_VIEW || view == THROUGH_DOOR) return 0;

    frame_matrix(model, actor);
    if (view == SEATED) {
        uint32_t chassis = MEM32(car + 0x68);
        if (!chassis) return 0;
        // G_Player caches the animated "base" frame at 0x5940fd.
        uint32_t pelvis = MEM32(player + 0xab4);
        float hips = .90f;
        if (pelvis) {
            float bone[16], delta[3];
            frame_matrix(pelvis, bone);
            for (int i=0; i<3; ++i) delta[i] = bone[12+i] - actor[12+i];
            float height = dot3(delta, actor+4);
            if (height > .15f && height < 1.4f) hips = height;
        }
        float vehicle[16];
        frame_matrix(chassis, vehicle);
        seated_view(base, vehicle, actor, hips, fam_car_glance());
    } else {
        // 0x57f980 commits the stance after checking overhead clearance.
        uint32_t now = MEM32(game + 0x2b0c);
        float height = walking_height(&crouch, model, now, MEM8(player + 0x1e4));
        float direction[3];
        memcpy(direction, hle_ptr(player + 0x30), sizeof direction);
        if (cameraMode == WAGON_VIEW) {
            // Walking and turning use local coordinates. Only the camera
            // needs the world heading, including this frame's stick turn.
            float wagon[16], x = direction[0], z = direction[2];
            frame_matrix(MEM32(game + 0x4c), wagon);
            for (int i=0; i<3; ++i) direction[i] = x*wagon[i] + z*wagon[8+i];
        }
        base[9] = 0; // Head pitch is entirely physical, including during recoil.
        face_player(base, direction);
        walking_view(base, actor, height, bodyYaw);
        if (test && rendering && (climb.model || MEM32(player+0x40c) == 11 ||
                                  (animation & 0x1ff) == 0x66 || (animation & 0x1ff) == 0x67))
            fprintf(stderr,"[jump] %u pose %#x root %.4f %.4f %.4f view %.4f %.4f %.4f\n",
                    now, animation, actor[12], actor[13], actor[14], base[12], base[13], base[14]);
    }
    if (test) {
        static unsigned count;
        static enum PlayerView previous;
        if (previous != view || count++ % 120 == 0 ||
            (view == WALKING && rendering && crouch.phase > 0 && crouch.phase < 1)) {
            fprintf(stderr, "[pov] %s height %.2f m, side %d\n",
                    view == SEATED ? "cabin" : "foot",
                    base[13]-actor[13], fam_car_glance());
            previous = view;
        }
    }
    return model;
}

static XrPosef tracking_origin(void) {
    if (!levelTest) return anchor;
    XrPosef pose = tracked;
    if (rollTest) {
        XrQuaternionf q=pose.orientation;
        float c=cosf(rollTest*.008726646f), s=sinf(rollTest*.008726646f);
        pose.orientation=(XrQuaternionf){q.x*c-q.y*s,q.y*c+q.x*s,q.z*c-q.w*s,q.w*c+q.z*s};
    }
    pose = yaw_origin(pose, turnTest * .017453293f);
    XrQuaternionf q = pose.orientation;
    float c=cosf(tiltTest*.008726646f), s=sinf(tiltTest*.008726646f);
    pose.orientation=(XrQuaternionf){q.x*c+q.w*s,q.y*c+q.z*s,q.z*c-q.y*s,q.w*c-q.x*s};
    return pose;
}

// Debug input uses the recentered tracking space so turning the headset
// leaves the virtual controller still, just like a stationary Touch.
static int right_pose(XrPosef *out) {
    if (!handTest) {
        if (handTracked) *out = hand;
        return handTracked;
    }
    if (handTest < 0) return 0;
    XrPosef origin = inSeries ? seriesOrigin : tracking_origin();
    float a[3][3];
    axes(origin.orientation, a);
    float reach = .38f + testReach, side = .19f + testSide;
    origin.position.x += side*a[0][0]-.16f*a[1][0]-reach*a[2][0];
    origin.position.y += side*a[0][1]-.16f*a[1][1]-reach*a[2][1];
    origin.position.z += side*a[0][2]-.16f*a[1][2]-reach*a[2][2];
    *out = yaw_origin(origin, -testYaw*.017453293f);
    XrQuaternionf q = out->orientation;
    float c=cosf(testPitch*.008726646f), s=sinf(testPitch*.008726646f);
    out->orientation = (XrQuaternionf){q.x*c+q.w*s,q.y*c+q.z*s,q.z*c-q.y*s,q.w*c-q.x*s};
    return 1;
}

static uint32_t camera_character(void) {
    if (!stereo || door.exterior) return 0;
    enum TouchMode mode = fam_touch_mode();
    if (mode != TOUCH_FOOT && mode != TOUCH_GUNNER) return 0;
    uint32_t game = player_game();
    uint32_t player = camera_player(game, mode);
    if (!player || mode == TOUCH_GUNNER) return player;
    // Input and the player tick can run before the first exterior draw.
    uint32_t view = MEM32(game + 0x5c);
    if ((view != WALK_VIEW && view != SCOPE_VIEW && view != WAGON_VIEW) || MEM32(game + 0x58) ||
        vehicle_transition(MEM32(player + 0x70))) return 0;
    return player;
}

static XrPosef view_origin(void) {
    // Both walking cameras inherit the yaw already applied to the player,
    // even while the script temporarily takes over movement and aim.
    return camera_character() ? yaw_origin(tracking_origin(), -bodyYaw) : tracking_origin();
}

static uint32_t active_character(void) {
    uint32_t player = camera_character();
    return player && !scripted_third_person(player) ? player : 0;
}

static int player_in_control(uint32_t player) {
    return !MEM8(player + 0xada) && MEM8(player + 0x5d) && !MEM32(player + 0x9c);
}

// Scripted seating (0x57e156) installs the seated pose without clearing
// the steering state as normal entry does at 0x57178b. If it survived a
// scene change, 0x57b06d skips binding the steering clip and 0x57b351
// keeps seeking the old track. Let action 9 bind the right clip itself.
static void recover_steering(uint32_t actor) {
    if (MEM32(actor + 0x40c) != 9 || MEM32(actor + 0x5e4) != 1 ||
        (int32_t)MEM32(actor + 0x5e8) >= 0 || MEM32(actor + 0xac)) return;
    unsigned pose = MEM32(actor + 0x70) & 0x1ff;
    if ((pose != 0xf6 && pose != 0xf7) || (MEM32(actor + 0x74) & 0x1ff) != pose) return;
    uint32_t game = player_game(), car = MEM32(actor + 0x98);
    if (!game || actor != MEM32(game + 0xe4) || !car || car != MEM32(game + 0x58) ||
        !player_in_control(actor) || fam_touch_mode() != TOUCH_CAR) return;
    MEM32(actor + 0x5e4) = 0;
    if (test) fprintf(stderr, "[grip] rebinding steering from seated pose %#x\n", pose);
}

extern void __real_recomp_game_0057A710(void);
void __wrap_recomp_game_0057A710(void) {
    recover_steering(g_ecx);
    __real_recomp_game_0057A710();
}

int quest_character_view(void) {
    return active_character() != 0;
}

int quest_first_person(void) {
    return quest_character_view() && (!thirdPerson || fixed_first_person());
}

// Read the native gun before place_item moves it. After a menu or item
// change the first player tick may have no right controller. The next
// input sample still needs the grip location as soon as tracking returns.
static void remember_grip(uint32_t player) {
    uint32_t root=MEM32(player+0x564), muzzle=MEM32(player+0x210);
    if (!root || !muzzle || !(MEM32(root+0xac)&1) ||
        (root==swing.gun.root && muzzle==swing.gun.muzzle)) return;
    float model[16],end[16];
    frame_matrix(root,model);
    frame_matrix(muzzle,end);
    swing.gun.barrel=grip_offset(&swing.gun.x,&swing.gun.y,model,end);
    swing.gun.root=root;
    swing.gun.muzzle=muzzle;
}

// Test the current hands, even before this frame's player tick or draw.
// OpenXR forward is -Z. The handle is specified in game coordinates.
static int supporting_weapon(XrPosef right,XrPosef left) {
    BodySupport grip=body_support(swing.kind==ITEM_BAT ? BODY_BAT : BODY_HELD,swing.gun.barrel,swing.item);
    if (!grip.radius) return 0;
    uint32_t root=MEM32(swing.owner+0x564);
    if (!root || !(MEM32(root+0xac)&1)) return 0;
    if (swing.kind!=ITEM_BAT &&
        (root!=swing.gun.root || MEM32(swing.owner+0x210)!=swing.gun.muzzle)) return 0;
    float rel[4][3];
    relative_pose(left,right,rel);
    BodyPoint centre=support_center(grip,swing.gun.barrel);
    float d[]={rel[3][0]-swing.gun.x-centre.x,
               rel[3][1]-swing.gun.y-centre.y,rel[3][2]+centre.z};
    return dot3(d,d)<grip.radius*grip.radius;
}

// 0x583799: four attacks in a chain, reset after 1200 ms.
static unsigned next_combo(uint32_t now) {
    return now-swing.lastAttack<1200 && swing.combo<4 ? swing.combo+1 : 1;
}

static void swing_control(uint32_t player, float *axis, float dt) {
    // A rejected detailed intersection must not carry over to another tick.
    meleeTrace.target=0;
    uint32_t kind=player ? MEM32(player+0x1e8) : ITEM_FISTS;
    int melee=punch_item(kind) || swing_item(kind);
    touch_triggers(&touch,axis,melee);
    int direct=player && !thirdPerson && MEM32(player_game()+0x5c)==WALK_VIEW;
    int offhand=direct && kind>=1 && kind<=ITEM_THROWABLE;
    if (!player || (!melee && !offhand) ||
        MEM32(player+0x6f8) || MEM32(player+0x700) ||
        touch.direction || touch.map_open || MEM8(player+0x230)) {
        swing=(Swing){0};
        return;
    }
    uint16_t item=MEM16(player+0x4a0);
    if (swing.owner!=player || swing.kind!=kind || swing.item!=item || swing.direct!=direct)
        swing=(Swing){.kind=kind,.owner=player,.item=item,.direct=direct};
    // Both use class 7. The bat has hit1..hit4, the crowbar only hit2..hit4.
    swing.baseballBat=direct && kind==ITEM_BAT && MEM32(player+0x59c)==4;
    uint32_t action=MEM32(player+0x40c);
    enum SwingPhase phase=swing_phase(action,MEM32(player+0x70)&0x1ff,MEM32(player+0x234));
    XrPosef pose;
    int previous=swing.pulse>0;
    unsigned open=closed_grip(fingerInput[0].grip) ? 0 : 1;
    if (kind==ITEM_FISTS) {
        if (!closed_grip(fingerInput[1].grip)) open|=2;
        if (MEM32(player_game()+0x5c)!=WALK_VIEW) phase=SWING_BLOCKED;
    }
    const XrPosef *right=right_pose(&pose) ? &pose : NULL;
    const XrPosef *left=leftTracked ? &leftHand : NULL;
    // Ignore both open and closed hands on the weapon. Pulling away
    // must not complete a punch begun during a two-handed swing.
    if (left && right && supporting_weapon(*right,*left)) left=NULL;
    if (swing_hands(&swing,kind,left,right,tracked,dt,phase,open)) {
        if (direct) {
            memset(&meleeTrace,0,sizeof meleeTrace);
            // An empty windup must neither advance nor refresh a combo.
            if (!swing.strike.windup) {
                uint32_t now=MEM32(player_game()+0x2b0c);
                swing.combo=next_combo(now);
                swing.lastAttack=now;
            }
        } else axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT]=1;
        if (test && !previous) fprintf(stderr,"[touch] %s %s %.2f m/s\n",
            punch_item(strike_kind(&swing)) ? "punch" : "swing",swing.strike.side ? "right" : "left",swing.strike.speed);
    }
}

static int equipped(uint32_t player) {
    uint32_t kind = MEM32(player+0x1e8);
    return kind >= 1 && kind <= 3 && !MEM8(player+0xada) &&
           !MEM32(player+0x6f8) && !MEM32(player+0x700);
}

// Only the selected exterior walking view uses the headset to aim.
// Temporary exterior shots, vehicle gunners and the scope keep their controls.
static int head_aim(uint32_t player) {
    return player && thirdPerson && !fixed_first_person() && fam_touch_mode() == TOUCH_FOOT &&
           player_in_control(player) && equipped(player);
}

int quest_block_fire(void) {
    if (!stereo || (thirdPerson && !fixed_first_person())) return 0;
    uint32_t player = active_character();
    // Don't fire down the stock camera ray while waiting for attachment.
    if (!player) return fam_touch_mode() == TOUCH_GUNNER;
    XrPosef pose;
    return equipped(player) && !right_pose(&pose);
}

// Game 1.2 draws the cinema bars at 0x5fb505, the player's blood
// splatter at 0x5fb52c and the sight at 0x5fc213. Leave HUD timers alone.
extern void __real_recomp_game_005FB060(void);
static uint32_t hudFlags, cutsceneFadeRGB;
uint32_t quest_hud_flags(void) { return hudFlags; }
int quest_dashboard(void) { return dash.ready && fam_touch_mode()==TOUCH_CAR; }
void __wrap_recomp_game_005FB060(void) {
    const uint32_t hud = 0x6bf980, flags = hud + 0x40a4, sight = 0x20, bars = 0x4000;
    const uint32_t blood = 0x2000000;
    if (g_ecx != hud) {
        __real_recomp_game_005FB060();
        return;
    }
    // Game 1.2 hides the first ten draws (0x5a36fc, 0x5bea3b). In 11-03
    // and 11-05 Tommy is still in a temporary car when those draws end.
    // Keep the opening fade opaque until the script starts the fade-in.
    // G_Interface sets the direction at 0x5fa398 and draws at 0x601202.
    static int hideSpawnCar;
    const uint32_t mission = MEM32(0x63788c), fade = hud + 0x4478;
    const uint32_t color = MEM32(fade);
    if (!mission || !(MEM32(flags) & 0x8000) || !MEM8(hud + 0x447c) || (color & 0xffffff))
        hideSpawnCar = 0;
    else if (MEM32(mission + 0x78) == 10)
        hideSpawnCar = fam_touch_mode() == TOUCH_CAR;

    int firstPerson = quest_first_person();
    int vrSight = firstPerson || head_aim(active_character());
    // Camera 5 sets 0x20000 at 0x5f322a. Its 4:3 mask (0x5fb56f)
    // belongs on the flat screen only. Keep the other HUD draws intact.
    const uint32_t scopeMask = 0x20000;
    uint32_t hidden = MEM32(flags) & ((stereo ? bars | scopeMask : 0) | (firstPerson ? blood : 0) |
                                     (vrSight || !display.crosshair ? sight : 0));
    if (display.crosshair && vrSight && (hidden & sight) &&
        !(MEM32(flags) & 0x801) && !(MEM32(player_game() + 0x64) & 8)) {
        float spread;
        memcpy(&spread, hle_ptr(hud + 0x423c), sizeof spread);
        reticleGap = fminf(14.f, fmaxf(4.f, spread * 4.5f));
    }
    MEM32(flags) &= ~hidden;
    hudFlags = stereo ? MEM32(flags) : 0;
    // The recorder sets opacity and RGB separately at 0x5fa410. Only
    // match this colour while G_Interface is drawing the active fade.
    cutsceneFadeRGB = stereo && MEMF(hud + 0x4484) > 0 ? MEM32(hud + 0x4488) : 0;
    if (hideSpawnCar) MEM32(fade) = 0xff000000;
    // Game 1.2 checks the PC Controls subtitle option at 0x601375. Apply
    // the Quest setting only during the HUD draw, leaving the profile intact.
    const uint32_t subtitles = 0x6d4b47;
    uint8_t savedSubtitles = MEM8(subtitles);
    MEM8(subtitles) = display.subtitles;
    __real_recomp_game_005FB060();
    MEM8(subtitles) = savedSubtitles;
    if (hideSpawnCar) MEM32(fade) = color;
    hudFlags = cutsceneFadeRGB = 0;
    MEM32(flags) |= hidden;
}

// Rotate only the four strokes about their projected centre. gl_PointCoord
// runs down the screen. A 40-unit point holds 60 design units at 2/3 scale.
static GLuint reticle_program(void) {
    const char *vs =
        "#version 300 es\n#extension GL_OVR_multiview2 : require\n"
        "layout(num_views=2) in; uniform vec2 center[2]; uniform highp vec2 extent;"
        "uniform vec2 horizonUp[2]; flat out vec2 up;"
        "void main(){gl_Position=vec4(center[gl_ViewID_OVR],0.,1.);"
        "up=horizonUp[gl_ViewID_OVR];"
        "gl_PointSize=40.*max(extent.x,extent.y)/1440.;}";
    const char *fs =
        "#version 300 es\nprecision mediump float;out vec4 color;"
        "uniform float gap; uniform highp vec2 extent; flat in vec2 up;"
        "void main(){vec2 d=(gl_PointCoord-.5)*vec2(60.,-60.)*max(extent.x,extent.y)/extent;"
        "vec2 p=abs(vec2(dot(d,vec2(up.y,-up.x)),dot(d,up)));"
        "float along=max(p.x,p.y),across=min(p.x,p.y);"
        "float edge=max(across-1.,abs(along-gap-5.5)-5.5);"
        "if(edge>1.5)discard;"
        "color=vec4(vec3(mix(1.,.02,smoothstep(-.5,.5,edge))),1.-smoothstep(.5,1.5,edge));}";
    return quest_program(vs, fs, "reticle");
}

unsigned quest_program(const char *vs, const char *fs, const char *name) {
    GLuint p = glCreateProgram();
    for (int i=0; i<2; ++i) {
        GLuint shader = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        glShaderSource(shader, 1, i ? &fs : &vs, NULL);
        glCompileShader(shader);
        glAttachShader(p, shader);
        glDeleteShader(shader);
    }
    glLinkProgram(p);
    GLint linked;
    glGetProgramiv(p, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[256] = {0};
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        fprintf(stderr, "[xr] %s: %s\n", name, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

// Compare the game's shot vector with the actual GL crosshair in each
// eye. On foot, sample at the depth the game picked before adding spread.
static void check_reticle(XrPosef pointer, const float center[4]) {
    float aim[16], d[3], localPoint[3];
    const float *ray=testRay+3;
    tracked_camera(aim,testCamera,tracked,pointer);
    float forward=dot3(ray,aim+8);
    if (!(forward>0)) {
        fprintf(stderr,"[sight] shot points away from marker\n");
        return;
    }
    for (int i=0;i<3;i++) d[i]=testTarget[i]-aim[12+i];
    float depth=fam_touch_mode()==TOUCH_FOOT ? dot3(d,aim+8) : reticleDistance;
    for (int i=0;i<3;i++) d[i]=aim[12+i]-testRay[i];
    float t=(depth+dot3(d,aim+8))/forward;
    for (int i=0;i<3;i++) d[i]=testRay[i]-testCamera[12+i]+t*ray[i];
    for (int i=0;i<3;i++) localPoint[i]=dot3(testCamera+4*i,d);
    for (int eye=0;eye<2;eye++) {
        float m[16], clip[4];
        eye_projection(m,tracked,&views[eye],(const float[16]){0});
        for (int i=0;i<4;i++)
            clip[i]=m[i]*localPoint[0]+m[i+4]*localPoint[1]+m[i+8]*localPoint[2]+m[i+12];
        float x=center[eye*2], y=center[eye*2+1];
        fprintf(stderr,"[sight] eye %d center %.2f %.2f delta %.2f %.2f px at %.3f m\n",eye,
                (1+x)*quest_width*.5f,(1-y)*quest_height*.5f,
                (clip[0]/clip[3]-x)*quest_width*.5f,(y-clip[1]/clip[3])*quest_height*.5f,depth);
    }
}

static int reticle_pose(XrPosef *pointer) {
    uint32_t player = active_character();
    if (head_aim(player)) {
        *pointer = tracked;
        return 1;
    }
    return trackedGun && quest_first_person() && equipped(player) && right_pose(pointer);
}

static void draw_reticle(XrPosef pointer) {
    static GLuint program;
    static GLint center = -1, gap = -1, extent = -1, horizonUp = -1;
    static int initialized;
    if (!initialized) {
        initialized = 1;
        program = reticle_program();
        if (!program) return;
        center = glGetUniformLocation(program, "center");
        horizonUp = glGetUniformLocation(program, "horizonUp");
        gap = glGetUniformLocation(program, "gap");
        extent = glGetUniformLocation(program, "extent");
    }
    if (!program) return;
    float pos[4], up[4];
    XrPosef origin=tracking_origin();
    for (int i=0; i<2; ++i) {
        if (!reticle_center(pos+2*i, pointer, &views[i])) return;
        reticle_up(up+2*i,origin,&views[i]);
    }
    if (testShot) check_reticle(pointer,pos);
    glUseProgram(program);
    glUniform2fv(center, 2, pos);
    glUniform2fv(horizonUp, 2, up);
    glUniform1f(gap, reticleGap);
    glUniform2f(extent, quest_width, quest_height);
    glDrawArrays(GL_POINTS, 0, 1);
}

// The destination marks the grip near the right edge. Placement at
// 0x5b3e71 uses only its local forward axis, keeps the box scale and
// attaches the result to the destination's parent (usually the truck).
static void cargo_centre(float point[3], uint32_t dest, uint32_t box) {
    if (!dest) return;
    const float *dir = hle_ptr(dest+0x70);
    float length = sqrtf(dot3(dir,dir)), width = hypotf(dir[0],dir[2]);
    if (!(width > .0001f)) return;
    float right[3] = {dir[2]/width,0,-dir[0]/width};
    float forward[3] = {dir[0]/length,dir[1]/length,dir[2]/length}, up[3];
    cross3(up,forward,right);
    const float *centre = hle_ptr(box+0xc8), *scale = hle_ptr(box+0x90);
    float local[3];
    for (int i=0; i<3; ++i)
        local[i] = right[i]*centre[0]*scale[0] + up[i]*centre[1]*scale[1] +
                   forward[i]*centre[2]*scale[2];
    uint32_t parent = MEM32(dest+0x120);
    if (parent) {
        float m[16];
        frame_matrix(parent,m);
        for (int i=0; i<3; ++i)
            point[i] += m[i]*local[0] + m[4+i]*local[1] + m[8+i]*local[2];
    } else {
        for (int i=0; i<3; ++i) point[i] += local[i];
    }
}

// Game 1.2 registers the next available slot for the carried box at
// 0x5b3548. The record survives removal from the action list, so check
// membership before pointing at it. This also handles the dock workers'
// stack, whose destination is on the ground instead of in a truck.
static enum CargoHint cargo_hint(uint32_t game, uint32_t box, const float actor[16], const float camera[16]) {
    uint32_t slot = game + 0x2ea0;
    if (MEM32(slot+0x2c) != 2011) return CARGO_NONE;
    uint32_t first = MEM32(game+0x29f0), end = MEM32(game+0x29f4);
    if (!first) return CARGO_NONE;
    while (first < end && MEM32(first) != slot) first += 4;
    if (first >= end) return CARGO_NONE;

    // Match the action probe at 0x59456b and the cylinder test at
    // 0x55e264. Looking or leaning over the slot alone cannot place a box.
    float delta[3], point[3];
    for (int i=0; i<3; ++i) {
        float dest = MEMF(slot+4*i);
        delta[i] = dest - (actor[12+i] + .8f*actor[8+i]);
        point[i] = dest - camera[12+i];
    }
    enum CargoHint hint = CARGO_DOWN;
    // Centre only the arrow. The action cylinder still uses the grip.
    cargo_centre(point,MEM32(slot+0x18),box);
    point[1] += .75f;
    float x = dot3(point,camera), y = dot3(point,camera+4), z = dot3(point,camera+8);
    if (fabsf(delta[1]-.9f) < 1.5f && delta[0]*delta[0]+delta[2]*delta[2] <= MEMF(slot+0xc)) {
        hint = CARGO_PLACE;
        x = 0; y = -.32f; z = 2;
    } else if (fabsf(x) > .58f*z || z < .1f) {
        hint = x < 0 ? CARGO_LEFT : CARGO_RIGHT;
        x = copysignf(1.16f,x); y = -.32f; z = 2;
    }
    // Project the same point for both eyes. Keep the arrow above the
    // carried load when the player approaches the truck.
    y = fmaxf(y,-.28f*z);
    for (int i=0; i<2; ++i) {
        float p[16];
        eye_projection(p,tracked,&views[i],(const float[16]){0});
        float w = p[3]*x+p[7]*y+p[11]*z+p[15];
        if (!(w > .05f)) return CARGO_NONE;
        cargoRect[i][0] = (p[0]*x+p[4]*y+p[8]*z+p[12])/w;
        cargoRect[i][1] = (p[1]*x+p[5]*y+p[9]*z+p[13])/w;
        float size = hint == CARGO_PLACE ? .043f : .035f;
        cargoRect[i][2] = size*p[0];
        cargoRect[i][3] = size*p[5];
    }
    return hint;
}

// A multiview quad for menu focus, the frame counter, transitions, damage, scope and cargo.
// Sizes in clip space are half extents about the centre.
static void draw_panel(int kind, float rect[2][4], unsigned fps) {
    static GLuint program;
    static GLint box, style, digits, opacity, impact, projected, placement;
    static int initialized;
    if (!initialized) {
        initialized = 1;
        const char *vs =
            "#version 300 es\n#extension GL_OVR_multiview2 : require\n"
            "layout(num_views=2) in; uniform vec4 box[2]; out vec2 uv; flat out vec2 size;"
            "uniform bool projected;uniform mat4 placement[2];uniform int style;"
            "void main(){vec4 b=box[gl_ViewID_OVR];"
            "vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1)*2.-1.;"
            "vec4 local=style>=3?vec4(4.*p,2.,1.):vec4(p,0.,1.);"
            "gl_Position=projected?placement[gl_ViewID_OVR]*local:vec4(b.xy+b.zw*p,0.,1.);"
            "uv=vec2(p.x,-p.y)*.5+.5;size=b.zw;}";
        const char *fs =
            "#version 300 es\nprecision highp float;precision highp int;"
            "in vec2 uv;flat in vec2 size;uniform int style;uniform uint digits[7];"
            "uniform float opacity;uniform vec3 impact;out vec4 color;"
            "void main(){"
            " if(style==5){"
            "   vec2 d=2.*uv-1.;float r=length(d);"
            "   vec3 amber=vec3(1.,.66,.10);"
            "   if(digits[0]==0u){"
            "     if(digits[2]!=0u)d=vec2(d.y,d.x*(digits[2]==1u?-1.:1.));"
            "     float edge=max(abs(d.y+.65*abs(d.x)-.23)-.18,abs(d.x)-.72);"
            "     color=vec4(mix(amber,vec3(.05),smoothstep(-.04,.02,edge)),1.-smoothstep(.08,.14,edge));return;}"
            "   ivec2 p=ivec2(floor(d*6.+vec2(digits[1]==0u?2.:4.5,3.5)));"
            "   bool lit=false;"
            "   if(p.x>=0 && p.x<9 && p.y>=0 && p.y<7 && p.x%5<4)"
            "     lit=((digits[p.x/5] >> uint(27-4*p.y-p.x%5)) & 1u)!=0u;"
            "   vec3 ink=lit?vec3(1.,.95,.78):vec3(.04,.03,.02);"
            "   color=vec4(mix(ink,amber,smoothstep(.84,.9,r)),1.-smoothstep(.95,1.,r));return;}"
            " if(style==4){"
            // Tangents about the common optical axis, independent of
            // eye texture dimensions, IPD and the asymmetric lens centres.
            "   vec2 d=(uv-.5)*4.; float r=length(d);"
            "   if(r>.60){"
            "     vec2 q=vec2(d.x,d.y-.648);"
            "     ivec2 p=ivec2(floor(q/.006+vec2(6.,3.5)));"
            "     bool lit=false;"
            "     if(p.x>=0 && p.x<9 && p.y>=0 && p.y<7 && p.x%5<4)"
            "       lit=((digits[p.x/5] >> uint(27-4*p.y-p.x%5)) & 1u)!=0u;"
            "     float x=abs(q.x-.04);"
            "     bool arrow=x<.011 && abs(abs(q.y)+x-.020)<.003;"
            "     lit=lit || (arrow && (q.y<0.?digits[2]<8u:digits[2]>2u));"
            "     color=vec4(lit?vec3(1.,.95,.78):vec3(0.),1.);return;}"
            "   vec2 a=abs(d); float along=max(a.x,a.y), across=min(a.x,a.y);"
            "   float line=across-(along>.16?.004:.0011);"
            "   float tick=max(abs(mod(along+.025,.05)-.025)-.0013,across-.009);"
            "   if(along>.025 && along<.16)line=min(line,tick);"
            "   float ink=1.-smoothstep(-.0006,.0006,line);"
            "   float edge=.6*smoothstep(.47,.60,r)+.4*smoothstep(.58,.60,r);"
            "   float outline=.55*(1.-smoothstep(.0006,.002,line));"
            "   color=vec4(vec3(outline>edge?1.-ink:0.),max(edge,max(ink,outline)));return;}"
            " if(style==3){"
            "   vec2 d=(uv-.5)*vec2(4.,-4.);"
            "   float r=length(d);"
            "   float facing=dot(d,impact.xy)/max(r,.001);"
            "   bool ring=dot(impact.xy,impact.xy)<.5;"
            "   float edge=smoothstep(.25,.60,r)*(1.-.5*smoothstep(.65,1.,r));"
            "   float glow=edge*(ring?.32:.55*smoothstep(.25,.94,facing));"
            "   float width=ring?.012:.028*smoothstep(.78,1.,facing);"
            "   float arc=1.-smoothstep(.0,max(.002,width),abs(r-.36));"
            "   arc*=ring?.72:smoothstep(.78,.90,facing);"
            "   color=vec4(1.,.02+.12*arc,.01,impact.z*max(glow,arc));return;}"
            " if(style==2){color=vec4(0.,0.,0.,opacity);return;}"
            " if(style==0){"
            "   vec2 edge=min(uv,1.-uv)*size;"
            "   float d=min(edge.x,edge.y);"
            "   color=d<.001?vec4(.11,.04,.01,1.):vec4(1.,.63,.05,d<.0027?1.:.21);return;}"
            " ivec2 p=ivec2(floor(uv*vec2(38.,11.)))-2;"
            " bool lit=false;"
            " if(p.x>=0 && p.x<34 && p.y>=0 && p.y<7 && p.x%5<4)"
            "   lit=((digits[p.x/5] >> uint(27-4*p.y-p.x%5)) & 1u)!=0u;"
            " color=lit?vec4(1.,.95,.78,1.):vec4(.04,.03,.02,.82);}";
        program = quest_program(vs,fs,"overlay");
        if (!program) return;
        box = glGetUniformLocation(program,"box");
        style = glGetUniformLocation(program,"style");
        digits = glGetUniformLocation(program,"digits");
        opacity = glGetUniformLocation(program,"opacity");
        impact = glGetUniformLocation(program,"impact");
        projected = glGetUniformLocation(program,"projected");
        placement = glGetUniformLocation(program,"placement[0]");
    }
    if (!program) return;
    glUseProgram(program);
    if (rect) glUniform4fv(box,2,&rect[0][0]);
    int mounted = kind==1 && quest_dashboard();
    int project = mounted || kind==3 || kind==4;
    glUniform1i(projected,project);
    if (project) {
        float clip[2][16];
        if (mounted) dash_instrument(&dash,DASH_FPS,clip);
        else {
            // Damage is on a plane at 2 m. The scope mask shares the
            // optical image's centre but stays the same size at every zoom.
            const float projection[16] = {[10]=.5f};
            for (int i=0; i<2; ++i)
                scene_projection(clip[i],tracked,&views[i],projection,kind==4);
            if (kind==3) glUniform3fv(impact,1,damageScreen);
        }
        glUniformMatrix4fv(placement,2,GL_FALSE,&clip[0][0]);
    }
    glUniform1i(style,kind);
    if (kind==2) glUniform1f(opacity,door.opacity);
    if (kind==5) {
        // A B X Y, grips, triggers and stick clicks in TouchKey order.
        static const GLuint labels[TK_COUNT][2] = {
            {0x699f999},{0xe99e99e},{0x9966699},{0x9996222},
            {0x888888f,0x788b996},{0xe99ea99,0x788b996},
            {0x888888f,0xf222222},{0xe99ea99,0xf222222},
            {0x888888f,0xe11611e},{0xe99ea99,0xe11611e}
        };
        GLuint glyphs[3] = {0,0,0};
        if (cargoHint==CARGO_PLACE)
            memcpy(glyphs,labels[layouts[LAYOUT_FOOT].key[TK_Y]],sizeof labels[0]);
        else glyphs[2] = cargoHint-CARGO_DOWN;
        glUniform1uiv(digits,3,glyphs);
    }
    if (kind==1 || kind==4) {
        // 4 by 7 bitmap glyphs, one hexadecimal digit per row.
        static const GLuint numbers[] = {0x6999996,0x2622227,0x691248f,0xe11611e,0x1399f11,
                                         0xf88e11e,0x688e996,0xf112244,0x6996996,0x6997116};
        GLuint text[7] = {0,0,numbers[fps%10],0,0xf88e888,0xe99e888,0x788611e};
        if (fps>=10) text[1]=numbers[fps/10%10];
        if (fps>=100) text[0]=numbers[fps/100%10];
        if (kind==4) {
            text[0]=numbers[scopeFrame];
            text[1]=0x0096690; // small multiplication sign
            text[2]=scopeFrame;
        }
        glUniform1uiv(digits,7,text);
    }
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
}

static void draw_overlays(void) {
    static FrameRate rate;
    MenuFocus focus;
    enum TouchMode mode = fam_touch_mode();
    int menu = mode == TOUCH_MENU && fam_menu_focus(&focus);
    int playing = touch_playing(mode);
    unsigned fps = playing ? frame_rate(&rate,SDL_GetTicks()) : 0;
    if (!playing) rate = (FrameRate){0};
    XrPosef pointer;
    int sight = reticleGap > 0 && reticle_pose(&pointer);
    int hurt = damageScreen[2] > 0 && frameFade < 128 && !door.opacity && quest_first_person();
    int scope = scopeFrame && stereo && mode == TOUCH_FOOT && !frameFade;
    int cargo = cargoHint && stereo && mode == TOUCH_FOOT && !frameFade && !door.opacity && !scope;
    if (frameFade || door.opacity > 0 || scope) fps = 0;
    if (!sight && !menu && !fps && !door.opacity && !hurt && !scope && !cargo) return;

    GLint old, viewport[4], src, dst, equation;
    GLboolean mask[4];
    glGetIntegerv(GL_CURRENT_PROGRAM, &old);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetBooleanv(GL_COLOR_WRITEMASK, mask);
    glGetIntegerv(GL_BLEND_SRC_RGB,&src);
    glGetIntegerv(GL_BLEND_DST_RGB,&dst);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&equation);
    const GLenum caps[] = {GL_DEPTH_TEST, GL_CULL_FACE, GL_STENCIL_TEST, GL_SCISSOR_TEST};
    GLboolean enabled[4];
    for (int i=0; i<4; ++i) {
        enabled[i] = glIsEnabled(caps[i]);
        if (enabled[i]) glDisable(caps[i]);
    }
    glViewport(0,0,quest_width,quest_height);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    GLboolean blend = glIsEnabled(GL_BLEND);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    if (scope) draw_panel(4,NULL,0);
    if (hurt) draw_panel(3,NULL,0);
    if (sight && !scope) draw_reticle(pointer);
    if (cargo) draw_panel(5,cargoRect,0);
    if (menu) {
        float rect[2][4];
        menu_outline(rect[0],&focus);
        memcpy(rect[1],rect[0],sizeof rect[0]);
        draw_panel(0,rect,0);
    }
    if (fps) {
        float plane[2][16], rect[2][4];
        // Leave the centre clear for the plane and its damage bar.
        float offset = mode == TOUCH_GUNNER && MEM32(player_game()+0x58) ? -.68f : 0;
        if (stereo) hud_projection(plane,tracked,views);
        for (int i=0; i<2; ++i) {
            rect[i][0] = stereo ? plane[i][12] + offset*plane[i][0] : offset;
            rect[i][1] = stereo ? plane[i][13]+.9f*plane[i][5] : .93f;
            rect[i][2] = .092f;
            rect[i][3] = stereo ? .0266f : .0355f;
        }
        draw_panel(1,rect,fps);
    }
    if (door.opacity > 0) {
        float rect[2][4] = {{0,0,1,1},{0,0,1,1}};
        draw_panel(2,rect,0);
    }
    glBlendEquation(equation);
    glBlendFunc(src,dst);
    if (!blend) glDisable(GL_BLEND);
    glUseProgram(old);
    glColorMask(mask[0],mask[1],mask[2],mask[3]);
    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    for (int i=0; i<4; ++i) if (enabled[i]) glEnable(caps[i]);
}

// At the airport a 60 s fallback can launch the plane while Tommy is
// still on foot. Paulie then starts a chase with no plane to shoot at.
// Reserve 15 s after boarding. The normal 75 m proximity trigger
// runs in a separate script. Game 1.2 adds elapsed ms at 0x46d3eb.
extern void __real_recomp_game_00432D70(void);
void __wrap_recomp_game_00432D70(void) {
    uint32_t actor = g_ecx;
    if (MEM32(actor+0x8c) == 3 && MEM32(actor+0x94) > 45000) {
        uint32_t mission = MEM32(0x63788c);
        uint32_t level = mission ? MEM32(mission+0x68) : 0;
        uint32_t frame = MEM32(actor+0x68);
        uint32_t name = frame ? MEM32(frame+0x100) : 0;
        if (level && airport_mission(hle_ptr(level)) &&
            name && !strcmp(hle_ptr(name),"odstartovani letadla pri vyprseni limitu") &&
            fam_touch_mode() != TOUCH_GUNNER)
            MEM32(actor+0x94) = 45000;
    }
    __real_recomp_game_00432D70();
}

// The game ignores the shooter's own car. On the runway, the first two
// forward shots crack and then shatter the Airflow's 100 HP windscreen.
// Use the glass branch of the car hit handler (0x423858..0x4238b2) alone
// so the shot continues past the glass without applying a chassis impulse.
static void passenger_shot(uint32_t car, uint32_t direction) {
    uint32_t chassis = MEM32(car+0x68);
    if (!chassis || !MEM32(car+0x370)) return;
    float vehicle[16];
    frame_matrix(chassis,vehicle);
    // The shot vector includes the weapon's range.
    const float *ray = hle_ptr(direction);
    float range = sqrtf(dot3(ray,ray));
    if (!(dot3(ray,vehicle+8) > .7f*range)) return;
    uint32_t first = MEM32(car+0x288), end = MEM32(car+0x28c);
    if (!first || end <= first || (end-first)%0x34) return;
    for (uint32_t p=first; p<end; p+=0x34) {
        if (MEM16(p+0xc) != DEFORM_GLASS || (MEM8(p+0xe)&1)) continue;
        uint32_t pane = MEM32(p);
        if (!pane || !(MEM32(pane+0xac)&1)) continue;
        uint32_t name = MEM32(pane+0x100);
        if (!name || strcasecmp(hle_ptr(name),"g_car_7.Object07")) continue;
        MEMF(p+0x20) = fmaxf(0, MEMF(p+0x20) - 50.f);
        MEM8(p+0xe) |= 2;
        MEM32(car+0x168) |= 2;
        uint32_t saved = g_ecx;
        // 0x5624d1 uses a unit direction for the initial shard velocities.
        g_esp -= 12;
        for (int i=0; i<3; ++i) MEMF(g_esp+4*i) = ray[i]/range;
        g_ecx = car+0x70;
        hle_call_guest(0x4d6670, 2, (uint32_t[]){(p-first)/0x34, g_esp});
        g_esp += 12;
        g_ecx = saved;
        if (test) fprintf(stderr,"[glass] windscreen %.0f HP, flags %#x\n", MEMF(p+0x20), MEM8(p+0xe));
        return;
    }
}

static uint32_t pendingMuzzle;
extern void __real_recomp_game_005A84A0(void);
void __wrap_recomp_game_005A84A0(void) {
    uint32_t single=0, game=player_game(), shooter=MEM32(g_esp+4);
    int own = game && shooter && shooter==MEM32(game+0xe4);
    int trackedShot = own && quest_first_person();
    if (trackedShot) pendingMuzzle=MEM32(g_esp+40);
    if (trackedShot && fam_touch_mode() == TOUCH_GUNNER && MEM32(game+0x58))
        passenger_shot(MEM32(game+0x58), g_esp+20);
    if (test && own && (trackedShot || head_aim(active_character()) || fam_touch_mode() == TOUCH_GUNNER)) {
        if (MEM32(g_esp+44)==1) single=g_ecx;
        float *r=testRay;
        memcpy(r,hle_ptr(g_esp+8),sizeof testRay);
        memcpy(testTarget,hle_ptr(shooter+0x200),sizeof testTarget);
        testShot=1;
        fprintf(stderr,"[ray] %.3f %.3f %.3f | %.3f %.3f %.3f\n",r[0],r[1],r[2],r[3],r[4],r[5]);
    }
    __real_recomp_game_005A84A0();
    // Compare against the actual queued segment before the simulation
    // advances it. A shotgun has a separate, randomized record per pellet.
    if (single && MEM32(single+0x1dc)>MEM32(single+0x1d8)) {
        uint32_t shot=MEM32(single+0x1dc)-0x5c;
        const float *segment=hle_ptr(shot+0xc);
        fprintf(stderr,"[ray] queued %.3f m from muzzle, static hit %d\n",
                sqrtf(dot3(segment,segment)),MEM8(shot+0x50));
    }
}

// Invalidate world bounds (0x100, built at 0x1001cf90) as well as
// descendant transforms on both sides of the temporary root override.
// Otherwise small attachments are culled at the animated hand by the hip.
static void dirty_children(uint32_t root) {
    MEM32(root+0xac) &= ~0x100u;
    if (MEM32(root+0x110)==1 && !(MEM32(root+0x1d8)&0x40))
        MEM32(root+0x1d8) &= ~0x40000u;
    for (uint32_t n=MEM32(root+0x124); n; n=MEM32(n+0x12c)) {
        MEM32(n+0xac) &= ~0x20u;
        dirty_children(n);
    }
}

typedef struct {
    uint32_t root;
    float saved[16];
    float barrel;
} HeldModel;

static HeldModel place_model(uint32_t root, uint32_t end, const float pointer[16]) {
    HeldModel model = {.root=root};
    frame_matrix(root, model.saved);
    float moved[16];
    if (end) {
        float node[16];
        frame_matrix(end, node);
        model.barrel = held_pose(moved, pointer, model.saved, node);
        pointer = moved;
    }
    memcpy(hle_ptr(root+0x10), pointer, sizeof model.saved);
    dirty_children(root);
    return model;
}

static HeldModel place_item(uint32_t player, const float pointer[16]) {
    uint32_t root = MEM32(player+0x564), end = MEM32(player+0x210);
    if (!root || !end || !equipped(player) || !MEM8(player+0x1e5)) return (HeldModel){0};
    return place_model(root,end,pointer);
}

// The bank scripts remove the keys with frm_seton and add item 16 to
// inventory. They never link the keys to Tommy. Follow the actual switch
// from visible to hidden during this reach, so previously collected props
// stay gone. First aid cabinets have no detachable item.
static HeldModel place_pickup(uint32_t player) {
    static const char *const names[] = {
        "9klic2", "9klic", "9klic3", "xpenis5", "2crowbar",
        "2grenade", "2grenade2", "2grenade3", "2grenade4", "2grenade5",
        "2grenade6", "2grenade7", "2grenade8", "2grenade9"
    };
    static uint32_t owner, visible[SDL_arraysize(names)];
    if (owner != player) {
        memset(visible, 0, sizeof visible);
        owner = player;
    }
    if (!player) return (HeldModel){0};

    uint32_t grip = MEM32(player+0x56c);
    if (!grip) return (HeldModel){0};
    for (unsigned i=0; i<SDL_arraysize(names); ++i) {
        uint32_t prop = fam_find_frame(names[i]);
        if (!prop || prop == MEM32(player+0x564) || prop == MEM32(player+0x568) ||
            MEM32(prop+0x120) == grip) continue;
        if (MEM32(prop+0xac)&1) {
            visible[i] = prop;
            continue;
        }
        if (visible[i] != prop) continue;
        float pose[16], palm[16];
        frame_matrix(prop,pose);
        frame_matrix(grip,palm);
        const float *centre = hle_ptr(prop+0xc8);
        for (int j=0; j<3; ++j)
            pose[12+j] = palm[12+j] -
                (centre[0]*pose[j] + centre[1]*pose[4+j] + centre[2]*pose[8+j]);
        // Keep the ring in the hand and let the keys hang below it.
        if (!strncmp(names[i], "9klic", 5)) pose[13] -= .05f;
        MEM32(prop+0xac) |= 1;
        return place_model(prop,0,pose);
    }
    return (HeldModel){0};
}

// 0x58938b stores a separate box model, attached to the gun1 frame
// at 0x589404. Never resubmit it after control passes to the destination.
static uint32_t carried_box(uint32_t player) {
    uint32_t box = MEM32(player+0x6f8), hand = MEM32(player+0x56c);
    return box && hand && MEM32(box+0x120)==hand && (MEM32(box+0xac)&1) ? box : 0;
}

// The pivot is at the hand. Centre the load below eye level, relative
// to Tommy, preserving the animation and scale of the original grip.
static HeldModel place_box(uint32_t box, const float actor[16], float eyeHeight) {
    float pose[16];
    frame_matrix(box,pose);
    const float *centre = hle_ptr(box+0xc8);
    for (int i=0; i<3; ++i)
        pose[12+i] = .75f*actor[8+i] -
                     (centre[0]*pose[i] + centre[1]*pose[4+i] + centre[2]*pose[8+i]);
    // Like walking_view, undo the physical yaw absorbed by the player
    // tick. Rotate both the grip offset and its axes before translating.
    for (int i=0; i<16; i+=4) turn_player(pose+i,-bodyYaw);
    for (int i=0; i<3; ++i) pose[12+i] += actor[12+i];
    pose[13] += eyeHeight - .56f;
    return place_model(box,0,pose);
}

// The bednakl2/3 root pivots at gun1 and is pitched about 33 degrees.
// Use the Box02 visual's local bounds and its world matrix after place_box.
static int box_hands(uint32_t box, float left[16], float right[16]) {
    uint32_t mesh=MEM32(box+0x124);
    if (!mesh || MEM32(mesh+0x110)!=1 || !(MEM32(mesh+0xac)&0x40)) return 0;
    const float *lo=hle_ptr(mesh+0xb0), *hi=hle_ptr(mesh+0xbc);
    float world[16];
    frame_matrix(mesh,world);
    // Scale the corners with the crate, but keep both hands life-size.
    for (int i=0;i<3;++i) {
        const float *axis=world+4*i;
        float scale=sqrtf(dot3(axis,axis));
        if (!(scale>0 && hi[i]>lo[i])) return 0;
        for (int k=0;k<3;++k) left[4*i+k]=axis[k]/scale;
        left[4*i+3]=0;
    }
    memcpy(right,left,12*sizeof(float));
    // At 24% curl the thumbs meet the near face 51 mm ahead of the
    // palm sockets and the fingers wrap 18 mm inward along the sides.
    float height=.5f*(lo[1]+hi[1]);
    for (int k=0;k<3;++k) {
        float edge=world[12+k]+height*world[4+k]+lo[2]*world[8+k]-.051f*left[8+k];
        left[12+k]=edge+lo[0]*world[k]-.018f*left[k];
        right[12+k]=edge+hi[0]*world[k]+.018f*right[k];
    }
    left[15]=right[15]=1;
    return 1;
}

// Preserve animation only in the render pass. The game still owns the
// release event, inventory and the separate object in flight.
static void animate_throw(uint32_t player, uint32_t root, const float actor[16],float pose[16]) {
    static uint32_t lastRoot, lastTick;
    static uint16_t lastItem;
    static float weight;
    uint32_t action=MEM32(player+0x40c);
    uint16_t item=MEM16(player+0x4a0);
    unsigned clip=MEM32(player+0x70)&0x1ff;
    // Action 4 includes jumps and climbs. Only 0xa3 is a throw (0x583a5c).
    if (MEM32(player+0x1e8)!=ITEM_THROWABLE || (action==ACTION_THROW && clip!=0xa3) ||
        action==ACTION_SWING) {
        weight=0;
        return;
    }
    uint32_t now=MEM32(player_game()+0x2b0c), elapsed=now-lastTick;
    if (root!=lastRoot || item!=lastItem || elapsed>120) weight=0;
    lastRoot=root;
    lastItem=item;
    lastTick=now;
    int active=MEM8(player+0x21c) || action==ACTION_THROW;
    weight=active ? fminf(1.f,weight+elapsed/80.f) : fmaxf(0.f,weight-elapsed/130.f);
    if (weight>0) {
        float native[16];
        frame_matrix(root,native);
        throw_arc(pose,actor,native,weight);
    }
}

static void restore_item(HeldModel model) {
    if (model.root) {
        memcpy(hle_ptr(model.root+0x10), model.saved, sizeof model.saved);
        dirty_children(model.root);
    }
}

// The effect manager (0x5a5f07) emits the flash and smoke after the
// player tick has restored the animated weapon. Resolve the tracked pose
// again here because the vehicle may have moved since the shot.
static HeldModel place_emitter(uint32_t muzzle) {
    if (!quest_first_person()) return (HeldModel){0};
    uint32_t game = player_game(), player = MEM32(game+0xe4), cam = MEM32(game+0x50);
    XrPosef pose;
    if (!cam || MEM32(player+0x210)!=muzzle || !right_pose(&pose)) return (HeldModel){0};
    float base[16], actor[16], pointer[16];
    frame_matrix(cam,base);
    if (!player_pov(cam,base,actor,0)) return (HeldModel){0};
    tracked_camera(pointer,base,view_origin(),pose);
    return place_item(player,pointer);
}

extern void __real_recomp_game_0044A0D0(void);
void __wrap_recomp_game_0044A0D0(void) {
    HeldModel item = pendingMuzzle ? place_emitter(pendingMuzzle) : (HeldModel){0};
    pendingMuzzle = 0;
    __real_recomp_game_0044A0D0();
    restore_item(item);
}

// A temporary render submission. Never change the game's parent/child
// links or expose the override during simulation and scripted cameras.
static uint32_t heldVisual, bodyVisual;
static const BodyPose *drawingPose;
static CostumeDraw outfit;

CostumeDraw *quest_costume(const BodyCut *source,const uint8_t *vertices,unsigned count,unsigned stride) {
    if (drawingPose) {
        const BodyPose *pose=drawingPose;
        drawingPose=NULL; // make one decision for all materials in this draw
        if (vertices) costume_prepare(&outfit,source,pose,bodyMotion.fingers,vertices,count,stride);
    }
    return outfit.model ? &outfit : NULL;
}

uint32_t quest_held_model(void) { return heldVisual; }
uint32_t quest_body_visual(void) { return bodyVisual; }

int quest_body_cut(BodyCut *cut,uint32_t vb,unsigned base,unsigned count) {
    if (!bodyVisual || !trackingCamera || !body_cut(cut,bodyVisual,vb,base,count)) return 0;
    const float *hips=hle_ptr(bodyVisual+0x10);
    float d[3];
    for (int i=0;i<3;++i) d[i]=trackingCamera[12+i]-hips[12+i];
    cut->eyeY=dot3(d,hips+4);
    cut->eyeZ=dot3(d,hips+8);
    return 1;
}

static uint32_t hide_weapon(uint32_t root) {
    if (!root || !(MEM32(root+0xac)&1)) return 0;
    MEM32(root+0xac) &= ~1u;
    return root;
}

static void render_gameplay(uint32_t reaching) {
    HeldModel prop = place_pickup(reaching);
    // equipped() is false while controls are locked, even with a gun
    // still attached. The weapon can have models in both hands (0x57ef58).
    uint32_t right = 0, left = 0;
    uint32_t kind = reaching ? MEM32(reaching+0x1e8) : 0;
    if (kind && kind <= ITEM_BAT) {
        right = hide_weapon(MEM32(reaching+0x564));
        left = hide_weapon(MEM32(reaching+0x568));
    }
    if (prop.root) heldVisual = prop.root;
    __real_recomp_ls3df_10062030();
    if (prop.root) {
        heldVisual = 0;
        MEM32(prop.root+0xac) &= ~1u;
        restore_item(prop);
    }
    if (right) MEM32(right+0xac) |= 1;
    if (left) MEM32(left+0xac) |= 1;
}

// LS3D 1.2 detaches a shadow when its parent is off (0x10052af1).
// On foot, skip the actor subtree in the visibility pass (0x10041e23)
// instead. The VR skin and item are still submitted separately.
static void render_hidden_actor(uint32_t model) {
    const uint32_t on = 1, skip = 0x08000000u;
    uint32_t flags = MEM32(model+0xac);
    int walking = fam_touch_mode() == TOUCH_FOOT;
    uint32_t mask = walking ? skip : on;
    MEM32(model+0xac) = walking ? flags | skip : flags & ~on;
    render_gameplay(0); // End any previous pickup reach.
    MEM32(model+0xac) = (MEM32(model+0xac) & ~mask) | (flags & mask);
}

// The chase camera fades the entire actor, including attached items.
// Override the submitted visuals' instance alpha during rendering,
// preserving material opacity and normal scene depth.
typedef struct {
    uint32_t node[16], alpha[16];
    unsigned count;
} ItemFade;

static void visual_alpha(uint32_t visual, uint32_t alpha) {
    // I3D_visual::SetAlpha also invalidates cached per-LOD vertex colours.
    const uint32_t args[] = {visual,alpha};
    hle_call_guest(0x10037dd0,2,args);
}

static void keep_visual_visible(ItemFade *saved, uint32_t node) {
    if (MEM32(node+0x110)==1 && MEM32(node+0x1e0) &&
        MEM32(node+0x214)!=0x3f800000 && saved->count<SDL_arraysize(saved->node)) {
        unsigned i=saved->count++;
        saved->node[i]=node;
        saved->alpha[i]=MEM32(node+0x214);
        visual_alpha(node,0x3f800000);
    }
}

static void keep_item_visible(ItemFade *saved, uint32_t node) {
    keep_visual_visible(saved,node);
    for (uint32_t n=MEM32(node+0x124); n; n=MEM32(n+0x12c))
        keep_item_visible(saved,n);
}

// Both on-foot views use the same analog speed. In third person the
// game's camera and player tick determine the heading.
static void analog_velocity(uint32_t player) {
    if (fam_analog_walk() && MEM32(player+0x40c) == 2 && fam_touch_mode() == TOUCH_FOOT &&
        (touch.walk_x || touch.walk_y)) {
        float velocity[3], direction[3];
        memcpy(direction, hle_ptr(player+0x30), sizeof direction);
        memcpy(velocity, hle_ptr(player+0x420), sizeof velocity);
        walk_velocity(velocity, direction, touch.walk_x, touch.walk_y);
        memcpy(hle_ptr(player+0x420), velocity, sizeof velocity);
    }
}

static void keep_weapon_ready(uint32_t player) {
    uint32_t action = MEM32(player + 0x40c);
    if (action != 1 && action != 2 && action != 9) return;
    // At 0x573ba8 a second idle timer starts poses 2..4. The first
    // trigger would then just cancel the pose at 0x584d6d. Return
    // through the game's normal animation path before the player fires.
    int32_t idle = (int32_t)MEM32(player + 0x590);
    if (idle >= 0 && idle < 1000) MEM32(player + 0x590) = 1000;
    if (MEM8(player + 0x580)) hle_call_guest(0x57e980, 0, NULL);
    // Keep the native ready pose. Without this 0x58361e consumes a
    // short trigger click to raise the arms, then lowers them after 3s.
    if (!MEM8(player + 0x1e5)) {
        const uint32_t on = 1;
        hle_call_guest(0x57f830, 1, &on);
    }
    MEM32(player + 0xad4) = 3000;
}

// 0x57f550 schedules a handoff after the holster animation. Complete it
// through the same callback as 0x56dae9 once the game has selected the
// item and processed any drops. Leave firing and reload timers alone.
static void finish_weapon_change(uint32_t player) {
    if (!MEM8(player + 0x230) || MEM32(player + 0x1f0) != 0x6368e8) return;
    uint32_t saved = g_ecx;
    g_ecx = player;
    hle_call_guest(0x57ec20, 0, NULL);
    swing = (Swing){0};
    if (equipped(player)) keep_weapon_ready(player);
    g_ecx = saved;
    if (test) fprintf(stderr, "[fps] switched weapon %u class %u ready %d\n",
                      MEM16(player + 0x4a0), MEM32(player + 0x1e8), MEM8(player + 0x1e5));
}

// The impact spray (0x576ae1, 0x576ead) and later drops (0x5736df)
// all keep the wounded human in ESI. Other actors share the emitter.
extern void __real_recomp_game_00412140(void);
void __wrap_recomp_game_00412140(void) {
    uint32_t game = player_game();
    if (game && g_ecx == game + 0x2d90 && g_esi == MEM32(game + 0xe4) &&
        quest_first_person()) {
        if (test) fprintf(stderr, "[hit] skipped player spray\n");
        g_esp += 0x18; // ret 0x14
        return;
    }
    __real_recomp_game_00412140();
}

static void place_sample(HandSample *sample,const float base[16],XrPosef origin,int kind) {
    if (sample->placed) return;
    float palm[16];
    tracked_camera(palm,base,origin,sample->pose);
    if (!fit_melee(kind,sample->world,palm)) memcpy(sample->world,palm,sizeof palm);
    memcpy(sample->origin,base+12,sizeof sample->origin);
    sample->placed=1;
}

// Game 1.2 can run the same melee test on several ticks. Once a marker
// has missed, only new travel beyond that sample can produce a hit.
static int first_sample(int marker) {
    int tested=meleeTrace.checked[marker];
    return tested ? tested-1 : 0;
}

// The two hand probes follow the striking fist, above and below centre.
// Preserve the bend of a hook, then extend the last segment to the knuckles.
static void trace_fist(const Strike *strike) {
    int brass=strike_kind(&swing)==ITEM_KNUCKLES;
    for (int side=0;side<2;++side) {
        int first=first_sample(side);
        float points[SWEEP_POSES][3];
        for (int i=first;i<strike->count;++i) {
            const float *m=strike->poses[i].world;
            if (brass) {
                // Index and ring finger ridges in 2boxer.4ds. Follow
                // wrist roll and use the same scale as the visible brass.
                float y=side ? -.026f : .0285f, z=side ? .0556f : .0693f;
                for (int j=0;j<3;++j) points[i][j]=m[12+j]+y*m[4+j]+z*m[8+j];
            } else {
                memcpy(points[i],m+12,sizeof points[i]);
                points[i][1]+=side ? -.032f : .032f;
            }
        }
        MeleePath *path=&meleeTrace.path[side];
        melee_path(path,points+first,strike->count-first);
        if (brass) continue;
        float *end=path->point[path->count-1], *start=path->point[path->count-2];
        float d[3];
        for (int i=0;i<3;++i) d[i]=end[i]-start[i];
        float length=sqrtf(dot3(d,d));
        if (length>.001f)
            for (int i=0;i<3;++i) end[i]+=.065f*d[i]/length;
        // Resume at the knuckles, including the previous probe's reach.
        if (first) memcpy(path->point[0],meleeTrace.checkedEnd[side],sizeof path->point[0]);
    }
    meleeTrace.count=2;
}

static void weapon_path(MeleePath *path,const Strike *strike,int first,const float offset[3]) {
    float points[SWEEP_POSES][3];
    for (int i=first;i<strike->count;++i) {
        const float *m=strike->poses[i].world;
        for (int j=0;j<3;++j)
            points[i][j]=m[12+j]+m[j]*offset[0]+m[4+j]*offset[1]+m[8+j]*offset[2];
    }
    melee_path(path,points+first,strike->count-first);
}

// 0x57f3fd packs the available hit1..hit4 nodes in order. Work in
// model-root coordinates so nested markers, e.g. on the broken bottle,
// move with the item exactly as in place_model().
static void trace_weapon(uint32_t player,const Strike *strike) {
    uint32_t root=MEM32(player+0x564), count=MEM32(player+0x59c);
    if (!root || !count || count>MAX_MARKERS) return;
    float model[16];
    frame_matrix(root,model);
    for (unsigned k=0;k<count;++k) {
        uint32_t node=MEM32(player+0x5a0+4*k);
        if (!node) return;
        float marker[16],d[3],*offset=meleeTrace.offset[k];
        frame_matrix(node,marker);
        for (int j=0;j<3;++j) d[j]=marker[12+j]-model[12+j];
        for (int j=0;j<3;++j) {
            const float *axis=model+4*j;
            float scale=dot3(axis,axis);
            if (!(scale>.0001f)) return;
            offset[j]=dot3(d,axis)/scale;
        }
        if (!(dot3(offset,offset)<4.f)) return;
        weapon_path(&meleeTrace.path[k],strike,first_sample(k),offset);
    }
    meleeTrace.root=root;
    meleeTrace.count=count;
}

// Place pre-trigger samples while their world transform is still current.
// A repeated player tick without new controller travel cannot hit again.
static int trace_melee(uint32_t player,const float base[16],XrPosef origin) {
    if (!swing.direct || player!=swing.owner || MEM32(player+0x1e8)!=swing.kind ||
        MEM16(player+0x4a0)!=swing.item) return 0;
    for (int i=0;i<2;++i)
        if (swing.hand[i].sampled) place_sample(&swing.hand[i].last,base,origin,i ? swing.kind : ITEM_FISTS);
    Strike *strike=&swing.strike;
    if (!strike->speed || strike->count<2 || strike->hit ||
        (meleeTrace.player==player && meleeTrace.samples==strike->count)) return 0;
    int kind=strike_kind(&swing);
    for (int i=0;i<strike->count;++i) place_sample(&strike->poses[i],base,origin,kind);
    meleeTrace.count=0;
    if (punch_item(kind)) trace_fist(strike);
    else if (swing_item(kind)) trace_weapon(player,strike);
    if (!meleeTrace.count) {
        // Missing or invalid hit nodes cannot describe this stroke.
        // Don't cast its saved arc once the weapon becomes available.
        discard_strike(&swing);
        return 0;
    }
    meleeTrace.player=player;
    meleeTrace.samples=strike->count;
    return 1;
}

static uint16_t contact_item(void) {
    return !swing.strike.side && swing.kind!=ITEM_FISTS ? 0 : swing.item;
}

// Enter just the contact loop at the end of C_human::AI. It sets the
// collision exclusions, checks target geometry and runs the normal
// damage, impact and mission callbacks without a second AI update.
static void melee_contact(uint32_t player) {
    unsigned count=MEM32(player+0x59c);
    uint32_t nodes[2];
    int offhand=!swing.strike.side && swing.kind!=ITEM_FISTS;
    if (offhand) {
        // 0x57f4c1 normally installs these hand nodes only when unarmed.
        // A gun has no melee markers, a bat has markers out at the tip.
        // Borrow the fist nodes and unarmed damage ID for this call only.
        uint32_t left=MEM32(player+0x570), right=MEM32(player+0x56c);
        if (!left && !right) return;
        memcpy(nodes,hle_ptr(player+0x5a0),sizeof nodes);
        MEM32(player+0x59c)=left && right ? 2 : 1;
        MEM32(player+0x5a0)=left ? left : right;
        MEM32(player+0x5a4)=right;
        MEM16(player+0x4a0)=contact_item();
    } else {
        if (!count || count>meleeTrace.count) return;
        for (unsigned i=0;i<count;++i)
            if (!MEM32(player+0x5a0+4*i)) return;
    }

    // 0x5715e4 pops four saved registers, skips 0x98 bytes and returns
    // with one argument (0xb0 bytes total). hle_call_guest supplies the
    // other four bytes and restores registers. Only ESI is live on entry.
    const uint32_t scratch[0xac/4]={0};
    uint32_t saved=g_esi, combo=MEM32(player+0x228);
    uint8_t window=MEM8(player+0x5e0);
    float markers[MAX_MARKERS][3];
    memcpy(markers,hle_ptr(player+0x5b0),sizeof markers);
    g_esi=player;
    // A backswing can still hit. Give it the correct damage tier, but
    // only commit that attack if the game's contact window closes.
    uint32_t now=MEM32(player_game()+0x2b0c);
    unsigned attack=swing.strike.windup ? next_combo(now) : swing.combo;
    MEM32(player+0x228)=attack==4 ? UINT32_MAX : attack-1;
    MEM8(player+0x5e0)=1;
    hle_call_guest(0x570c6d,SDL_arraysize(scratch),scratch);
    int damaged=swing.strike.hit;
    // The engine closes the window after contact, including a blocked
    // blow or a hit on scenery. Never let the follow-through hit twice.
    if (!MEM8(player+0x5e0)) swing.strike.hit=1;
    if (swing.strike.hit) {
        swing.strike.finished=1;
        if (swing.strike.windup) {
            swing.combo=attack;
            swing.lastAttack=now;
        }
    }
    meleeTrace.target=0;
    MEM8(player+0x5e0)=window;
    MEM32(player+0x228)=combo;
    memcpy(hle_ptr(player+0x5b0),markers,sizeof markers);
    if (offhand) {
        MEM16(player+0x4a0)=swing.item;
        MEM32(player+0x59c)=count;
        memcpy(hle_ptr(player+0x5a0),nodes,sizeof nodes);
    }
    g_esi=saved;
    if (damaged && state==XR_SESSION_STATE_FOCUSED) update_haptics(1);
}

// Game 1.2 casts one ray per marker at 0x570d2c, then reuses the same
// origin and displacement for detailed character contact at 0x570eab.
// Restrict the override to those stack arguments and the current item.
static const MeleePath *melee_probe(void) {
    uint32_t player=g_esi;
    if (!swing.direct || !swing.strike.speed || !player || player!=meleeTrace.player || player!=swing.owner ||
        g_ecx!=0x647f48 || A32(1)!=g_esp+0x38 || thirdPerson) return NULL;
    uint32_t offset=A32(0)-(player+0x5b0);
    if (offset%12 || offset/12>=meleeTrace.count || player!=active_character() ||
        MEM32(player+0x1e8)!=swing.kind || MEM16(player+0x4a0)!=contact_item()) return NULL;
    if (swing_item(strike_kind(&swing)) && (MEM32(player+0x564)!=meleeTrace.root ||
        MEM32(player+0x59c)!=meleeTrace.count)) return NULL;
    return &meleeTrace.path[offset/12];
}

// The nested call gets its own stack, so it bypasses melee_probe.
// Reuse the caller's hit and normal buffers. Only a confirmed contact
// is returned to G_Human, which performs the detailed intersection.
static uint32_t cast_melee_segment(const float a[3],const float b[3]) {
    float *from=APTR(0), *delta=APTR(1);
    for (int j=0;j<3;++j) {
        from[j]=a[j];
        delta[j]=b[j]-a[j];
    }
    if (dot3(delta,delta)<1.e-8f) return 0;
    uint32_t args[]={A32(0),A32(1),A32(2),A32(3),A32(4),A32(5)};
    return hle_call_guest(0x5d5920,6,args);
}

// A marker can already be behind a wall before its first outward step.
// 0x570d42 distinguishes scenery from actors (bit 0x40). Leave vehicles
// and other actors to the actual sweep, never deal damage on this check.
static int melee_wall(const float a[3],const float b[3]) {
    uint32_t hit=cast_melee_segment(a,b);
    if (!hit || (MEM8(hit)&0x40)) return 0;
    swing.strike.obstructed=1;
    return 1;
}

extern void __real_recomp_game_005D5920(void);
void __wrap_recomp_game_005D5920(void) {
    const MeleePath *path=melee_probe();
    if (!path) {
        __real_recomp_game_005D5920();
        return;
    }
    int marker=path-meleeTrace.path;
    meleeTrace.target=0;
    // A scenery hit closes the window at 0x5712ad but the game still
    // iterates the remaining markers. A bat must stop at the obstruction.
    if (!MEM8(swing.owner+0x5e0) || swing.strike.hit ||
        meleeTrace.checked[marker]>=meleeTrace.samples) RET(0,6);
    int start=first_sample(marker);
    const HandSample *first=&swing.strike.poses[start];
    meleeTrace.checked[marker]=meleeTrace.samples;
    memcpy(meleeTrace.checkedEnd[marker],path->point[path->count-1],sizeof path->point[0]);
    const float *grip=first->world+12;
    // The metal ridges already start ahead of the fist on sample zero.
    if (melee_wall(first->origin,grip) ||
        ((start || strike_kind(&swing)!=ITEM_FISTS) && melee_wall(grip,path->point[0]))) RET(0,6);
    // 2bbat1.4ds leaves 21-25 cm between adjacent markers. On a miss
    // sweep two more points in that gap, using the same poses and walls.
    // The three-node crowbar belongs to the same class but has a bent end.
    int fill=marker && swing.baseballBat && swing.strike.side && meleeTrace.count==4;
    MeleePath extra;
    for (int lane=0;lane<=(fill ? 2 : 0);++lane) {
        if (lane) {
            const float *a=meleeTrace.offset[marker], *b=meleeTrace.offset[marker-1];
            float offset[3];
            for (int j=0;j<3;++j) offset[j]=a[j]+(b[j]-a[j])*(lane/3.f);
            weapon_path(&extra,&swing.strike,start,offset);
            path=&extra;
            if (melee_wall(grip,path->point[0])) break;
        }
        for (int i=1;i<path->count;++i) {
            uint32_t hit=cast_melee_segment(path->point[i-1],path->point[i]);
            if (hit) {
                // Only this candidate can receive the swing bonus, and only
                // if the game's detailed character test at 0x570eab succeeds.
                if (MEM8(hit)&0x40) meleeTrace.target=MEM32(hit+0x44);
                RET(hit,6);
            }
        }
    }
    RET(0,6);
}

// G_Player passes hits to G_Human at 0x59425a. After damage and impact
// updates, 0x57729e skips the reaction only if the victim survived.
// Borrow the mission flag for this call so a flinch can't lock controls.
extern void __real_recomp_game_005762A0(void);
void __wrap_recomp_game_005762A0(void) {
    uint32_t player = g_ecx;
    // The melee call at 0x5714ca uses hit type 1 and passes the attacker
    // as argument 6. Pulse once, only if the victim actually took damage.
    Strike *strike=&swing.strike;
    if (strike->speed && !strike->hit && player && A32(0)==1 && A32(5) && A32(5)!=player &&
        A32(5)==swing.owner && A32(5)==active_character() &&
        MEM32(A32(5)+0x1e8)==swing.kind && MEM16(A32(5)+0x4a0)==contact_item()) {
        // 0x571383 applies the attacker's strength. At 0x57139e Mafia
        // doubles charged hits (combo index -1) before testing takedowns.
        // Scale only ordinary hits, before armour and victim reactions.
        float power=1;
        if (meleeTrace.target==player && !thirdPerson && MEM8(swing.owner+0x5e0) &&
            MEM32(swing.owner+0x228)!=UINT32_MAX) {
            power=strike_power(strike_kind(&swing),strike->speed);
            MEMF(g_esp+0x14)*=power; // argument 4, passed by value
        }
        meleeTrace.target=0;
        float before=MEMF(player+0x644);
        __real_recomp_game_005762A0();
        if (MEMF(player+0x644)<before) {
            float strength=fminf(1.f,.26f+.13f*strike->speed);
            hitPulse[strike->side]=(QuestPulse){strength,SDL_GetTicks()+55};
            strike->hit=1;
            if (test) fprintf(stderr,"[touch] contact %s %.2f speed %.2f power %.2f loss %.2f\n",
                              strike->side ? "right" : "left",strength,strike->speed,power,
                              before-MEMF(player+0x644));
        }
        return;
    }
    if (!quest_first_person() || player != MEM32(player_game() + 0xe4) ||
        !MEM8(player + 0x5d)) {
        __real_recomp_game_005762A0();
        return;
    }
    float health = MEMF(player + 0x644), dx = 0, dz = 0;
    uint32_t source = MEM32(g_esp + 0x18);
    if (source && source != player) {
        dx = MEMF(source + 0x24) - MEMF(player + 0x24);
        dz = MEMF(source + 0x2c) - MEMF(player + 0x2c);
    }
    uint8_t skipReaction = MEM8(player + 0x720);
    int flinch = !skipReaction && !MEM8(player + 0xada) && !MEM32(player + 0x9c);
    if (flinch) MEM8(player + 0x720) = 1;
    __real_recomp_game_005762A0();
    if (flinch) MEM8(player + 0x720) = 0;
    float loss = health - MEMF(player + 0x644);
    if (!MEM8(player + 0x5d)) damage.peak = 0;
    else if (loss > 0) damage_cue(loss,dx,dz);
    if (test) fprintf(stderr,"[hit] health %.2f -> %.2f, source %x, bearing %.2f %.2f, peak %.2f\n",
                      health,health-loss,source,dx,dz,damage.peak);
}

// Game 1.2 starts the jump/roll effect at 0x586370 and the fall effect
// at 0x57c803. Both callers keep the player in ESI. Skip just these
// starts for jumps, leaving concurrent recoil, damage and ordinary falls.
extern void __real_recomp_game_00444D20(void);
void __wrap_recomp_game_00444D20(void) {
    uint32_t game = player_game();
    if (g_ecx == 0x647b28 && game && g_esi && g_esi == MEM32(game + 0xe4)) {
        uint32_t effect = MEM32(g_esp + 4);
        unsigned next = MEM32(g_esi + 0x74) & 0x1ff;
        if ((effect == MEM32(0x647408) && (next == 0x5f || next == 0x61)) ||
            (effect == MEM32(0x647400) && MEM8(g_esi + 0x41c))) {
            if (test) fprintf(stderr, "[jump] muted effect %u\n", effect);
            g_eax = 1;
            g_esp += 8; // ret 4
            return;
        }
    }
    __real_recomp_game_00444D20();
}

// 0x40e890 returns elapsed time and total track length in milliseconds.
// At 0x586f38 the low ledge scales a 0.6 m track, the high one a 1 m track.
static void log_climb(uint32_t player, unsigned pose) {
    uint32_t saved = g_ecx;
    g_esp -= 8;
    g_ecx = player + 0xbc;
    hle_call_guest(0x40e890, 2, (uint32_t[]){g_esp, g_esp + 4});
    uint32_t duration = MEM32(g_esp + 4);
    g_esp += 8;
    g_ecx = saved;
    float height = MEMF(player + 0x8c) * (pose == 0x68 ? .6f : 1.f);
    fprintf(stderr, "[climb] pose %#x height %.3f duration %u\n", pose, height, duration);
}

// The game advances the motion track at 0x572f0e and ticks the model
// separately at 0x5732f7. Give both the same extra time, leaving the
// player tick (physics, weapon timers and input) at normal speed.
extern void __real_recomp_game_0040F1B0(void);
void __wrap_recomp_game_0040F1B0(void) {
    uint32_t player = climb.player;
    if (player && g_ecx == player + 0xbc) {
        if (thirdPerson || player != active_character() || !player_in_control(player) ||
            MEM32(player + 0x68) != climb.model || MEM32(player + 0x40c) != 4 ||
            (MEM32(player + 0x70) & 0x1ff) != climb.pose) {
            climb = (ClimbMotion){0};
        } else {
            // Add half the elapsed time, carrying odd milliseconds across ticks.
            uint32_t dt = MEM32(g_esp + 4);
            uint32_t before = climb.ticks / 2;
            climb.ticks += dt;
            uint32_t extra = climb.ticks / 2 - before;
            MEM32(g_esp + 4) = dt + extra;
            if (extra)
                hle_call_guest(MEM32(MEM32(climb.model) + 0x14), 2, (uint32_t[]){climb.model, extra});
        }
    }
    __real_recomp_game_0040F1B0();
}

// 0x586190 chooses between rolls, jumps and climbs by the last animation.
// In first person use the run branch for every direction of travel. It
// still checks the ledge first and handles vertical speed and collisions.
extern void __real_recomp_game_00586190(void);
void __wrap_recomp_game_00586190(void) {
    uint32_t player = g_ecx;
    if (!quest_first_person() || fam_touch_mode() != TOUCH_FOOT ||
        player != MEM32(player_game() + 0xe4) || !player_in_control(player)) {
        __real_recomp_game_00586190();
        return;
    }
    uint32_t animation = MEM32(player + 0x70);
    unsigned pose = animation & 0x1ff;
    // Idle, forward/backward, strafe and diagonal locomotion (0x57d310..0x57dcf3).
    if (!((pose >= 1 && pose <= 9) || (pose >= 0xb && pose <= 0x14))) {
        __real_recomp_game_00586190();
        return;
    }
    if (MEM8(player + 0x1e4)) {
        g_esp += 4; // No jump or sideways roll while crouched.
        return;
    }
    MEM32(player + 0x70) = 5;
    __real_recomp_game_00586190();
    if (MEM32(player + 0x70) == 5) MEM32(player + 0x70) = animation;
    unsigned action = MEM32(player + 0x40c), result = MEM32(player + 0x70) & 0x1ff;
    if (action == 11 && result == 0x61) {
        // Use the native run speed (0x57d3b4) and the same horizontal
        // axes as walking. Never rotate the player to steer a jump.
        float velocity[3] = {MEMF(0x6234b0) * MEMF(player + 0x65c), 0, 0};
        walk_velocity(velocity, hle_ptr(player + 0x30), touch.jump_x, touch.jump_y);
        MEMF(player + 0x420) = velocity[0];
        MEMF(player + 0x428) = velocity[2];
        if (test) fprintf(stderr, "[launch] pose %#x stick %.3f %.3f speed %.3f %.3f\n",
                          pose, touch.jump_x, touch.jump_y, velocity[0], velocity[2]);
    } else if (action == 4 && (result == 0x68 || result == 0x69)) {
        climb = (ClimbMotion){.player=player, .model=MEM32(player + 0x68), .pose=result};
        if (test) log_climb(player, result);
    }
}

// The game selects a target along the scene camera ray at 0x590be1.
// Never feed this temporary pose back into the next camera update.
extern void __real_recomp_game_005937B0(void);
static void aimed_player_tick(uint32_t player, uint32_t cam, const float original[16],
                              const float aim[16], int pointing) {
    uint8_t freeAngle = MEM8(player+0x1ed);
    if (pointing) MEM8(player+0x1ed) = 1; // allow aim outside the body's forward half at 0x5851cd
    memcpy(hle_ptr(cam + 0x10), aim, 16*sizeof(float));
    __real_recomp_game_005937B0();
    if (pointing) MEM8(player+0x1ed) = freeAngle;
    // A script or view change during the tick can replace the matrix.
    if (!memcmp(hle_ptr(cam + 0x10), aim, 16*sizeof(float)))
        memcpy(hle_ptr(cam + 0x10), original, 16*sizeof(float));
}

void __wrap_recomp_game_005937B0(void) {
    uint32_t game = player_game(), player = g_ecx;
    uint32_t cam = game ? MEM32(game + 0x50) : 0;
    float original[16], base[16], actor[16], aim[16];
    if (!player || player != active_character() || !player_in_control(player)) {
        // A script may take over between input sampling and this tick.
        if (game && player == MEM32(game + 0xe4)) pendingTurn = 0;
        __real_recomp_game_005937B0();
        return;
    }
    int gunner = fam_touch_mode() == TOUCH_GUNNER;
    if (test && testWound && !gunner) {
        // Exercise the actual player hit callback, including health, blood
        // and HUD updates, in the isolated debug profile.
        testWound = 0;
        uint32_t hit = MEM32(MEM32(player) + 0x7c);
        uint32_t args[] = {0,player+0x30,player+0x24,player+0x30,0x41400000,0,0,0};
        fprintf(stderr,"[hit] testing %x, health %.2f\n",hit,MEMF(player+0x644));
        hle_call_guest(hit,8,args);
        fprintf(stderr,"[hit] remaining %.2f, HUD %u, splats %u, action %u\n",
                MEMF(player+0x644),MEM32(0x6bf980+0x4210),MEM32(0x6bf980+0x4454),MEM32(player+0x40c));
    }
    // Both walking views turn Tommy with the stick. In third person
    // keep the last physical yaw so head motion remains free for aiming.
    int exterior = thirdPerson && !fixed_first_person();
    float yaw = bodyYaw;
    if (gunner) yaw = 0;
    else if (!exterior) yaw = head_yaw(tracking_origin(), tracked, bodyYaw);
    float direction[3];
    memcpy(direction, hle_ptr(player + 0x30), sizeof direction);
    if (!gunner && (yaw != bodyYaw || pendingTurn)) {
        turn_player(direction, yaw - bodyYaw + pendingTurn*.017453293f);
        memcpy(hle_ptr(player + 0x30), direction, sizeof direction);
        // The walking camera blends the previous orbit into the new one
        // at 0x5f28a5. Skip that blend for one snap (cleared at 0x5f15fa).
        if (exterior && display.snap_degrees) MEM8(game + 0xb0) = 1;
        if (test && pendingTurn) fprintf(stderr,"[%s] %.2f degrees heading %.3f %.3f\n",
                                         display.snap_degrees ? "snap" : "smooth",
                                         pendingTurn, direction[0], direction[2]);
        pendingTurn = 0;
    }
    bodyYaw = yaw;
    if (exterior) {
        if (head_aim(player)) {
            // Use the same exterior camera and recentered head pose as
            // the stereo draw. Leave Tommy's heading and muzzle untouched.
            frame_matrix(cam, original);
            tracked_camera(aim, original, view_origin(), tracked);
            aimed_player_tick(player, cam, original, aim, 1);
        } else {
            if (gunner && equipped(player)) keep_weapon_ready(player);
            __real_recomp_game_005937B0();
        }
        analog_velocity(player);
        return;
    }
    frame_matrix(cam, original);
    memcpy(base, original, sizeof base);
    if (!player_pov(cam, base, actor, 0)) {
        __real_recomp_game_005937B0();
        return;
    }
    XrPosef pointer;
    int ranged = equipped(player);
    int fromHand = (ranged || MEM32(player+0x1e8)==ITEM_THROWABLE) && right_pose(&pointer);
    int pointing = fromHand && ranged;
    XrPosef origin = view_origin();
    if (!gunner && trace_melee(player,base,origin)) melee_contact(player);
    tracked_camera(aim, base, origin, fromHand ? pointer : tracked);
    if (ranged) keep_weapon_ready(player);
    if (ranged && swing.direct && swing.owner==player) remember_grip(player);
    HeldModel item = pointing ? place_item(player, aim) : (HeldModel){0};
    if (item.root && display.crosshair && !gunner && !scope_view()) {
        // 0x590be1 finds the target from the camera. 0x585022 aims from
        // the tracked muzzle to that point before applying weapon spread.
        float eyes[16];
        tracked_camera(eyes, base, origin, tracked);
        reticle_camera(aim, eyes+12, item.barrel);
    }
    // Reset the double-tap detector before 0x58fc8b can overwrite the
    // current pose and synthesize a jump press on a second strafe.
    if (!gunner) {
        MEM32(player + 0xae4) = 0;
        // 0x57caf2 marks a fall from a running jump. After impact the
        // landing clip locks input for another 750 ms (0x57c6a4).
        // Expire only that wait and let the game finish action 5.
        if (MEM8(player + 0x41c) && MEM32(player + 0x40c) == 5 &&
            (MEM32(player + 0x70) & 0x1ff) == 0x67)
            MEM32(player + 0x44c) = 0;
    }
    aimed_player_tick(player, cam, original, aim, pointing);
    if (item.root && item.root == MEM32(player+0x564)) restore_item(item);
    analog_velocity(player);
    if (!gunner) finish_weapon_change(player);
    if (test) {
        static uint32_t last, frame, lastAction;
        uint32_t ammo = MEM32(player + 0x4a4);
        int fire = MEM8(player + 0x1ec);
        uint32_t now = (ammo << 1) | !!fire;
        uint32_t current = MEM32(player+0x40c);
        if (last != now || current != lastAction || frame++ % 90 == 0) {
            fprintf(stderr, "[fps] rt %d ammo %u position %.2f %.2f heading %.2f %.2f aim %.2f %.2f %.2f tick %u item %u action %u\n",
                    fire, ammo, actor[12], actor[14], direction[0], direction[2],
                    aim[8], aim[9], aim[10], SDL_GetTicks(), MEM32(player+0x1e8), current);
            last = now;
            lastAction = current;
        }
    }
}

static void walking_body(BodyPose *body,uint32_t player,const float actor[16],
                         const float base[16],const float eye[16],XrPosef origin,
                         uint32_t box,const float *grip,float barrel) {
    uint32_t game=player_game(), action=MEM32(player+0x40c);
    unsigned clip=MEM32(player+0x70)&0x1ff;
    if (fam_touch_mode()!=TOUCH_FOOT || MEM32(game+0x5c)!=WALK_VIEW ||
        !player_in_control(player) || MEM32(player+0x700)) return;
    unsigned kind=MEM32(player+0x1e8);
    BodyInput input={.actor=actor,.base=base,.eye=eye,.tick=MEM32(game+0x2b0c),
                     .item=MEM16(player+0x4a0),
                     .airborne=action==11 || action==3,.barrel=kind>=1 && kind<=3 ? barrel : 0,
                     .holding=!grip ? BODY_FREE : kind==ITEM_BAT ? BODY_BAT :
                              kind==ITEM_KNUCKLES ? BODY_KNUCKLES : BODY_HELD,
                     .fingers={fingerInput[0],fingerInput[1]},
                     .crouch=crouch_amount(&crouch)};
    if (action==4 && (clip==0x68 || clip==0x69))
        input.ledge=MEMF(player+0x8c)*(clip==0x68 ? .6f : 1.f);
    float left[16],right[16],carry[16];
    XrPosef pose;
    if (box) {
        // Match place_box: looking around turns the eyes, not the load
        // or the shoulders. Keep stick turns and walking motion.
        memcpy(carry,base,sizeof carry);
        turn_player(carry,-bodyYaw);
        turn_player(carry+8,-bodyYaw);
        input.base=carry;
        if (box_hands(box,left,right)) {
            input.holding=BODY_BOX;
            input.left=left;
            input.right=right;
        }
    } else if (test && showOffhand) {
        memcpy(left,base,sizeof left);
        float angle=offhandRoll*.017453293f;
        float c=cosf(angle),s=sinf(angle);
        for (int i=0;i<3;++i) {
            left[i]=c*base[i]+s*base[4+i];
            left[4+i]=c*base[4+i]-s*base[i];
            left[12+i]+=base[i]*offhandTest[0]+base[4+i]*offhandTest[1]+base[8+i]*offhandTest[2];
        }
        input.left=left;
    } else if (leftTracked) {
        tracked_camera(left,base,origin,leftHand);
        input.left=left;
    }
    if (grip) {
        input.right=grip;
        input.fallbackRight=!(handTest ? handTest>0 : handTracked);
    } else if (!box && right_pose(&pose)) {
        tracked_camera(right,base,origin,pose);
        input.right=right;
    }
    pose_body(body,&bodyMotion,player,&input);
    if (test) {
        static unsigned count, lastAction;
        if (count++%120==0 || action!=lastAction || (input.crouch>0 && input.crouch<1))
            fprintf(stderr,"[body] skin %x action %u hands %d %d barrel %.3f step %.2f flight %.2f "
                           "eye %.3f hips %.3f crouch %.3f\n",
                    body->skin,action,showOffhand || leftTracked,handTest ? handTest>0 : handTracked,barrel,
                    bodyMotion.progress,bodyMotion.flight,eye[13]-actor[13],
                    body->skin ? MEMF(body->skin+0x44)-actor[13] : 0,input.crouch);
        lastAction=action;
    }
}

void __wrap_recomp_ls3df_10062030(void) {
    uint32_t scene = MEM32(g_esp + 8);
    uint32_t cam = scene ? MEM32(scene + 0x17c) : 0;
    int cutscene = fam_cutscene_playing();
    if ((!stereo && (display.flat || !cutscene)) || trackingCamera || newspapers ||
        !cam || MEM32(cam + 0x110) != 3 || MEM8(cam + 0x15c)) {
        __real_recomp_ls3df_10062030();
        return;
    }
    float original[16], adjusted[16], base[16], actor[16];
    frame_matrix(cam, original);
    // Recordings without a player run on the panel even in VR. Keep
    // their original projection and apply the same backdrop there.
    if (!stereo) {
        render_cutscene(original);
        return;
    }
    uint32_t fov = MEM32(cam + 0x140), aspect = MEM32(cam + 0x158);
    uint32_t near_clip = MEM32(cam + 0x144);
    memcpy(base, original, sizeof base);
    uint32_t model = player_pov(cam, base, actor, 1);
    XrPosef origin = view_origin();
    XrPosef optical;
    int scoped = model && scope_view() && right_pose(&optical);
    tracked_camera(adjusted, base, origin, scoped ? optical : tracked);
    if (scoped) level_scope(adjusted);
    if (test && levelTest)
        for(int i=0;i<3;i++)
            adjusted[12+i]+=base[i]*leanTest[0]+base[4+i]*leanTest[1]+base[8+i]*leanTest[2];
    if (test) memcpy(testCamera,adjusted,sizeof testCamera);
    uint32_t hidden = 0;
    HeldModel item = {0};
    BodyPose body = {0};
    uint32_t player = camera_character(), reaching = 0;
    if (player) {
        enum ScriptedView script = scripted_third_person(player);
        if (script == SCRIPT_PICKUP && !model && fam_touch_mode() == TOUCH_FOOT) reaching = player;
        if (script) player = 0;
    }
    uint32_t box = player && !scoped && fam_touch_mode()==TOUCH_FOOT ? carried_box(player) : 0;
    if (box && player_in_control(player)) {
        if (!model) frame_matrix(MEM32(player+0x68),actor);
        cargoHint = cargo_hint(player_game(),box,actor,adjusted);
    }
    if (model) {
        int firstPerson = quest_first_person();
        if (firstPerson) {
            if (damage.peak) damage_bearing(adjusted);
            hidden = model;
            // Hand props such as the ones in Molotov Party have no end frame.
            uint32_t root = MEM32(player+0x564);
            const float *grip=NULL;
            float pointer[16];
            if (box) {
                item = place_box(box,actor,base[13]-actor[13]);
            } else if (!scoped && root && MEM32(player+0x1e8) && (MEM32(root+0xac)&1)) {
                XrPosef pose;
                int valid = right_pose(&pose);
                if (valid) {
                    tracked_camera(pointer,base,origin,pose);
                } else {
                    // Visual fallback only. Never synthesize input or a reticle.
                    memcpy(pointer,adjusted,sizeof pointer);
                    for (int i=0; i<3; ++i)
                        pointer[12+i] += .19f*pointer[i] - .16f*pointer[4+i] + .38f*pointer[8+i];
                }
                float held[16];
                if (fit_melee(MEM32(player+0x1e8),held,pointer)) {
                    item=place_model(root,0,held);
                    grip=pointer;
                } else {
                    animate_throw(player,root,actor,pointer);
                    item=place_model(root,MEM32(player+0x210),pointer);
                    grip=hle_ptr(root+0x10);
                }
                trackedGun = valid && equipped(player);
            }
            if (!scoped && (MEM32(model+0xac)&1))
                walking_body(&body,player,actor,base,adjusted,origin,box,grip,item.barrel);
        } else if (fam_car_glance() || rear_glance(adjusted,base))
            hidden = model;
        if (hidden && !(MEM32(hidden+0xac)&1)) hidden=0;
        const float close = hidden || firstPerson ? .05f : driver_near(adjusted,base+12);
        memcpy(hle_ptr(cam + 0x144), &close, 4);
    }
    if (!body.skin) bodyMotion=(BodyMotion){0};
    memcpy(hle_ptr(cam + 0x10), adjusted, sizeof adjusted);
    // Cull just beyond the circular aperture, with room for edge sprites.
    float wide = scoped ? 2.f*atanf(.75f/scopeZoom) : visibility_fov(views), square = 1.f;
    memcpy(hle_ptr(cam + 0x140), &wide, 4);
    memcpy(hle_ptr(cam + 0x158), &square, 4);
    camera_call(cam, 0x1000b400); // projection
    camera_call(cam, 0x1000ba30); // view, frustum planes, current sector
    static int reported;
    if (!reported) fprintf(stderr, "[xr] tracked LS3D camera, visibility %.1f degrees\n", wide*57.29578f);
    reported = 1;
    static unsigned calls;
    if (test && calls++ % 180 == 0) {
        float rel[4][3];
        relative_pose(tracked, anchor, rel);
        fprintf(stderr, "[xr] %s head elevation %.1f, camera forward %.2f %.2f %.2f -> %.2f %.2f %.2f, IPD %.1f mm, period %.2f ms\n",
            levelTest ? "level" : "tracking", -asinf(fmaxf(-1.f, fminf(1.f, rel[2][1]))) * 57.29578f,
            original[8], original[9], original[10], adjusted[8], adjusted[9], adjusted[10],
            1000.f * hypotf(hypotf(views[1].pose.position.x - views[0].pose.position.x,
                views[1].pose.position.y - views[0].pose.position.y),
                views[1].pose.position.z - views[0].pose.position.z), frame.predictedDisplayPeriod * 1e-6);
    }
    float chassis[16], wheel[16];
    CabinGlass glass = {.chassis=chassis};
    DriverGrip grip = {0};
    if (model && fam_touch_mode() == TOUCH_CAR && MEM32(player_game()+0x5c) == CHASE_VIEW) {
        uint32_t car = MEM32(player_game()+0x58);
        const char *family = hle_ptr(car+0x218c);
        frame_matrix(MEM32(car+0x68),chassis);
        glass.open = always_open_cabin(family);
        cabin_parts(&glass,car);
        cabin = &glass;
        // Game 1.2 caches SWHEEL at vehicle+0xc28 (0x4bfbeb) and
        // animates it at 0x4e122c. Resolve it afresh for this render.
        uint32_t sw = MEM32(car + 0x70 + 0xc28);
        if (sw && MEM32(sw+0x110) == 1) {
            // 0x41e361 compares this 32-byte name to vehicles.bin. Scene
            // instance names like TomyhoAuto do not identify a model.
            const float *rim=quest_select_wheel(*testVehicle ? testVehicle : family,sw);
            frame_matrix(sw,wheel);
            steering = wheel;
            if (rim && !hidden)
                driver_grip(&grip,MEM32(player_game()+0xe4),actor,wheel,rim);
            if (test && grip.skin && calls % 180 == 1) {
                float shift[2];
                for (int i=0; i<2; ++i) {
                    const float *hand=hle_ptr(grip.joint[i][2]+0x1c4);
                    float d[3];
                    for (int j=0; j<3; ++j) d[j]=hand[12+j]-grip.saved[i][2][12+j];
                    shift[i]=1000.f*sqrtf(dot3(d,d));
                }
                fprintf(stderr,"[grip] %.32s wrist correction %.1f %.1f mm\n",family,shift[0],shift[1]);
            }
        }
        dash_place(&dash,base,chassis,adjusted,steering,family);
    }
    // LS3D 1.2 at 0x1006236f divides the global LOD distance by the
    // camera FOV. Compensate only for the widened visibility frustum.
    float sceneFov, detail;
    memcpy(&sceneFov, &fov, sizeof sceneFov);
    memcpy(&detail, hle_ptr(0x100bfcf0), sizeof detail);
    float adjustedDetail = detail * fmaxf(1.f, wide / fmaxf(sceneFov, 1.f));
    if (test && calls % 360 == 1) fprintf(stderr,"[detail] fov %.3f -> %.3f lod %.2f -> %.2f\n",sceneFov,wide,detail,adjustedDetail);
    memcpy(hle_ptr(0x100bfcf0), &adjustedDetail, sizeof adjustedDetail);
    heldVisual = item.root;
    bodyVisual = body.skin;
    drawingPose = body.skin ? &body : NULL;
    outfit = (CostumeDraw){0};
    ItemFade fade = {.count=0};
    if (body.skin) keep_visual_visible(&fade,body.skin);
    if (item.root) keep_item_visible(&fade,item.root);
    trackingCamera = adjusted;
    scopeFrame = scoped ? scopeZoom : 0;
    if (test) {
        static int lastZoom;
        if (lastZoom != scopeFrame || (scoped && testShot))
            fprintf(stderr,"[scope] %dx from %s, origin %.3f %.3f %.3f axis %.5f %.5f %.5f\n",
                    scopeFrame,thirdPerson ? "third" : "first",adjusted[12],adjusted[13],adjusted[14],
                    adjusted[8],adjusted[9],adjusted[10]);
        lastZoom = scopeFrame;
    }
    spriteCamera = cutscene ? original : scoped ? adjusted : base;
    if (cutscene) render_cutscene(original);
    else if (hidden) render_hidden_actor(hidden);
    else render_gameplay(reaching);
    bodyVisual = 0;
    drawingPose = NULL;
    restore_body(&body);
    restore_grip(&grip);
    spriteCamera = NULL;
    for (unsigned i=0;i<fade.count;i++) visual_alpha(fade.node[i],fade.alpha[i]);
    memcpy(hle_ptr(0x100bfcf0), &detail, sizeof detail);
    steering = NULL;
    cabin = NULL;
    trackingCamera = NULL;
    heldVisual = 0;
    restore_item(item);
    memcpy(hle_ptr(cam + 0x10), original, sizeof original);
    MEM32(cam + 0x140) = fov;
    MEM32(cam + 0x144) = near_clip;
    MEM32(cam + 0x158) = aspect;
    camera_call(cam, 0x1000b400);
    camera_call(cam, 0x1000ba30);
}

int quest_fade_uniforms(int matrix, const void *vertices, unsigned width, unsigned height) {
    if (!hud_fade(vertices, width, height, cutsceneFadeRGB)) return 0;
    // Only black fades queue a skip before the cutscene starts.
    uint32_t argb = ((const ScreenVertex *)vertices)->color;
    int alpha = argb >> 24;
    if (!(argb & 0xffffff) && alpha > frameFade) frameFade = alpha;
    if (!stereo) return 0;
    // Cancel the D3D half-pixel offset at the top and left edges. Leave
    // the original alpha, blending and ordering relative to text intact.
    float m[2][16] = {{0}};
    for (int i = 0; i < 2; ++i) {
        m[i][0] = m[i][5] = m[i][10] = m[i][15] = 1;
        m[i][12] = -1.f/width;
        m[i][13] = 1.f/height;
    }
    fam_glUniformMatrix4fv(matrix, 2, GL_FALSE, &m[0][0]);
    return 1;
}

int quest_view_matrices(float m[2][16], const float *projection, int inset) {
    memset(m, 0, 32 * sizeof(float));
    int world = stereo && projection && projection[11] > .5f;
    if (world) {
        // The LS3D camera already includes the head pose. Apply only the
        // physical per-eye offset and FOV in the vertex shader.
        for (int i = 0; i < 2; ++i)
            scene_projection(m[i], trackingCamera || levelTest ? tracked : anchor,
                             &views[i], projection, trackingCamera ? scopeFrame : 0);
        if (cabin && !dash.ready && dash_projection(projection)) dash_project(&dash,m);
    } else if (inset>=DASH_RADAR && dash.ready) {
        dash_instrument(&dash,inset,m);
    } else if (stereo) {
        hud_projection(m, tracked, views);
        for (int i=0; i<2; ++i) m[i][12] += hud_offset(m[i],inset);
    } else {
        for (int i = 0; i < 2; ++i) m[i][0] = m[i][5] = m[i][10] = m[i][15] = 1;
    }
    return world;
}

int quest_view_uniforms(int matrix, int mode, const float *projection, int inset) {
    float m[2][16];
    int world = quest_view_matrices(m, projection, inset);
    fam_glUniformMatrix4fv(matrix, 2, GL_FALSE, &m[0][0]);
    fam_glUniform1i(mode, world);
    return world;
}
