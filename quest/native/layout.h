#pragma once

#include <stdint.h>
#include <string.h>

// Each slot is named for its default Touch input. Its value is the physical
// input that now drives it. Keep this order stable in quest-controls.cfg.
enum TouchKey {
    TK_A, TK_B, TK_X, TK_Y, TK_LG, TK_RG, TK_LT, TK_RT, TK_L3, TK_R3, TK_COUNT
};
typedef struct { uint8_t key[TK_COUNT]; } TouchLayout;
#define DEFAULT_LAYOUT {{TK_A,TK_B,TK_X,TK_Y,TK_LG,TK_RG,TK_LT,TK_RT,TK_L3,TK_R3}}
enum { LAYOUT_FOOT, LAYOUT_CAR, LAYOUT_COUNT };
extern TouchLayout layouts[LAYOUT_COUNT];

static inline void layout_assign(TouchLayout *layout, int slot, int key) {
    for (int i=0; i<TK_COUNT; ++i) {
        if (layout->key[i]!=key) continue;
        layout->key[i]=layout->key[slot];
        layout->key[slot]=key;
        return;
    }
}

// An incomplete row or a duplicate would leave an action unreachable.
static inline int layout_parse(TouchLayout *layout, const char *s) {
    TouchLayout result;
    unsigned seen=0;
    if (strlen(s)!=TK_COUNT) return 0;
    for (int i=0; i<TK_COUNT; ++i) {
        unsigned key=s[i]-'0';
        if (key>=TK_COUNT || (seen & (1u<<key))) return 0;
        seen|=1u<<key;
        result.key[i]=key;
    }
    *layout=result;
    return 1;
}

enum { CAPTURE_IDLE, CAPTURE_RELEASE, CAPTURE_READY };
typedef struct { int state, slot; } TouchCapture;
extern TouchCapture capture_button;
void layout_finish(int key);
