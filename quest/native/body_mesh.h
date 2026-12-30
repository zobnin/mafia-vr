#pragma once

#include <stdint.h>

// A private, already skinned face group. LS3D can submit the jacket and
// the neck seam with different textures, in either order.
enum { BODY_VERTICES=2048, BODY_INDICES=8192, BODY_STRIDE=32 };
typedef struct {
    unsigned neck, neckEnd, chest, chestEnd;
    unsigned waist[2], waistEnd[2];
    float eyeY, eyeZ;
    float top[16];
} BodyCut;

typedef struct {
    unsigned count, used;
    uint16_t index[BODY_INDICES];
    _Alignas(float) uint8_t vertex[BODY_VERTICES*BODY_STRIDE];
} BodySurface;

int body_cut(BodyCut *cut,uint32_t skin,uint32_t vb,unsigned base,unsigned count);
int quest_body_cut(BodyCut *cut,uint32_t vb,unsigned base,unsigned count);
int body_surface(BodySurface *out,const BodyCut *cut,const void *vertices,
                 unsigned stride,unsigned count,const uint16_t *indices,unsigned n);
