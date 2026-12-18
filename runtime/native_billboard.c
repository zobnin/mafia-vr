/* The billboard builder and its solid-object callers are in the same
 * translated unit. Use the normal native hooks for both direct calls and
 * virtual dispatch. Keep the original guest code in charge of frame updates. */
extern void recomp_game_00448680_orig(void);
extern void recomp_ls3df_10006090_orig(void);

#ifdef FAMILIA_QUEST
#include "win32hle.h"
#include "quest.h"
#include "sprites.h"

// Game 1.2 gives each effect a 16-bit group at 0x448704. Every particle
// receives it at 0x4471b5, including recycled particles named "MaraJe".
static uint8_t waterGroup[65536];

static enum WaterSprite water_effect(uint32_t def) {
    // Both effect factories (0x449690 and 0x44a3a0) look up effects.tbl
    // through the mission's effect manager. Many effects share Mesh05.
    uint32_t mission=MEM32(0x63788c);
    uint32_t manager=mission ? MEM32(mission+0x6c) : 0;
    if (!manager) return WATER_NONE;
    uint32_t first=MEM32(manager+0x14), end=MEM32(manager+0x18);
    if (!first || end<=first) return WATER_NONE;
    return water_kind(hle_ptr(first),(end-first)/4,def);
}

static const char *frame_name(uint32_t node) {
    uint32_t name=MEM32(node+0x100);
    return name ? hle_ptr(name) : "";
}

static int crane_chains(uint32_t node) {
    uint32_t parent=MEM32(node+0x120);
    if (!parent) return 0;
    for (uint32_t child=MEM32(parent+0x124); child; child=MEM32(child+0x12c))
        if (MEM32(child+0x110)==1 && MEM32(child+0x1d4)==0x44524242 &&
            !strcmp(sprite_leaf(frame_name(child)),"Mesh01")) return 1;
    return 0;
}

void fam_native_effect_init(void) {
    // At both call sites (0x449af0, 0x44a7b8) EDI holds the definition.
    uint32_t effect=g_ecx, def=g_edi;
    recomp_game_00448680_orig();
    // Overwrite the entry even for non-water effects when the counter wraps.
    waterGroup[MEM16(effect+0x14)]=water_effect(def);
}

void fam_native_billboard(void) {
    uint32_t node=g_ecx, eye=MEM32(g_esp+4), out=MEM32(g_esp+8);
    recomp_ls3df_10006090_orig();
    const float *base=quest_sprite_camera();
    if (!base || eye!=0x101c4c60 || out!=node+0x224) return;
    uint32_t tag=MEM32(node+0x1d4), mode=MEM32(node+0x220);
    if (tag==0x44524242) { // BBRD, 0x1000749b and 0x100077e5
        const char *name=frame_name(node);
        int crane=mode==1 && !strcmp(sprite_leaf(name),"Object01") && crane_chains(node);
        if (upright_sprite(name,mode,MEM32(node+0x21c),crane))
            upright_basis(hle_ptr(out),hle_ptr(node+0x10),base);
    } else if (tag==0x42545250 && mode==3) { // PRTB, 0x100408d9 and 0x10040c88
        enum WaterSprite kind=waterGroup[MEM16(node+0x268)];
        water_basis(hle_ptr(out),hle_ptr(node+0x50),base,kind);
    }
}
#else
void fam_native_effect_init(void) { recomp_game_00448680_orig(); }
void fam_native_billboard(void) { recomp_ls3df_10006090_orig(); }
#endif
