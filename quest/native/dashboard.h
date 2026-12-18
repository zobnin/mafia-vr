#pragma once

#include <string.h>
#include <strings.h>
#include "hud.h"

// 0 and +/-1 retain the regular HUD and its left/right insets.
// Only G_Interface draws in the driver's seat can select a dashboard slot.
enum DashSlot { DASH_RADAR=2, DASH_WATCH, DASH_DIALS, DASH_STATUS, DASH_CASH, DASH_DAMAGE, DASH_FPS };
enum DashCabin { STANDARD_CABIN, MILLER_CABIN, BUGATTI_CABIN };
// G_Interface flags tested at 0x5fccac and 0x600cca in Game 1.2.
enum { HUD_DAMAGE=0x10000, HUD_RACE_TIMES=0x100000 };

// Status bars, numbers and the action icon use separate draws. Adding
// teammates grows the stack upwards by 26 pixels per row at 800x600.
static inline int dash_status(float x, float y) {
    return x>=0 && x<240 && y>=440 && y<=601;
}

static inline int dash_slot(uint32_t address, const ScreenVertex *v, unsigned count,
                            unsigned width, unsigned height, int inset, uint32_t flags) {
    if (inset==1) return DASH_RADAR;
    if (inset==-1) return DASH_WATCH;
    if (!width || !height || count<3) return 0;
    // Game 1.2 batches the speedometer, fuel gauge and speed limit light.
    // Gear digits and moving hands come from two more static vertex arrays.
    if (address==0x6bed10 || address==0x6bf310 || address==0x6bead0)
        return DASH_DIALS;

    if (count!=4) return 0;
    float x=(v[0].x+v[3].x)*400.f/width, y=(v[0].y+v[3].y)*300.f/height;
    if (fabsf(x-774)<1 && fabsf(y-574)<1) return DASH_DIALS;
    // The damage frame and variable-width fill share their left edge.
    if ((flags & HUD_DAMAGE) && fabsf(v[0].x*800/width-368)<1 && fabsf(y-579.5f)<1)
        return DASH_DAMAGE;
    if (dash_status(x,y)) return DASH_STATUS;
    return 0;
}

// Some digit arrays contain unused, uninitialised slots. Check only the
// glyphs referenced by the index list, never a whole scratch allocation.
static inline int dash_text(const ScreenVertex *v, unsigned count, const uint8_t *indices,
                            unsigned n, unsigned width, unsigned height, uint32_t flags) {
    if (!width || !height || !n) return 0;
    // The first of the five race rows occupies the cash area. Keep it
    // on the HUD with lap time, best time, position and lap count.
    int status=1, cash=!(flags & HUD_RACE_TIMES);
    for (unsigned i=0;i<n;i++) {
        uint16_t k;
        memcpy(&k,indices+i*2,2);
        if (k>=count) return 0;
        float x=v[k].x*800/width, y=v[k].y*600/height;
        status &= dash_status(x,y);
        cash &= x>=640 && x<=801 && y>=0 && y<=61;
        if (!status && !cash) return 0;
    }
    return status ? DASH_STATUS : DASH_CASH;
}

// The original mask writes depth. The physical panel only reads depth,
// so keep contacts inside the circular bezel before widening their lines.
static inline int dash_contact(const ScreenVertex v[4], unsigned w, unsigned h) {
    if (!w || !h) return 0;
    float x=(v[0].x+v[3].x)*400.f/w-101.f;
    float y=(v[0].y+v[3].y)*300.f/h-101.f;
    return x*x+y*y<61.f*61.f;
}

typedef struct {
    float to_view[16];        // seat-relative dashboard -> tracked camera
    float clip[2][16];        // same plane -> each eye
    enum DashCabin cabin;
    int ready;
} Dashboard;

