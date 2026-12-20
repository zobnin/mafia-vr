#include <math.h>
#include <string.h>
#include "win32hle.h"

static int villa_pane(uint32_t frame) {
    if (!frame || MEM32(frame + 0x110) != 1) return 0;
    uint32_t name = MEM32(frame + 0x100);
    return name && !strncmp(hle_ptr(name), "sklov", 5);
}

// Stacked panes share one sill, even if only the top pane broke.
static float window_bottom(uint32_t pane) {
    float bottom = MEMF(pane + 0x188);
    uint32_t parent = MEM32(pane + 0x120);
    if (!parent) return bottom;
    for (uint32_t p = MEM32(parent + 0x124); p; p = MEM32(p + 0x12c)) {
        if (villa_pane(p) && fabsf(MEMF(p + 0x40) - MEMF(pane + 0x40)) < .05f &&
            fabsf(MEMF(p + 0x48) - MEMF(pane + 0x48)) < .05f)
            bottom = fminf(bottom, MEMF(p + 0x188));
    }
    return bottom;
}

// In mise11-vila the collision box stops 5 cm short of the glass.
// The visible rail extends 5 cm either side of the pane. Use the
// visual's world bounds, since windows face both X and Z.
static float on_rail(float v, uint32_t bounds) {
    return fminf(fmaxf(v, MEMF(bounds) - .05f), MEMF(bounds + 12) + .05f);
}

static void villa_sill(uint32_t glass, uint32_t from, uint32_t hit) {
    float x = MEMF(from), y = MEMF(from + 4), z = MEMF(from + 8);
    // Game 1.2 retains broken window frames at 0x5621e7. Shards can
    // bounce past a jamb. Limit the search to one pane radius beyond
    // the rail so distant debris doesn't get pulled back to a window.
    float nearest = INFINITY;
    for (uint32_t i = MEM32(glass + 4); i < MEM32(glass + 8); i += 4) {
        uint32_t pane = MEM32(i);
        if (!villa_pane(pane)) continue;
        float radius = MEMF(pane + 0x1a8);
        if (y > MEMF(pane + 0x194) + radius) continue;
        float sx = on_rail(x, pane + 0x184), sz = on_rail(z, pane + 0x18c);
        float d2 = (sx-x)*(sx-x) + (sz-z)*(sz-z);
        if (d2 >= nearest || d2 > radius*radius) continue;
        float bottom = window_bottom(pane);
        if (y < bottom - .05f) continue;
        nearest = d2;
        // The rail is 39 mm below the glass. Leave 2 mm of clearance
        // after the game's own 50 mm debris offset.
        MEMF(hit) = sx;
        MEMF(hit + 4) = bottom - .039f + .002f - .05f;
        MEMF(hit + 8) = sz;
    }
}

extern void __real_recomp_game_005D5910(void);
void __wrap_recomp_game_005D5910(void) {
    uint32_t from = A32(0), dir = A32(1), hit = A32(2);
    __real_recomp_game_005D5910();
    // The glass probes at 0x5622e2 (creation), 0x561405 (bounce) and
    // 0x561c6a (rest) cast 500 m down. On a miss their prefilled Y is
    // off by +/-10000 m. Keep real hits, the up normal and the return value.
    if (g_eax || !from || !hit || !dir || MEMF(dir + 4) != -500.f ||
        MEMF(dir) != 0 || MEMF(dir + 8) != 0 ||
        fabsf(MEMF(hit + 4) - MEMF(from + 4)) < 9999.f) return;
    uint32_t mission = MEM32(0x63788c);
    if (!mission) return;
    uint32_t game = MEM32(mission + 0x24), name = MEM32(mission + 0x68);
    if (!game || !name || strcmp(hle_ptr(name), "mise11-vila")) return;
    uint32_t glass = game + 0x208;
    // EBP holds the glass manager during creation, EBX during the update.
    if (g_ebp == glass || g_ebx == glass) villa_sill(glass, from, hit);
}
