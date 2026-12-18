/* Game 1.2 detaches the pedestrian's 9dest frame at 0x459a8d and
 * registers its new physical object at 0x459b52. */
extern void recomp_game_00459A50_orig(void);

#ifdef FAMILIA_QUEST
#include <math.h>
#include <string.h>
#include "win32hle.h"

void fam_native_drop_umbrella(void) {
    uint32_t frame = MEM32(g_ecx + 0x4c);
    recomp_game_00459A50_orig();
    if (!frame) return;

    /* Registration clears angular velocity at 0x45a41f, then appends the
     * actor to the mission vector (0x5a7835). Only touch that exact frame. */
    uint32_t mission = MEM32(0x63788c);
    uint32_t game = mission ? MEM32(mission + 0x24) : 0;
    if (!game || MEM32(game + 0x128) <= MEM32(game + 0x124)) return;
    uint32_t body = MEM32(MEM32(game + 0x128) - 4);
    if (!body || MEM32(body) != 0x6248f8 || MEM32(body + 0x68) != frame) return;

    /* The solver at 0x45d420 tests 14 local points. A box gives the
     * handle a flat base as wide as the canopy. Sample the handle, eight
     * ribs, shoulder and crown of 9dest.4ds in model space instead. */
    static const float contacts[14][3] = {
        {0,-.411f,0},
        { .575f,.294f,0}, { .4065f,.294f, .4065f},
        {0,.294f, .575f}, {-.4065f,.294f, .4065f},
        {-.575f,.294f,0}, {-.4065f,.294f,-.4065f},
        {0,.294f,-.575f}, { .4065f,.294f,-.4065f},
        { .383f,.422f,0}, {0,.422f, .383f},
        {-.383f,.422f,0}, {0,.422f,-.383f},
        {0,.508f,0}
    };
    memcpy(hle_ptr(body + 0x268), contacts, sizeof contacts);

    /* A vertical release has no torque. Start a tumble about the
     * umbrella's horizontal axis and leave subsequent motion to the game. */
    float x = MEMF(frame + 0x10), z = MEMF(frame + 0x18);
    float length = hypotf(x,z);
    const float speed = 2.2f; /* rad/s */
    MEMF(body + 0x22c) = length > .001f ? speed*x/length : speed;
    MEMF(body + 0x234) = length > .001f ? speed*z/length : 0;
}
#else
void fam_native_drop_umbrella(void) { recomp_game_00459A50_orig(); }
#endif
