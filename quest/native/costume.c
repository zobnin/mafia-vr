#include "costume.h"
#include <math.h>
#include <string.h>
#include <strings.h>

_Static_assert(sizeof(CostumePoint)==32 && sizeof(CostumeLit)==24,"4DS and D3D8 vertex layouts");

// Check the whole LOD and the exact neck range, not the mission or the
// name of the player entity. Keep outfits without a matching high model.
enum Outfit costume_match(unsigned count,const BodyCut *source) {
    static const struct { unsigned count, neck, end; enum Outfit id; } variants[]={
        {778,364,552,SUIT}, {845,365,619,SUIT}, {829,365,603,HAT},
        {895,688,887,COAT}, {945,688,937,COAT},
        {862,355,599,TAXI}, {852,345,589,WORK},
        {1088,304,789,SUIT}, {1210,304,911,HAT}, {1225,595,1217,COAT}
    };
    for (unsigned i=0;i<sizeof variants/sizeof *variants;++i)
        if (count==variants[i].count && source->neck==variants[i].neck && source->neckEnd==variants[i].end)
            return variants[i].id;
    return ORIGINAL;
}

typedef struct { const uint8_t *p; size_t left; } Reader;
static const uint8_t *take(Reader *r,size_t n) {
    if (n>r->left) return NULL;
    const uint8_t *p=r->p;
    r->p+=n;
    r->left-=n;
    return p;
}
static unsigned u16(const uint8_t *p) { return p[0]+256u*p[1]; }
static uint32_t u32(const uint8_t *p) { return u16(p)|(u16(p+2)<<16); }

static int materials(Costume *m,Reader *r) {
    const uint8_t *header=take(r,16);
    if (!header || memcmp(header,"4DS\0",4) || u16(header+4)!=29) return 0;
    m->materials=u16(header+14);
    if (!m->materials || m->materials>COSTUME_TEXTURES) return 0;
    for (unsigned i=0;i<m->materials;++i) {
        const uint8_t *mat=take(r,45);
        if (!mat || (u32(mat)!=0x40001 && u32(mat)!=0x40048001)) return 0;
        unsigned n=mat[44];
        const uint8_t *name=take(r,n);
        if (!name || n<5 || n>=sizeof m->paint[i] || strncasecmp((const char *)name+n-4,".bmp",4)) return 0;
        for (unsigned j=0;j<n;++j)
            if (!name[j] || name[j]=='/' || name[j]=='\\' || name[j]==':') return 0;
        memcpy(m->paint[i],name,n);
        if (u32(mat)&0x40000000) { // separate eye opacity map in A2
            const uint8_t *len=take(r,1);
            if (!len || !take(r,*len)) return 0;
        }
    }
    return 1;
}

// The single mesh can be preceded by helper frames (coat), and the eye
// and facial morph tracks between it and the hands vary by game edition.
static int visual(Reader *r,unsigned type,const char *name,const char *property) {
    size_t n=strlen(name), k=strlen(property);
    for (size_t i=47;i+2+n+k<=r->left;++i) {
        const uint8_t *p=r->p+i;
        if (*p!=n || memcmp(p+1,name,n) || p[-47]!=1 || p[-46]!=type ||
            p[n+1]<k || memcmp(p+n+2,property,k)) continue;
        return take(r,i+n+2+p[n+1])!=NULL;
    }
    return 0;
}

static int valid_point(const CostumePoint *v) {
    for (unsigned j=0;j<3;++j)
        if (!(fabsf(v->p[j])<3 && fabsf(v->normal[j])<2)) return 0;
    return fabsf(v->uv[0])<8 && fabsf(v->uv[1])<8;
}

static int mesh(Costume *m,Reader *r,unsigned expected) {
    const uint8_t *header=take(r,9);
    if (!header || u16(header) || header[2]!=1 || u16(header+7)!=expected ||
        expected>BODY_VERTICES-m->count) return 0;
    const uint8_t *points=take(r,expected*sizeof(CostumePoint)), *groups=take(r,1);
    if (!points || !groups || !*groups || *groups>COSTUME_GROUPS-m->groups) return 0;
    memcpy(m->bind+m->count,points,expected*sizeof(CostumePoint));
    for (unsigned i=0;i<expected;++i) if (!valid_point(&m->bind[m->count+i])) return 0;
    for (unsigned i=0;i<*groups;++i) {
        const uint8_t *faces=take(r,2);
        if (!faces) return 0;
        unsigned n=3*u16(faces);
        const uint8_t *ix=take(r,n*2), *mat=take(r,2);
        if (!ix || !mat || !n || n>BODY_INDICES-m->indices || !u16(mat) || u16(mat)>m->materials) return 0;
        m->group[m->groups++]=(CostumeGroup){m->indices,n,u16(mat)-1};
        for (unsigned j=0;j<n;++j) {
            unsigned v=u16(ix+2*j);
            if (v>=expected) return 0;
            m->index[m->indices++]=m->count+v;
        }
    }
    m->count+=expected;
    return 1;
}

