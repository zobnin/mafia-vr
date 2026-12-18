#include <math.h>
#include <string.h>
#include "win32hle.h"

// Game 1.2, C_enemy::AI. In mise10-saliery the gunsmith's program at
// +0xa9c is waiting at instruction 94 for enemy_move 11 (instruction 93).
// If he slides along the counter past the mark, pathfinding can leave him
// idle against the wall with Tommy's controls locked indefinitely.
static void approach_counter(uint32_t actor, uint32_t ms) {
    if (MEM32(actor+0xab8)!=94 || MEM32(actor+0xabc)!=93 ||
        strcmp(hle_ptr(0x647ba0),"mise10-saliery")) return;
    uint32_t frame=MEM32(actor+0x68);
    uint32_t name=frame ? MEM32(frame+0x100) : 0;
    if (!name || strcmp(hle_ptr(name),"Hoolig")) return;

    // check.bin, point 11. Approach is from +X. Correct only overshoot
    // along the edge, at most 2 m/s. Leave height, depth, collisions and
    // completion of the move to the original AI and human update.
    float dx=-1750.98608f-MEMF(actor+0x24);
    if (dx>.055f && dx<2.f && fabsf(MEMF(actor+0x2c)-19.13520f)<.20f)
        MEMF(actor+0x24)+=fminf(dx,.002f*fminf(ms,25));
}

extern void __real_recomp_game_00508150(void);
void __wrap_recomp_game_00508150(void) {
    approach_counter(g_ecx,MEM32(g_esp+4));
    __real_recomp_game_00508150();
}
