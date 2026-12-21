#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

// LS3D emits XYZ, ARGB, UV and sometimes a second UV pair. The
// two sides can share indices or have separately lit copies of each corner.
typedef struct { float xyz[3]; uint32_t color; float uv[2]; } WheelCorner;
typedef struct { float local[16], light[3]; } WheelFit;

static inline int wheel_fit(WheelFit *fit, const uint8_t *data, unsigned stride, unsigned count,
                            const uint16_t *idx, unsigned n) {
    WheelCorner corners[4];
    unsigned seen = 0;
    if ((n != 6 && n != 12) || stride < sizeof(WheelCorner)) return 0;
    *fit = (WheelFit){0};
    for (unsigned i=0; i<n; ++i) {
        if (idx[i] >= count) return 0;
        WheelCorner v;
        memcpy(&v, data+(size_t)idx[i]*stride, sizeof v);
        int u = v.uv[0] > .5f, t = v.uv[1] > .5f;
        if (fabsf(v.uv[0]-u) > .025f || fabsf(v.uv[1]-t) > .025f) return 0;
        int k = u + 2*t;
        if (seen & (1u<<k)) {
            for (int j=0; j<3; ++j)
                if (fabsf(corners[k].xyz[j]-v.xyz[j]) > .002f) return 0;
        } else {
            corners[k] = v;
            seen |= 1u<<k;
        }
        for (int j=0; j<3; ++j)
            fit->light[j] += ((v.color >> (16-8*j)) & 255) / (255.f*n);
    }
    if (seen != 15) return 0;
    // Fit the original UV square in the animated node's local space.
    // Do not assume that the column ends at its origin or is axis-aligned.
    float *m = fit->local;
    for (int i=0; i<4; ++i) {
        for (int j=0; j<3; ++j) {
            float x = corners[i].xyz[j]*.25f;
            m[12+j] += x;
            m[j]    += (i&1) ? x : -x;
            m[4+j]  += (i&2) ? x : -x;
        }
    }
    float xx=0, yy=0, xy=0;
    for (int j=0; j<3; ++j) {
        xx += m[j]*m[j];
        yy += m[4+j]*m[4+j];
        xy += m[j]*m[4+j];
    }
    if (!(xx > .01f && xx < .16f && fabsf(xx-yy) < .2f*xx && fabsf(xy) < .1f*xx)) return 0;
    for (int j=0; j<3; ++j) {
        int a=(j+1)%3, b=(j+2)%3;
        m[8+j] = (m[a]*m[4+b]-m[b]*m[4+a])/sqrtf(xx);
        if (fabsf(corners[0].xyz[j]+corners[3].xyz[j]-2*m[12+j]) > .004f) return 0;
    }
    // The 4DS models face local -Z and their columns extend along +Z.
    // Some SWHEEL sprites are mirrored or upside down. Align the model
    // with the local frame, independent of how the sprite was painted.
    for (int i=0; i<3; ++i) if (m[i*5]<0)
        for (int j=0; j<3; ++j) m[4*i+j] = -m[4*i+j];
    m[15] = 1;
    return 1;
}

enum WheelKind { VOLANT, FMV_VOLANT, FMV_VOLANT2, WHEEL_COUNT };

// A few stock wheels (Phantom, Bugatti) mirror the UVs on the back.
// Leave the card intact and accept it for hand placement only if both
// sides independently describe the same square.
static inline int wheel_flat_fit(WheelFit *fit, const uint8_t *data, unsigned stride,
                                 unsigned count, const uint16_t *idx, unsigned n) {
    WheelFit back;
    if (n!=12 || !wheel_fit(fit,data,stride,count,idx,6) ||
        !wheel_fit(&back,data,stride,count,idx+6,6)) return 0;
    for (int i=0; i<16; ++i)
        if (!(fabsf(fit->local[i]-back.local[i]) < .002f)) return 0;
    return 1;
}

#define CADILLAC_SCALE .94f
#define CADILLAC_DEPTH (-.05f)

// Centreline of the tube, in SWHEEL coordinates. The two Torus01 props
// span .825..1, the thin Cadillac tube .904..1 before scaling. Stock
// 2CVOL textures have the grip about 59 pixels from the centre of 128.
static inline void wheel_rim(float rim[16], const WheelFit *fit, enum WheelKind kind, int flat) {
    int thin = !flat && kind==FMV_VOLANT2;
    float radius = flat ? .925f : thin ? .952f*CADILLAC_SCALE : .9125f;
    memcpy(rim,fit->local,sizeof fit->local);
    for (int j=0; j<3; ++j) {
        rim[j] *= radius;
        rim[4+j] *= radius;
        if (thin) rim[12+j] += CADILLAC_DEPTH*rim[8+j];
    }
}