// The wheel pivot follows the steering column, but its rotational axes
// spin with the wheel. Use the car's axes for the gauges. Distance and
// lateral offset are measured from the untracked seat, never from the HMD.
static inline void dash_place(Dashboard *d, const float seat[16], const float car[16],
                              const float camera[16], const float *wheel, const char *family) {
    *d=(Dashboard){0};
    // The two open racers have short steering columns and raised sides.
    // Centre their panels on the column at a fixed distance from the seat.
    float right=0, lift=0, z=.61f;
    if (family && !strcasecmp(family,"MILLER")) {
        d->cabin=MILLER_CABIN;
        z=.385f;
    } else if (family && !strcasecmp(family,"BUGATTI")) {
        d->cabin=BUGATTI_CABIN;
        z=.35f;
    }
    if (wheel) {
        float v[3];
        for (int j=0;j<3;++j) v[j]=wheel[12+j]-seat[12+j];
        right=fmaxf(-.10f,fminf(.10f,dot3(v,car)));
        if (d->cabin==STANDARD_CABIN) {
            lift=fmaxf(-.55f,fminf(-.36f,dot3(v,car+4)))+.46f;
            z=fmaxf(.52f,fminf(.64f,dot3(v,car+8)*.61f));
        }
    }
    float delta[3];
    for (int j=0;j<3;++j)
        delta[j]=seat[12+j]-camera[12+j]+right*car[j]+lift*car[4+j]+z*car[8+j];
    float *m=d->to_view;
    for (int j=0;j<3;++j) {
        m[j]=z*dot3(car,camera+4*j);
        m[4+j]=z*dot3(car+4,camera+4*j);
        m[12+j]=dot3(delta,camera+4*j);
    }
    m[15]=1;
}

// The sky pass can use a one-metre near plane or, at the circuit, zero.
// The latter puts the entire panel at the far plane behind the scenery.
static inline int dash_projection(const float projection[16]) {
    return projection[14]<-.01f && projection[14]>-.3f;
}

static inline void dash_project(Dashboard *d, const float eyes[2][16]) {
    for (int i=0;i<2;++i) {
        const float *p=eyes[i];
        for (int col=0;col<4;++col) {
            const float *v=d->to_view+4*col;
            for (int j=0;j<4;++j)
                d->clip[i][4*col+j]=p[j]*v[0]+p[4+j]*v[1]+p[8+j]*v[2]+p[12+j]*v[3];
        }
    }
    d->ready=1;
}

// Compose once per instrument, keeping the original sub-viewport clipping,
// UVs and relative positions. Ignore the game's artificial HUD depth.
static inline void dash_instrument(const Dashboard *d, int slot, float out[2][16]) {
    // Original centre and scale per 800x600 pixel, then panel centres.
    // The Miller has space beside the rim. The Bugatti's recess is narrower.
    static const struct { float u,v,scale,centre[3][2]; } layout[] = {
        //                                        Standard         Miller          Bugatti
        [DASH_RADAR]  = {101,101,.00142f, {{-.390f,-.337f},{-.510f,-.345f},{-.168f,-.537f}}},
        [DASH_WATCH]  = {700, 97,.00138f, {{ .590f,-.562f},{ .590f,-.562f},{ .217f,-.725f}}},
        [DASH_DIALS]  = {700,501,.00130f, {{ .551f,-.377f},{ .565f,-.345f},{ .200f,-.537f}}},
        [DASH_STATUS] = { 70,559,.00136f, {{ .550f,-.620f},{ .620f,-.520f},{ .191f,-.724f}}},
        [DASH_CASH]   = {754, 30,.00155f, {{ .504f,-.712f},{ .504f,-.712f},{ .504f,-.712f}}},
        [DASH_DAMAGE] = {400,580,.00155f, {{-.390f,-.485f},{-.552f,-.505f},{-.176f,-.697f}}},
        [DASH_FPS]    = {400,300,0,       {{ .626f,-.685f},{ .602f,-.615f},{-.176f,-.765f}}},
    };
    const float *centre=layout[slot].centre[d->cabin];
    const float s=layout[slot].scale;
    float x=centre[0]+(400-layout[slot].u)*s;
    float y=centre[1]+(layout[slot].v-300)*s;
    float halfw=slot==DASH_FPS ? .074f : 400*s;
    float halfh=slot==DASH_FPS ? .074f*11/38 : 300*s;
    for (int i=0;i<2;++i) {
        const float *m=d->clip[i];
        for (int j=0;j<4;++j) {
            out[i][j]=m[j]*halfw;
            out[i][4+j]=m[4+j]*halfh;
            out[i][8+j]=0;
            out[i][12+j]=m[12+j]+m[j]*x+m[4+j]*y;
        }
    }
}
