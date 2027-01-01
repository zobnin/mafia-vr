#pragma once

#include <string.h>
#include "win32hle.h"

// G_Player caches the skinned "base" visual at 0x5940fd. Both the
// cockpit and on-foot poses operate on its LS3D 1.2 skinning cache.
static inline uint32_t player_skin(uint32_t player) {
    uint32_t skin=MEM32(player+0xab4);
    if (!skin || MEM32(skin+0x110)!=1) return 0;
    uint32_t type=MEM32(skin+0x1d4);
    return type==0x524d4d53 || type==0x4d474e53 ? skin : 0;
}

static inline int skin_has_joints(uint32_t skin) {
    unsigned count=MEM32(skin+0x21c);
    return count && count<=64 && MEM32(skin+0x220);
}

static inline const char *joint_name(uint32_t skin, uint32_t joint) {
    if (!joint || MEM32(joint+0x110)!=10 || MEM32(joint+0x208)!=skin || !MEM32(joint+0x100))
        return "";
    const char *name=hle_ptr(MEM32(joint+0x100)), *dot=strrchr(name,'.');
    return dot ? dot+1 : name;
}

// Resolve every matrix before changing any parent. The skinning loop
// at 0x100553ac uses the same base-relative cache and valid bit.
static inline int read_joint(uint32_t joint, float out[16]) {
    if (!(MEM32(joint+0x204)&0x10)) {
        uint32_t saved=g_ecx;
        g_ecx=joint;
        hle_call_guest(0x10056ba0,0,NULL);
        g_ecx=saved;
        if (!(MEM32(joint+0x204)&0x10)) return 0;
    }
    memcpy(out,hle_ptr(joint+0x1c4),16*sizeof(float));
    return 1;
}