static int skeleton(Costume *m,Reader *r,int coat) {
    static const uint8_t order[2][BODY_JOINTS]={
        {0,1,2,7,8,9,10,14,15,16,17,3,4,5,6,11,12,13},
        {4,5,6,11,12,13,0,1,2,7,8,9,10,14,15,16,17,3}
    };
    const uint8_t *header=take(r,29);
    if (!header || *header!=BODY_JOINTS || u32(header+1)>m->count) return 0;
    unsigned first=0;
    for (unsigned i=0;i<BODY_JOINTS;++i) {
        const uint8_t *record=take(r,100);
        if (!record) return 0;
        unsigned rigid=u32(record+64), blend=u32(record+68), parent=u32(record+72);
        if (rigid>m->count-first || blend>m->count-first-rigid || parent>i) return 0;
        CostumeBone *b=&m->bone[order[coat][i]];
        b->parent=parent ? order[coat][parent-1] : BODY_JOINTS;
        b->first=first;
        b->end=first+rigid+blend;
        memcpy(b->inverse,record,64);
        for (int k=0;k<16;++k) if (!(fabsf(b->inverse[k])<4)) return 0;
        const uint8_t *w=take(r,blend*4);
        if (!w) return 0;
        for (unsigned j=0;j<rigid;++j) m->weight[first+j]=1;
        memcpy(m->weight+first+rigid,w,blend*4);
        for (unsigned j=first+rigid;j<b->end;++j)
            if (!(m->weight[j]>=0 && m->weight[j]<=1)) return 0;
        first=b->end;
    }
    m->cut.neck=m->bone[NECK].first;
    m->cut.neckEnd=m->bone[NECK].end;
    m->cut.chest=m->bone[BACK3].first;
    m->cut.chestEnd=m->bone[BACK3].end;
    for (int k=0;k<2;++k) {
        m->cut.waist[k]=m->bone[k].first;
        m->cut.waistEnd[k]=m->bone[k].end;
    }
    return first+u32(header+1)==m->count && m->cut.chest<m->cut.chestEnd &&
           m->cut.neck<m->cut.neckEnd;
}

static int hand_mesh(Costume *m,Reader *r,unsigned side) {
    m->hand[side]=m->count;
    if (!visual(r,5,side ? "Rhand" : "Lhand","MRPH") || !mesh(m,r,HAND_POINTS)) return 0;
    if (strcasecmp(m->paint[m->group[m->groups-1].material],"RUKAHIGH.BMP")) return 0;
    const uint8_t *header=take(r,5);
    if (!header || header[0]!=HAND_SHAPES || header[1]!=1 || header[2]!=1) return 0;
    unsigned moved=u16(header+3);
    if (!moved || moved>HAND_POINTS) return 0;
    const uint8_t *samples=take(r,moved*HAND_SHAPES*24), *list=take(r,1+moved*2);
    if (!samples || !list || *list!=1) return 0;
    for (unsigned i=0;i<HAND_POINTS;++i)
        for (int k=0;k<HAND_SHAPES;++k) m->shape[side][i][k]=m->bind[m->hand[side]+i];
    // Keyframes are interleaved per moving vertex. Cuff vertices not in
    // the list must stay fixed at the sleeve through all four shapes.
    for (unsigned i=0;i<moved;++i) {
        unsigned v=u16(list+1+2*i);
        if (v>=HAND_POINTS || (i && v<=u16(list+2*i-1))) return 0;
        for (int k=0;k<HAND_SHAPES;++k) {
            CostumePoint *p=&m->shape[side][v][k];
            memcpy(p,samples+(i*HAND_SHAPES+k)*24,24);
            if (!valid_point(p)) return 0;
        }
    }
    return 1;
}

int costume_decode(Costume *m,enum Outfit outfit,const void *bytes,size_t size) {
    static const unsigned count[OUTFITS]={0,1088,1210,1225,993,993};
    Reader r={bytes,size};
    memset(m,0,sizeof *m);
    if (outfit<=ORIGINAL || outfit>=OUTFITS || !bytes || !materials(m,&r) ||
        !visual(&r,3,"base","SNGMRPH") || !mesh(m,&r,count[outfit]) ||
        !skeleton(m,&r,outfit==COAT) || !hand_mesh(m,&r,1) || !hand_mesh(m,&r,0)) return 0;
    // The invisible face and eyes need no texture upload. Leave the
    // mixed neckline triangles for the same lining pass as the stock suit.
    unsigned groups=0;
    for (unsigned i=0;i<m->groups;++i) {
        CostumeGroup g=m->group[i];
        unsigned kept=0, seam=0;
        for (unsigned j=g.first;j<g.first+g.count;j+=3) {
            int neck=0;
            for (int k=0;k<3;++k) {
                unsigned v=m->index[j+k];
                neck+=v>=m->cut.neck && v<m->cut.neckEnd;
            }
            kept+=neck==0;
            seam+=neck==1;
        }
        // Each seam edge adds five private vertices and three triangles
        // in body_surface. Reject an oversized group before drawing any.
        if (m->count+5*seam>BODY_VERTICES || 3*kept+9*seam>BODY_INDICES) return 0;
        if (kept || seam) m->group[groups++]=g;
    }
    m->groups=groups;
    return groups>2;
}

