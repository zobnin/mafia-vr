// Build the first-person surface from the game's lit vertices. The original
// index/vertex buffers also serve other views and must never be edited.
#include <math.h>
#include "body_mesh.h"
#include "skin.h"

int body_cut(BodyCut *cut,uint32_t skin,uint32_t vb,unsigned base,unsigned count) {
    if (!skin) return 0;
    unsigned level=MEM32(skin+0x20c);
    if (level>=8) return 0;
    uint32_t lod=MEM32(skin+0x1e4+4*level);
    // A shared LS3D buffer can contain several actors. Require this exact
    // suballocation, including its first vertex and full LOD range.
    if (!lod || MEM32(lod+0x14)!=vb || MEM32(lod+0x18)!=base) return 0;
    uint32_t mesh=MEM32(skin+0x1e0), data=MEM32(lod+0x30);
    if (!mesh || !data || !count || count>BODY_VERTICES) return 0;
    uint32_t shape=MEM32(mesh+0xc+4*level), bones=MEM32(data+8);
    uint32_t joints=MEM32(skin+0x220), total=MEM32(skin+0x21c);
    if (!shape || !bones || !joints || total>64 || MEM32(shape+8)!=count) return 0;

    // The skinning pass (0x10055394) emits rigid then blended vertices
    // per joint. The final unweighted vertices belong to the model root.
    *cut=(BodyCut){0};
    unsigned first=0;
    for (unsigned i=0;i<total;++i) {
        uint32_t joint=MEM32(joints+i*4), block=bones+i*0x68;
        unsigned rigid=MEM32(block+0x40), blend=MEM32(block+0x44);
        if (rigid>count-first || blend>count-first-rigid) return 0;
        unsigned end=first+rigid+blend;
        const char *name=joint_name(skin,joint);
        if (!strcmp(name,"neck")) {
            cut->neck=first;
            cut->neckEnd=end;
        } else if (!strcmp(name,"back3")) {
            cut->chest=first;
            cut->chestEnd=end;
            memcpy(cut->top,hle_ptr(joint+0x1c4),sizeof cut->top);
        } else if (!strcmp(name,"back1") || !strcmp(name,"back2")) {
            int k=name[4]-'1';
            cut->waist[k]=first;
            cut->waistEnd[k]=end;
        }
        first=end;
    }
    return cut->neckEnd>cut->neck && cut->chestEnd>cut->chest;
}

typedef struct {
    float p[3];
    uint8_t color[4];
} Lit;

static Lit *vertex(BodySurface *out,unsigned stride,unsigned i) {
    return (Lit *)(out->vertex+i*stride);
}

// Lower the raised collar around the neck, tapering to the original
// jacket below the lapels. Work in the moving chest frame, not world Y.
static void tailor(Lit *v,const float *top) {
    float height=0, depth=0;
    for (int k=0;k<3;++k) {
        height+=(v->p[k]-top[12+k])*top[4+k];
        depth+=(v->p[k]-top[12+k])*top[8+k];
    }
    float drop=.34f*fmaxf(0,height+.035f);
    float inset=(.25f+3.f*fmaxf(0,height))*fmaxf(0,depth);
    for (int k=0;k<3;++k) v->p[k]-=top[4+k]*drop+top[8+k]*inset;
}

// A seated player can move well below the original recenter height.
// Taper the front of the coat away from the near plane around eye level.
// Leave the belt, limbs and the floor anchors where the pose put them.
static void clearance(Lit *v,const BodyCut *cut) {
    float below=cut->eyeY-v->p[1];
    float limit=cut->eyeZ-.085f+.32f*fmaxf(0,below-.09f);
    v->p[2]=fminf(v->p[2],limit);
}

// For each edge left by removing a neck triangle, turn the cloth inward
// and close the bottom. Use the same centre even across material seams.
// The lining has its own lighting and UVs, separate from the jacket.
static int lining(BodySurface *out,unsigned stride,const float *top,unsigned a,unsigned b) {
    if (out->used+5>BODY_VERTICES || out->count+9>BODY_INDICES) return 0;
    unsigned u=out->used;
    out->used+=5;
    const Lit *edge[2]={vertex(out,stride,a),vertex(out,stride,b)};
    for (unsigned i=0;i<5;++i) {
        Lit *v=vertex(out,stride,u+i);
        const Lit *rim=edge[i%2];
        memcpy(v,rim,stride);
        float depth=i<2 ? 0 : i<4 ? .36f : 1;
        for (int k=0;k<3;++k) {
            float bottom=top[12+k]+.025f*top[8+k]-.018f*top[4+k];
            v->p[k]=i==4 ? bottom : rim->p[k]+depth*(bottom-rim->p[k])-
                                    (i>=2 ? .012f*top[4+k] : 0);
            v->color[k]=rim->color[k]>>(i<2 ? 1 : i<4 ? 3 : 5);
        }
        // Do not interpolate across the face atlas on the inside.
        memcpy((uint8_t *)v+16,(const uint8_t *)edge[0]+16,stride-16);
    }
    uint16_t faces[]={u,u+1,u+2, u+2,u+1,u+3, u+2,u+3,u+4};
    memcpy(out->index+out->count,faces,sizeof faces);
    out->count+=9;
    return 1;
}

int body_surface(BodySurface *out,const BodyCut *cut,const void *vertices,
                 unsigned stride,unsigned count,const uint16_t *indices,unsigned n) {
    if ((stride!=24 && stride!=32) || count>BODY_VERTICES || n>BODY_INDICES || n%3 ||
        cut->chest>=cut->chestEnd || cut->neck>=cut->neckEnd ||
        cut->chestEnd>count || cut->neckEnd>count) return 0;
    uint16_t map[BODY_VERTICES];
    memset(map,0xff,count*sizeof *map);
    out->used=out->count=0;
    for (unsigned i=0;i<n;i+=3) {
        unsigned neck=0, tip=0;
        for (unsigned k=0;k<3;++k) {
            unsigned j=indices[i+k];
            if (j>=count) return 0;
            if (j>=cut->neck && j<cut->neckEnd) { ++neck; tip=k; }
        }
        if (neck>=2) continue;
        unsigned corners[3];
        for (unsigned k=0;k<3-neck;++k) {
            unsigned j=indices[i+(neck ? (tip+1+k)%3 : k)];
            if (map[j]==UINT16_MAX) {
                if (out->used==BODY_VERTICES) return 0;
                map[j]=out->used++;
                Lit *v=vertex(out,stride,map[j]);
                memcpy(v,(const uint8_t *)vertices+j*stride,stride);
                if (j>=cut->chest && j<cut->chestEnd) {
                    tailor(v,cut->top);
                    clearance(v,cut);
                } else if ((j>=cut->waist[0] && j<cut->waistEnd[0]) ||
                           (j>=cut->waist[1] && j<cut->waistEnd[1])) {
                    clearance(v,cut);
                }
            }
            corners[k]=map[j];
        }
        if (neck) {
            if (!lining(out,stride,cut->top,corners[0],corners[1])) return 0;
        } else {
            if (out->count+3>BODY_INDICES) return 0;
            for (int k=0;k<3;++k) out->index[out->count++]=corners[k];
        }
    }
    return 1;
}
