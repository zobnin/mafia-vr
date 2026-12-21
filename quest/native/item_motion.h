#pragma once

#include <string.h>
#include "view_math.h"

// Game 1.2, G_Human + 0x1e8 (item class) and + 0x40c (action).
enum { ITEM_THROWABLE = 4, ITEM_KNUCKLES = 5, ITEM_BLADE = 6, ITEM_BAT = 7,
       ACTION_THROW = 4, ACTION_SWING = 5 };
enum SwingPhase { SWING_READY, SWING_BLOCKED, SWING_RECOVERY };

static inline int swing_item(int kind) {
    return kind==ITEM_BLADE || kind==ITEM_BAT;
}

static inline enum SwingPhase swing_phase(uint32_t action, unsigned clip, int32_t upperBody) {
    // Action 5 also plays the landing pose. Only melee clips
    // (0x583b1c..0x583e7f) accept a follow-up or move the held item.
    if (action==ACTION_SWING)
        return clip>=0xa9 && clip<=0xc3 ? SWING_RECOVERY : SWING_BLOCKED;
    if (action!=1 && action!=2 && action!=9) return SWING_BLOCKED;
    // Walking attacks play on the upper body without changing action.
    return upperBody>=0 ? SWING_RECOVERY : SWING_READY;
}

typedef struct {
    float delta[3], dt;
} SwingStep;

typedef struct {
    float last[3], pulse, cooldown, pending;
    int kind, sampled, physical, armed, count;
    SwingStep steps[10];  // 80 ms at up to 120 Hz
} Swing;

// Measure speed along the stroke, in metres per second. A gesture can
// start or end partway through a frame. Exclude slow boundary samples
// from the speed estimate only at the start or end of a movement.
static inline int fast_swing(const Swing *s, int count, const float sum[3], float duration) {
    const float minSpeed=3.34f, minTravel=.125f;
    float distance=sqrtf(dot3(sum,sum));
    if (distance+1.e-6f<minTravel) return 0;
    int samples=count;
    float travel=distance, time=duration;
    for (int i=0;i<count;i++) {
        const SwingStep *step=&s->steps[i];
        float along=dot3(sum,step->delta)/distance;
        // One tracking jump is not a swing, even with a little drift.
        if (along>.8f*distance) return 0;
        int boundary=i==0;
        if (i==count-1 && count<s->count) {
            // A slow approach followed by a short flick is not an
            // incomplete first frame. Keep the approach in the average.
            const SwingStep *prior=&s->steps[count];
            boundary=dot3(sum,prior->delta)<.85f*distance*prior->dt;
        }
        if (boundary && along<minSpeed*step->dt) {
            if (along<=0) return 0;
            travel-=along;
            time-=step->dt;
            samples--;
        }
    }
    if (distance>=minSpeed*duration) return 1;
    if (samples<1 || travel<minSpeed*time) return 0;
    // Allow one frame of sampling error. For two partial frames require
    // at least two complete samples covering most of the displacement.
    float frameTime=fmaxf(s->steps[0].dt,s->steps[count-1].dt);
    return duration<=distance/minSpeed+frameTime || (samples>=2 && travel>=.75f*distance);
}

// Only controller displacement counts. Wrist rotation and small
// back-and-forth movements must not accumulate into a swing.
static inline int swing_stroke(const Swing *s, const float *back) {
    const float window=back ? .080f : .085f;
    float sum[3]={0}, time=0;
    for (int n=0;n<s->count;n++) {
        const SwingStep *step=&s->steps[n];
        time+=step->dt;
        if (time>window) break;
        for (int i=0;i<3;i++) sum[i]+=step->delta[i];
        if (!n) continue;
        if (!back) {
            if (fast_swing(s,n+1,sum,time)) return 1;
            continue;
        }
        float distance=sqrtf(dot3(sum,sum));
        float travel=-dot3(sum,back);
        if (travel<.55f*distance || travel<fmaxf(.060f,1.15f*time)) continue;
        // Both endpoints must contribute to the forward punch.
        if (dot3(sum,step->delta) > step->dt*distance &&
            dot3(sum,s->steps[0].delta) > s->steps[0].dt*distance) return 1;
    }
    return 0;
}

// A punch needs forward travel. A swing can move in any direction.
static inline int swing_input(Swing *s, int kind, const XrPosef *pose, XrQuaternionf view,
                              float dt, enum SwingPhase phase, int button) {
    if (kind != s->kind) *s = (Swing){.kind=kind};
    int punch = kind==ITEM_KNUCKLES;
    if (!punch && !swing_item(kind)) return 0;
    if (!pose || !(dt>0 && dt<.08f) || phase==SWING_BLOCKED || button) {
        // Keep following the controller during a gesture already in play.
        *s = (Swing){.kind=kind,.physical=s->physical && phase!=SWING_READY};
        return 0;
    }

    float hand[]={pose->position.x,pose->position.y,pose->position.z};
    SwingStep step={.dt=dt};
    for (int i=0;i<3;i++) {
        step.delta[i]=hand[i]-s->last[i];
        s->last[i]=hand[i];
    }
    if (!s->sampled) {
        s->sampled=1;
        if (phase==SWING_READY) s->physical=0;
        return 0;
    }
    float speed=sqrtf(dot3(step.delta,step.delta))/dt;
    if (!isfinite(speed) || speed>12.f) {
        *s=(Swing){.kind=kind,.physical=s->physical && phase!=SWING_READY};
        return 0;
    }
    int reversal=s->count && speed>.6f && dot3(step.delta,s->steps[0].delta)<0;
    if (s->count<(int)(sizeof s->steps / sizeof s->steps[0])) s->count++;
    memmove(s->steps+1,s->steps,(s->count-1)*sizeof step);
    s->steps[0]=step;
    s->cooldown=fmaxf(0,s->cooldown-dt);
    s->pending=fmaxf(0,s->pending-dt);
    s->pulse=fmaxf(0,s->pulse-dt);
    // Rearm during the game's animation, including on a change of
    // direction. Never require another stationary pause after it ends.
    if (speed<.85f || reversal) s->armed=1;
    if (phase==SWING_RECOVERY) s->pulse=0;
    if (s->pulse>0) return 1;
    if (s->cooldown>0) return 0;
    if (phase==SWING_READY) s->physical=0;

    if (s->pending<=0) {
        if (!s->armed) return 0;
        float a[3][3];
        if (punch) axes(view,a);
        if (!swing_stroke(s,punch ? a[2] : NULL)) return 0;
        s->armed=0;
        // Keep just one fresh follow-up, only during a melee attack.
        if (phase==SWING_RECOVERY) s->pending=.20f;
    }
    if (phase!=SWING_READY) return 0;
    s->pending=0;
    // The game starts each attack on release. Two frames at 72 Hz
    // leave room for the last swing without lengthening the queue.
    s->pulse=punch ? .035f : .025f;
    s->cooldown=punch ? .22f : .32f;
    s->physical=1;
    return 1;
}