// Names are the base vehicle names in vehicles.bin, independent of paint
// or mission-specific instance names. Match the actual prop references in
// dif01b/dif15g (taxi, ForAfo), difi03 (blackha), dif06d/dif09e (Cad, TruckB).
// For other cars prefer the closest stock wheel material / spoke pattern.
static inline enum WheelKind wheel_kind(const char *name) {
    if (!name || !*name) return VOLANT;
    static const char *const luxury[] = {
        "cad_", "polCad", "cord", "hartmann", "hearseCa", "phantom",
        "thunderbird", "tbirdold", "truckB"
    };
    static const char *const standard[] = {
        "taxi", "forA", "fordA", "bui", "chema", "polim", "pont",
        "hud", "deuseJ", "lowgas", "speedster", "brouk", "bugatti", "bull",
        "bus", "chevroletm6", "chuligani", "hotrodp2", "hotrodp5", "hotrodp6"
    };
    for (unsigned i=0; i<sizeof luxury/sizeof *luxury; ++i)
        if (!strncasecmp(name,luxury[i],strlen(luxury[i]))) return FMV_VOLANT2;
    for (unsigned i=0; i<sizeof standard/sizeof *standard; ++i)
        if (!strncasecmp(name,standard[i],strlen(standard[i]))) return VOLANT;
    return FMV_VOLANT;
}

// Only the single static mesh, one LOD and diffuse materials used by
// the three cockpit props. Keep all game data in the installed archives.
typedef struct { float p[3], normal[3], uv[2]; } WheelVertex;
typedef struct {
    WheelVertex vertices[512];
    uint16_t indices[3*640];
    unsigned nv, ni;
} WheelMesh;

static inline unsigned wheel_u16(const uint8_t *b) { return b[0] | (unsigned)b[1]<<8; }

static inline int wheel_decode(WheelMesh *mesh, const uint8_t *data, size_t size,
                               const char *paint) {
    if (size<16 || memcmp(data,"4DS",4) || wheel_u16(data+4)!=29) return 0;
    unsigned materials=wheel_u16(data+14), painted=0;
    if (!materials || materials>2) return 0;
    size_t p=16;
    for (unsigned i=1; i<=materials; ++i) {
        if (size-p<45) return 0;
        unsigned len=data[p+44];
        p+=45;
        if (size-p<len) return 0;
        if (len==strlen(paint) && !strncasecmp((const char*)data+p,paint,len)) painted=i;
        p+=len;
    }
    // Object count, visual type, mesh type, render flags, parent, TRS, flags.
    if (!painted || size-p<50 || wheel_u16(data+p)!=1 || data[p+2]!=1 ||
        data[p+3]!=0 || wheel_u16(data+p+6)!=0) return 0;
    unsigned name=data[p+49];
    p+=50;
    if (size-p<name+10 || data[p+name]!=0) return 0; // no properties
    p+=name;
    if (wheel_u16(data+p+1)!=0 || data[p+3]!=1) return 0; // no instance, one LOD
    unsigned nv=wheel_u16(data+p+8);
    p+=10;
    if (!nv || nv>sizeof mesh->vertices/sizeof *mesh->vertices ||
        size-p<nv*sizeof(WheelVertex)+1) return 0;
    mesh->nv=nv;
    mesh->ni=0;
    memcpy(mesh->vertices,data+p,nv*sizeof(WheelVertex));
    p+=nv*sizeof(WheelVertex);

    // The three props have different origins along the steering shaft.
    // The outermost rim vertex gives both the radius and rim plane.
    float radius=0, z=0;
    for (unsigned i=0; i<nv; ++i) {
        WheelVertex *v=&mesh->vertices[i];
        for (int j=0; j<3; ++j)
            if (!(fabsf(v->p[j])<1 && fabsf(v->normal[j])<2)) return 0;
        if (!(fabsf(v->uv[0])<4 && fabsf(v->uv[1])<4)) return 0;
        float r=hypotf(v->p[0],v->p[1]);
        if (r>radius) { radius=r; z=v->p[2]; }
    }
    if (radius<.14f || radius>.23f) return 0;
    unsigned groups=data[p++];
    for (unsigned i=0; i<groups; ++i) {
        if (size-p<4) return 0;
        unsigned faces=wheel_u16(data+p);
        p+=2;
        if (size-p<6*faces+2) return 0;
        unsigned mat=wheel_u16(data+p+6*faces);
        if (mat==painted) {
            for (unsigned j=0; j<faces; ++j) {
                uint16_t tri[3];
                memcpy(tri,data+p+6*j,sizeof tri);
                int shaft=0;
                for (int k=0; k<3; ++k) {
                    if (tri[k]>=nv) return 0;
                    if (mesh->vertices[tri[k]].p[2]-z>.10f) shaft=1;
                }
                // Keep the car's own column. FMVvolant shares a material
                // between the wheel and the long shaft, the others do not.
                if (shaft) continue;
                if (mesh->ni+3>sizeof mesh->indices/sizeof *mesh->indices) return 0;
                memcpy(mesh->indices+mesh->ni,tri,sizeof tri);
                mesh->ni+=3;
            }
        }
        p+=6*faces+2;
    }
    for (unsigned i=0; i<nv; ++i) {
        float *pos=mesh->vertices[i].p;
        pos[2]-=z;
        for (int j=0; j<3; ++j) pos[j]/=radius;
    }
    return mesh->ni>0;
}
