// Render-only correction for the two Game 1.2 steering animations.
#include <math.h>
#include <string.h>
#include "win32hle.h"
#include "grip.h"

typedef struct { float x,y,z; } Vec;
static Vec vec(const float *p) { return (Vec){p[0],p[1],p[2]}; }
static Vec sub(Vec a, Vec b) { return (Vec){a.x-b.x,a.y-b.y,a.z-b.z}; }
static Vec add(Vec a, Vec b, float s) { return (Vec){a.x+b.x*s,a.y+b.y*s,a.z+b.z*s}; }
static Vec mul(Vec a, float s) { return (Vec){a.x*s,a.y*s,a.z*s}; }
static float dot(Vec a, Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static Vec cross(Vec a, Vec b) {
    return (Vec){a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
static Vec transform(const float *m, Vec v) {
    return add(add(mul(vec(m),v.x),vec(m+4),v.y),vec(m+8),v.z);
}

// LS3D skinning matrices are relative to the animated base visual.
static Vec in_base(const float *base, Vec v) {
    Vec x=vec(base), y=vec(base+4), z=vec(base+8);
    return (Vec){dot(v,x)/dot(x,x),dot(v,y)/dot(y,y),dot(v,z)/dot(z,z)};
}

// Shortest rotation between bone directions. Extend only along the bone
// when a distant rim is outside the reach of a fully straightened arm.
static int align_bone(float *m, Vec from, Vec to) {
    float a=sqrtf(dot(from,from)), b=sqrtf(dot(to,to));
    if (!(a>.05f && b>.05f && b<1.3f*a)) return 0;
    Vec u=mul(from,1/a), v=mul(to,1/b), axis=cross(u,v);
    float c=dot(u,v);
    if (!(c>-.99f)) return 0;
    for (int i=0; i<12; i+=4) {
        Vec p=vec(m+i), q=cross(axis,p);
        Vec r=add(add(p,q,1),cross(axis,q),1/(1+c));
        r=add(r,v,(b/a-1)*dot(p,u));
        memcpy(m+i,&r,sizeof r);
    }
    return 1;
}

// Two-link arm. Keep the shoulder, the animated elbow bend direction
// and the wrist rotation. Soften the transition through full extension.
static int reach(float arm[3][16], Vec delta) {
    Vec s=vec(arm[0]+12), e=vec(arm[1]+12), w=vec(arm[2]+12);
    Vec a=sub(e,s), b=sub(w,e), wrist=add(w,delta,1), d=sub(wrist,s);
    float length=sqrtf(dot(d,d));
    if (!(length>.1f && dot(delta,delta)<.25f*.25f)) return 0;
    d=mul(d,1/length);
    Vec original=sub(w,s);
    if (!(dot(original,original)>.01f)) return 0;
    Vec bend=add(a,original,-dot(a,original)/dot(original,original));
    bend=add(bend,d,-dot(bend,d));
    if (!(dot(bend,bend)>1e-8f)) return 0;
    float along=(dot(a,a)-dot(b,b)+length*length)/(2*length);
    float h2=dot(a,a)-along*along;
    h2=.5f*(h2+hypotf(h2,.0015f));
    Vec elbow=add(add(s,d,along),bend,sqrtf(h2/dot(bend,bend)));
    if (!align_bone(arm[0],a,sub(elbow,s)) || !align_bone(arm[1],b,sub(wrist,elbow))) return 0;
    memcpy(arm[1]+12,&elbow,sizeof elbow);
    memcpy(arm[2]+12,&wrist,sizeof wrist);
    return 1;
}

static int fit_arms(float arms[2][3][16], const float *base, const float *actor,
                    const float *wheel, const float *rim, int racing) {
    Vec x=in_base(base,transform(wheel,vec(rim)));
    Vec y=in_base(base,transform(wheel,vec(rim+4)));
    Vec origin=vec(base+12);
    Vec center=in_base(base,add(sub(vec(wheel+12),origin),transform(wheel,vec(rim+12)),1));
    // Take angles from AutoRidicVolant / FormuleVolant around the
    // approximate centre of each clip. Using the actual hub here can flip
    // a hand across the wheel on a low column (Hot Rod) or a high one.
    Vec hub=racing ? (Vec){0,.99f,.38f} : (Vec){-.006f,1.245f,.482f};
    Vec pivot=in_base(base,add(sub(vec(actor+12),origin),transform(actor,hub),1));
    for (int i=0; i<2; ++i) {
        const float *hand=arms[i][2];
        // Offset from the wrist to the inside of the closed 4DS hand.
        Vec local={i ? .070f : -.070f,-.020f,.012f};
        Vec palm=add(vec(hand+12),transform(hand,local),1);
        Vec radial=sub(palm,pivot);
        float u=dot(radial,x)/dot(x,x), v=dot(radial,y)/dot(y,y);
        float r=hypotf(u,v);
        if (!(r>.2f && r<3.f)) return 0;
        Vec target=add(add(center,x,u/r),y,v/r);
        if (!reach(arms[i],sub(target,palm))) return 0;
    }
    return 1;
}

static int find_arms(DriverGrip *grip, uint32_t skin) {
    uint32_t joints=MEM32(skin+0x220), count=MEM32(skin+0x21c);
    if (!joints || count>64) return 0;
    for (unsigned i=0; i<count; ++i) {
        uint32_t j=MEM32(joints+4*i);
        if (!j || MEM32(j+0x110)!=10 || MEM32(j+0x208)!=skin || !MEM32(j+0x100)) continue;
        const char *name=hle_ptr(MEM32(j+0x100)), *dot=strrchr(name,'.');
        if (dot) name=dot+1;
        if (name[0]!='l' && name[0]!='r') continue;
        uint32_t *arm=grip->joint[name[0]=='r'];
        if (!strcmp(name+1,"_arm")) arm[0]=j;
        if (!strcmp(name+1,"_elbow")) arm[1]=j;
        if (!strcmp(name+1,"_hand")) arm[2]=j;
    }
    for (int i=0; i<2; ++i) {
        uint32_t *j=grip->joint[i];
        if (!j[0] || !j[1] || !j[2] || MEM32(j[2]+0x120)!=j[1] || MEM32(j[1]+0x120)!=j[0])
            return 0;
    }
    return 1;
}

static void apply_pose(const DriverGrip *grip, const float arms[2][3][16]) {
    for (int i=0; i<2; ++i)
        for (int j=0; j<3; ++j)
            memcpy(hle_ptr(grip->joint[i][j]+0x1c4),arms[i][j],sizeof arms[i][j]);
    // 0x10054e70 compares this version with the skinned vertex buffer.
    ++MEM32(grip->skin+0x224);
}

void driver_grip(DriverGrip *grip, uint32_t player, const float actor[16],
                 const float wheel[16], const float rim[16]) {
    // 0x57b087 / 0x57b2bf select normal driving. Leaning out with
    // a weapon uses state 2 and a separate animation.
    unsigned pose=MEM32(player+0x70)&0x1ff;
    if (MEM32(player+0xac) || MEM32(player+0x5e4)!=1 || (pose!=0xf9 && pose!=0xfa)) return;
    uint32_t skin=MEM32(player+0xab4);
    if (!skin || MEM32(skin+0x110)!=1 || !(MEM32(skin+0xac)&0x20)) return;
    uint32_t type=MEM32(skin+0x1d4);
    if ((type!=0x524d4d53 && type!=0x4d474e53) || !find_arms(grip,skin)) return;

    // Resolve all six cached joint matrices before overriding any parent.
    // The skinning loop at 0x100553ac uses the same cache and valid bit.
    uint32_t saved=g_ecx;
    for (int i=0; i<2; ++i) {
        for (int j=0; j<3; ++j) {
            uint32_t joint=grip->joint[i][j];
            if (!(MEM32(joint+0x204)&0x10)) {
                g_ecx=joint;
                hle_call_guest(0x10056ba0,0,NULL);
                g_ecx=saved;
                if (!(MEM32(joint+0x204)&0x10)) return;
            }
            memcpy(grip->saved[i][j],hle_ptr(joint+0x1c4),sizeof grip->saved[i][j]);
        }
    }
    float arms[2][3][16];
    memcpy(arms,grip->saved,sizeof arms);
    if (!fit_arms(arms,hle_ptr(skin+0x10),actor,wheel,rim,pose==0xfa)) return;
    grip->skin=skin;
    apply_pose(grip,arms);
}

void restore_grip(const DriverGrip *grip) {
    if (grip->skin) apply_pose(grip,grip->saved);
}