// Knuckles have no native animation until release. Raise them while
// the trigger is down, then blend from here into the game's punch.
static inline void punch_ready(float pose[16], const float view[16], float weight) {
    float c=cosf(.10f*weight), s=sinf(.10f*weight);
    for (int i=0;i<3;i++) {
        pose[12+i] += weight*(.025f*view[i]+.07f*view[4+i]-.045f*view[8+i]);
        float right=pose[i], up=pose[4+i];
        pose[i] = c*right-s*up;
        pose[4+i] = c*up+s*right;
    }
}

// Column-major LS3D rotation. Choose a large component even for a half
// turn, where recovering the axis from the trace alone is unstable.
static inline XrQuaternionf item_rotation(const float m[16]) {
    float trace=m[0]+m[5]+m[10];
    if (trace>0) {
        float s=2.f*sqrtf(1.f+trace);
        return (XrQuaternionf){(m[6]-m[9])/s,(m[8]-m[2])/s,(m[1]-m[4])/s,.25f*s};
    }
    int i=m[0]>m[5] ? 0 : 1;
    if (m[10]>m[5*i]) i=2;
    int j=(i+1)%3, k=(i+2)%3;
    float s=2.f*sqrtf(1.f+2.f*m[5*i]-trace);
    float v[3];
    v[i]=.25f*s;
    v[j]=(m[4*i+j]+m[4*j+i])/s;
    v[k]=(m[4*i+k]+m[4*k+i])/s;
    return (XrQuaternionf){v[0],v[1],v[2],(m[4*j+k]-m[4*k+j])/s};
}

// Play the original melee transform at game speed. Move the entire arc
// forward in actor space to keep the windup in both eyes. The native
// punch already reaches eye level so it doesn't need the bat's lift.
static inline void melee_pose(float pose[16], const float actor[16], const float item[16],
                              int kind, float weight) {
    if (weight<=0) return;
    float t=weight*weight*(3.f-2.f*weight);
    float lift=kind==ITEM_KNUCKLES ? 0 : .26f;
    float forward=kind==ITEM_KNUCKLES ? .24f : .52f;
    for (int i=0;i<3;i++) {
        float grip=item[12+i]+lift*actor[4+i]+forward*actor[8+i];
        pose[12+i]=(1.f-t)*pose[12+i]+t*grip;
    }
    if (weight>=1) {
        for (int i=0;i<12;i++) pose[i]=item[i];
        return;
    }
    // Interpolating the matrix columns directly would shrink the item
    // and could collapse it completely between opposite orientations.
    XrQuaternionf a=item_rotation(pose), b=item_rotation(item);
    float u=1.f-t;
    if (a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w<0) t=-t;
    float x=u*a.x+t*b.x, y=u*a.y+t*b.y, z=u*a.z+t*b.z, w=u*a.w+t*b.w;
    float n=1.f/sqrtf(x*x+y*y+z*z+w*w);
    float r[3][3];
    axes((XrQuaternionf){x*n,y*n,z*n,w*n},r);
    for (int i=0;i<3;i++) for (int j=0;j<3;j++) pose[4*i+j]=r[i][j];
}

// Apply a shorter version of the animated throw in controller space.
static inline void throw_arc(float pose[16], const float actor[16], const float item[16],
                             float weight) {
    float d[3];
    for (int i=0;i<3;i++) d[i] = item[12+i]-actor[12+i];
    float x = fmaxf(-.65f,fminf(.65f,dot3(d,actor)-.23f))*weight;
    float y = fmaxf(0,fminf(.90f,dot3(d,actor+4)-.90f))*weight;
    float z = fmaxf(-.55f,fminf(.60f,dot3(d,actor+8)))*weight;
    float forward = fmaxf(0,z);
    float pitch = .64f*z-.08f*y;
    // The original windup reaches behind the shoulder. Tuck the bottle
    // slightly inward so it remains visible in the left eye as well.
    float side = -.135f*x;
    float lift = .125f*y+.22f*forward;
    float depth = .07f*z+.26f*forward;
    float cp=cosf(pitch), sp=sinf(pitch);
    for (int i=0;i<3;i++) {
        float right=pose[i], up=pose[4+i], front=pose[8+i];
        pose[12+i] += side*right + lift*up + depth*front;
        pose[4+i] = cp*up+sp*front;
        pose[8+i] = cp*front-sp*up;
    }
}