static float axis(const float *matrix,const float *v,int k) {
    return matrix[k]*v[0]+matrix[4+k]*v[1]+matrix[8+k]*v[2];
}

static void light_vertex(CostumeLit *out,const CostumePoint *v,const float *a,
                         const float *b,float w,const float *light) {
    float up=axis(a,v->normal,1);
    if (w<1) up+=(1-w)*(axis(b,v->normal,1)-up);
    float shade=.96f+.20f*up;
    for (int k=0;k<3;++k) {
        float p=axis(a,v->p,k)+a[12+k];
        if (w<1) p+=(1-w)*(axis(b,v->p,k)+b[12+k]-p);
        out->p[k]=p;
        out->color[k]=(uint8_t)fminf(255,fmaxf(0,light[k]*shade));
    }
    out->color[3]=255;
    memcpy(out->uv,v->uv,sizeof out->uv);
}

static CostumePoint finger(const CostumePoint *shape,BodyHand hand) {
    // Both hands use the same local Z. Select the two distal index
    // segments in the open pose, including duplicates at UV seams.
    const float *open=shape[1].p;
    int index=fabsf(open[0])>.135f && open[2]>.023f;
    float t=3*fminf(1,fmaxf(0,index ? hand.trigger : hand.grip));
    static const int keys[]={1,3,0,2}; // open, relaxed, bent, closed
    int i=t>=2 ? 2 : (int)t;
    t-=i;
    CostumePoint point=shape[keys[i]];
    const CostumePoint *next=&shape[keys[i+1]];
    for (int k=0;k<3;++k) {
        point.p[k]+=t*(next->p[k]-point.p[k]);
        point.normal[k]+=t*(next->normal[k]-point.normal[k]);
        point.p[k]*=.951837f; // Rhand/Lhand local scale under the wrist
    }
    return point;
}

void costume_pose(CostumeLit *out,const Costume *m,const BodyPose *pose,
                  const BodyHand hands[2],const float light[3]) {
    // Compose each inverse bind with the solved VR joint in pelvis
    // space. The root is identity, including the loose hem on the coat.
    float skin[BODY_JOINTS+1][16]={[BODY_JOINTS]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    for (unsigned j=0;j<BODY_JOINTS;++j) {
        const float *a=pose->posed[j], *inv=m->bone[j].inverse;
        // In all five cutscene meshes the elbow block contains just
        // the two nearby rings at the bend. Blending the two bone
        // matrices here crushes the inside of the fold. Use a single
        // frame for both rings and let the long faces from there to
        // the cuff carry the twist. The hand has its own mesh below.
        if (j==LEFT+ELBOW || j==RIGHT+ELBOW) a=pose->crease[j==RIGHT+ELBOW];
        if (j==LEFT+HAND || j==RIGHT+HAND) a=pose->cuff[j==RIGHT+HAND];
        for (int col=0;col<16;col+=4)
            for (int k=0;k<3;++k)
                skin[j][col+k]=axis(a,inv+col,k)+(col==12 ? a[12+k] : 0);
    }
    unsigned end=0;
    for (unsigned j=0;j<BODY_JOINTS;++j) {
        const CostumeBone *b=&m->bone[j];
        if (b->end>end) end=b->end;
        if (j==NECK) continue; // stripped by body_surface before submission
        int sleeve=j==LEFT+ELBOW || j==RIGHT+ELBOW || j==LEFT+HAND || j==RIGHT+HAND;
        for (unsigned i=b->first;i<b->end;++i)
            light_vertex(&out[i],&m->bind[i],skin[j],skin[b->parent],sleeve ? 1 : m->weight[i],light);
    }
    for (unsigned i=end;i<m->hand[1];++i)
        light_vertex(&out[i],&m->bind[i],skin[BODY_JOINTS],NULL,1,light);
    for (int side=0;side<2;++side) {
        const float *wrist=pose->posed[(side ? RIGHT : LEFT)+HAND];
        for (unsigned i=0;i<HAND_POINTS;++i) {
            CostumePoint v=finger(m->shape[side][i],hands[side]);
            light_vertex(&out[m->hand[side]+i],&v,wrist,NULL,1,light);
        }
    }
}
