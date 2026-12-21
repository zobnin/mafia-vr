#pragma once

#include <stdint.h>
#include "view_math.h"

// Count submitted game frames, once per stereo pair. Discard an
// interrupted interval after sleep, loading, or a change of scene.
typedef struct { uint32_t start, previous, frames, fps; } FrameRate;
static inline unsigned frame_rate(FrameRate *rate, uint32_t now) {
    if (!rate->frames || now - rate->previous > 500)
        *rate = (FrameRate){.start=now};
    uint32_t dt = now - rate->start;
    if (dt >= 1000) {
        rate->fps = (rate->frames * 1000 + dt/2) / dt;
        rate->frames = 0;
        rate->start = now;
    }
    ++rate->frames;
    rate->previous = now;
    return rate->fps;
}

// XYZRHW, diffuse, specular and one texture coordinate pair.
typedef struct {
    float x, y, z, rhw;
    uint32_t color, specular;
    float u, v;
} ScreenVertex;

// Game 1.2, G_Interface only. Move whole draws after radar clipping so
// contacts can cross the mask edge without changing their relative position.
static inline int hud_inset(uint32_t address, const ScreenVertex *v, unsigned n,
                            unsigned w, unsigned h, unsigned vw, unsigned vh) {
    // The stopwatch face, hand and elapsed sector use fixed vertex arrays
    // at 0x5fc80b, 0x5fc82d and 0x5fc87c respectively.
    if (address==0x6bf670 || address==0x6bf730 || address==0x6bf490) return -1;
    if (n<3 || !w || !h) return 0;
    // The same square viewport and depth are used for vehicle quads
    // and both track outlines (line strips at 0x5fec1e and 0x5fecbf).
    if (vw && vw==vh && vw<w/4 && v[0].z==.2f && v[0].rhw==.5f) return 1;
    if (n!=4) return 0;
    // Radar bezel + mask (29,29)..(173,173) and the adjacent compass
    // (0,0)..(50,50) in the game's 800 x 600 layout.
    float x=(v[0].x+v[3].x)*400.f/w, y=(v[0].y+v[3].y)*300.f/h;
    if (fabsf(x-101)<1 && fabsf(y-101)<1 && fabsf((v[3].x-v[0].x)*800.f/w-144)<1) return 1;
    return fabsf(x-25)<1 && fabsf(y-25)<1 && v[0].rhw==1;
}

static inline float hud_offset(const float plane[16], int inset) {
    // 8% of the panel width, identical in head space for both eyes.
    return .16f * plane[0] * inset;
}

// Game 1.2 submits the contacts at 0x5fe655 and 0x5fe8f7 as small
// oriented rectangles, often only one pixel wide in an eye texture.
// Enlarge each around its own centre, preserving bearing and distance.
static inline int radar_marker(ScreenVertex out[4], const ScreenVertex v[4]) {
    if (v[0].z != .2f || v[0].rhw != .5f) return 0;
    // In this triangle strip bit 0 selects the side, bit 1 the end.
    // Double the width but add only 25% to the length in dense traffic.
    for (int i = 0; i < 4; ++i) {
        const ScreenVertex *side = &v[i^1], *end = &v[i^2];
        out[i] = v[i];
        out[i].x += .5f*(v[i].x-side->x) + .125f*(v[i].x-end->x);
        out[i].y += .5f*(v[i].y-side->y) + .125f*(v[i].y-end->y);
    }
    return 1;
}

// Accept black fades and the current recording's solid colour. A white
// loading panel can also cover all four corners outside the recording.
static inline int hud_fade(const ScreenVertex v[4], unsigned width, unsigned height,
                           uint32_t cutsceneRGB) {
    uint32_t rgb = v[0].color & 0xffffff;
    if (!width || !height || (rgb && rgb != cutsceneRGB)) return 0;
    unsigned corners = 0;
    for (int i = 0; i < 4; ++i) {
        if (v[i].color != v[0].color) return 0;
        int right = v[i].x >= width, bottom = v[i].y >= height;
        if ((!right && v[i].x > 0) || (!bottom && v[i].y > 0)) return 0;
        corners |= 1u << (right + 2*bottom);
    }
    return corners == 15;
}

// A single head-relative 4:3 plane two metres away. Fit its corners
// inside both asymmetric eye frusta, including the narrower nasal side.
static inline void hud_projection(float out[2][16], XrPosef head, const XrView eyes[2]) {
    float half = .56f;
    // Lower the whole plane by 42 cm at 2 m (about 12 degrees). Use
    // the same physical offset before each eye's asymmetric projection.
    const float drop = .42f;
    for (int i = 0; i < 2; ++i) {
        XrFovf f = eyes[i].fov;
        float l=tanf(f.angleLeft), r=tanf(f.angleRight);
        float b=tanf(f.angleDown), t=tanf(f.angleUp);
        float rel[4][3];
        relative_pose(head, eyes[i].pose, rel);
        float *p = out[i];
        p[0] = 2/(r-l);
        p[5] = 1.5f/(t-b);
        p[10] = p[15] = 1;
        p[12] = (rel[3][0] - (r+l))/(r-l);
        p[13] = (rel[3][1] - drop - (t+b))/(t-b);
        // Keep at least 12% clear at each edge. Both eyes need the same scale.
        half = fminf(half, (.76f-fabsf(p[12]))/p[0]);
        half = fminf(half, (.76f-fabsf(p[13]))/p[5]);
    }
    for (int i = 0; i < 2; ++i) {
        out[i][0] *= half;
        out[i][5] *= half;
    }
}
