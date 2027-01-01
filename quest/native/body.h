#pragma once

#include <stdint.h>

typedef struct { float x,y,z; } BodyPoint;
typedef struct { float grip, trigger; } BodyHand;
typedef struct {
    BodyPoint offset;  // Relative to the hip at toe-off.
    float release, roll;
} BodyStride;
// Locations in game metres. Keep history across scene draws, never guest
// pointers to an animation track or a mesh that can change with the outfit.
typedef struct {
    uint32_t skin, tick;
    BodyPoint centre, forward, velocity, foot[2], start, takeoff[2], leadOffset;
    float takeoffPitch[2];
    float progress, duration, flight, landing, runWeight;
    BodyStride stride[2];
    int running;
    BodyHand fingers[2];
    float supportRoll;
    int swing, lead;
} BodyMotion;

enum { BACK1, BACK2, BACK3, NECK, LEFT, RIGHT=LEFT+7, BODY_JOINTS=RIGHT+7 };
enum { THIGH, SHIN, FOOT, SHOULDER, ARM, ELBOW, HAND };
typedef struct {
    uint32_t skin, joint[BODY_JOINTS];
    float base[16], saved[BODY_JOINTS][16];
    uint32_t worldFlags[BODY_JOINTS];
    float world[BODY_JOINTS][16];
    float posed[BODY_JOINTS][16];
    float crease[2][16], cuff[2][16]; // Cutscene sleeve frames, separate from the hand.
} BodyPose;

// base is the level walking camera, eye includes physical headset motion.
// A missing controller is NULL. For guns right is the muzzle-aligned
// model frame. For a box both matrices are already palm targets.
enum BodyGrip { BODY_FREE, BODY_HELD, BODY_BAT, BODY_KNUCKLES, BODY_BOX };

// Game 1.2 inventory numbers (G_Human + 0x4a0). The Springfield and
// Mosin share a muzzle distance but have different trigger positions.
enum {
    GRIP_MOLOTOV=5, GRIP_DETECTIVE=6, GRIP_MAGNUM=7, GRIP_SW10=8, GRIP_1911=9,
    GRIP_THOMPSON=10, GRIP_PUMP=11, GRIP_SAWN=12, GRIP_SPRINGFIELD=13,
    GRIP_MOSIN=14, GRIP_GRENADE=15, GRIP_PLANK=28, GRIP_BOTTLE=29,
    GRIP_THOMPSON_SILENT=33, GRIP_PUMP_SILENT=34
};

// Shared by the pose and gesture detector. A zero radius leaves the hand free.
typedef struct {
    BodyPoint offset, aim, thumb;
    float full, radius, curl;
} BodySupport;

// 2prkno is 132 mm wide. Pinch opposite edges in the controller frame
// after bat_pose, with the left hand 105 mm farther along the plank.
static inline BodySupport plank_grip(int side) {
    return (BodySupport){{-.010f+side*.093f,side<0 ? .103f : 0,side<0 ? .009f : -.010f},
                         {-side*.610893f,.229351f,.757766f},{side*.107618f,.972293f,-.207522f},
                         .10f,.16f,.42f};
}

// Game 1.2 muzzle distances are 149-276 mm on the four handguns.
// The shortest long gun (the sawn-off) measures 441 mm.
static inline int handgun_barrel(float barrel) {
    return barrel>.10f && barrel<.35f;
}

static inline BodySupport body_support(enum BodyGrip holding,float barrel,unsigned item) {
    if (holding==BODY_BAT && item==GRIP_PLANK) return plank_grip(-1);
    // 105 mm along the bat, rotated 45 degrees around its handle.
    // Compensate for the mirrored opening in the left fist so the
    // handle goes through both hands at the same 79 degree pitch.
    if (holding==BODY_BAT)
        return (BodySupport){{-.02748f,.10090f,.03121f},{.694115f,.05486f,.71777f},
                             {-.134922f,.989336f,.05486f},.10f,.16f,.84f};
    if (holding!=BODY_HELD) return (BodySupport){0};
    // Wrap the free hand around the bottom of the shooting hand. Leave
    // room for the right index finger to move through its trigger range.
    if (handgun_barrel(barrel))
        return (BodySupport){{-.032f,-.045f,.026f},{.729572f,.069756f,.680337f},
                             {-.051017f,.997564f,-.047574f},.11f,.16f,.76f};
    if (barrel<=.40f) return (BodySupport){0};
    // Cup the fore-end from below, with the thumb alongside the wood.
    // The wider double barrel needs a more open hand closer to the breech.
    if (item==GRIP_SAWN)
        return (BodySupport){{-.022f,-.012f,.205f},{.757443f,.477663f,.445105f},
                             {-.437310f,-.135056f,.889112f},.12f,.20f,.38f};
    int pump=item==GRIP_PUMP || item==GRIP_PUMP_SILENT;
    if (pump || item==GRIP_MOSIN || item==GRIP_SPRINGFIELD)
        return (BodySupport){{-.021f,pump ? -.005f : .002f,pump ? .340f : .310f},
                             {.755125f,.291151f,.587382f},{-.569027f,-.153866f,.807795f},
                             .12f,.20f,.49f};
    // Fit the curled Lhand to 2tommy.4ds. The wide wooden grip slopes
    // forward about 34 degrees, with the palm on the left of the stock.
    if (item==GRIP_THOMPSON || item==GRIP_THOMPSON_SILENT || (barrel>.507f && barrel<.527f))
        return (BodySupport){{-.01997f,-.02205f,.26836f},{.839097f,.068248f,.539684f},
                             {-.322099f,.861821f,.391811f},.12f,.20f,.74f};
    float z=barrel*.38f;
    return (BodySupport){{0,.018f,z<.20f ? .20f : z>.34f ? .34f : z},
                         {.866f,.5f,0},{0,0,1},.12f,.20f,.84f};
}

// Side-by-side controllers sit above the curled fingers. A pistol
// should engage beside the shooting hand, without overlapping controllers.
static inline BodyPoint support_center(BodySupport handle,float barrel) {
    return handgun_barrel(barrel) ? (BodyPoint){-.065f,.045f,.020f} : handle.offset;
}

static inline int closed_grip(float grip) { return grip>=.60f; }

typedef struct {
    const float *actor, *base, *eye, *left, *right;
    float barrel, ledge;
    float crouch; // Smoothed game stance, independent of headset height.
    BodyHand fingers[2];
    uint32_t tick;
    uint16_t item;
    int airborne, fallbackRight;
    enum BodyGrip holding;
} BodyInput;

void pose_body(BodyPose *pose, BodyMotion *motion, uint32_t player, const BodyInput *input);
void restore_body(const BodyPose *pose);
