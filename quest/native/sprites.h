#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

// Frame names in a placed model can have an instance prefix, e.g. lamp.blbrd.
static inline const char *sprite_leaf(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot ? dot+1 : name;
}

static inline int upright_sprite(const char *name, unsigned mode, unsigned axis, int crane) {
    const char *leaf = sprite_leaf(name);
    if (mode == 0 && axis == 2) {
        // Salieri's two hanging chains and lamp bodies. Object01 is the
        // lower part of lamp03on2. The tree and crane use mode 1 instead.
        return !strcmp(leaf,"%retez1") || !strcmp(leaf,"%retez2") ||
               !strcmp(leaf,"blbrd") || !strcmp(leaf,"Object01") ||
               !strcmp(leaf,"kolule") || !strcmp(leaf,"%kolule") ||
               !strcmp(leaf,"%kolule2") || !strcmp(leaf,"%koule");
    }
    if (mode != 1 || axis != 1) return 0;
    // The crane and factory entrance already turn only around Y.
    if (!strcmp(leaf,"Object01")) return crane;
    if (!strcmp(leaf,"Object01x") || !strcmp(leaf,"blbrd")) return 1;
    if (strncmp(leaf,"Mesh0",5) || leaf[5] < '1' || leaf[5] > '6') return 0;
    return !leaf[6] || !strcmp(leaf+6,leaf[5] <= '3' ? "x0" : "x");
}

// Face the untracked observer in the horizontal plane. Turning or leaning
// in place leaves this basis unchanged. Walking around a thin card still
// reveals its front from either side. Keep the pivot and authored scale.
static inline void upright_axes(float basis[16], const float pos[3], const float camera[16]) {
    float x=pos[0]-camera[12], z=pos[2]-camera[14];
    float len=sqrtf(x*x+z*z);
    if (len < .001f) { x=0; z=1; }
    else { x/=len; z/=len; }
    basis[0]=z; basis[1]=0; basis[2]=-x;
    basis[4]=0; basis[5]=1; basis[6]=0;
    basis[8]=x; basis[9]=0; basis[10]=z;
}

static inline void upright_basis(float world[16], const float model[16], const float camera[16]) {
    upright_axes(world,world+12,camera);
    for (int i=0; i<3; ++i) {
        const float *v=model+4*i;
        float scale=sqrtf(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
        for (int j=0; j<3; ++j) world[4*i+j]*=scale;
    }
}

enum WaterSprite { WATER_NONE, WATER_SURFACE, WATER_CREST, WATER_BATH };

// effects.tbl uses the same Mesh05 for the bath, waves, spray and fountains.
static inline enum WaterSprite water_kind(const uint32_t *defs, unsigned count, uint32_t def) {
    static const struct { uint8_t id, kind; } water[] = {
        {19,WATER_SURFACE}, {23,WATER_BATH}, {31,WATER_SURFACE}, // foam
        {46,WATER_SURFACE},                                     // boat wake
        {83,WATER_CREST}, {84,WATER_CREST}, {85,WATER_CREST}     // waves
    };
    if (!def) return WATER_NONE;
    for (unsigned i=0; i<sizeof water/sizeof water[0]; ++i) {
        unsigned index=water[i].id;
        if (index < count && defs[index]==def) return water[i].kind;
    }
    return WATER_NONE;
}

// Mode 3 uses the particle's own rotation and scale followed by the camera
// basis. Replace just the latter, preserving animation and translation.
static inline void water_basis(float world[16], const float local[16],
                               const float camera[16], enum WaterSprite kind) {
    if (kind == WATER_NONE) return;
    // partycle.4ds faces -Z. Map that normal to +Y for foam and boat wakes.
    const float surface[16]={1,0,0,0, 0,0,1,0, 0,-1,0,0, 0,0,0,1};
    const float *basis=surface;
    float crest[16];
    if (kind == WATER_CREST) {
        // vlny emitters start three metres below water. Their vertical
        // extent must still emerge above the surface.
        upright_axes(crest,world+12,camera);
        basis=crest;
    } else if (kind == WATER_BATH) {
        basis=camera;
    }
    for (int i=0; i<3; ++i)
        for (int j=0; j<3; ++j)
            world[4*i+j] = local[4*i]*basis[j] + local[4*i+1]*basis[4+j] +
                           local[4*i+2]*basis[8+j];
}
