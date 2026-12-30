#pragma once

#include <string.h>
#include "view_math.h"

// Game 1.2, G_Human + 0x1e8 (item class) and + 0x40c (action).
enum { ITEM_FISTS = 0, ITEM_THROWABLE = 4, ITEM_KNUCKLES = 5, ITEM_BLADE = 6, ITEM_BAT = 7,
       ACTION_THROW = 4, ACTION_SWING = 5 };
enum SwingPhase { SWING_READY, SWING_BLOCKED, SWING_RECOVERY };

static inline int punch_item(int kind) {
    return kind==ITEM_FISTS || kind==ITEM_KNUCKLES;
}

static inline int swing_item(int kind) {
    return kind==ITEM_BLADE || kind==ITEM_BAT;
}

// Class 7 shares a handle pitched 30 degrees up from model +Z.
// The long axis of the opening in the curled hand is about 79 degrees.
// Move the handle into that opening, keeping the wrist on the Touch pose.
// Apply this same transform to the mesh and to every recorded hit marker.
static inline void bat_pose(float model[16],const float palm[16]) {
    const float c=.656059f,s=.754710f; // 49 degrees
    memcpy(model,palm,16*sizeof(float));
    for (int i=0;i<3;++i) {
        model[4+i]=c*palm[4+i]-s*palm[8+i];
        model[8+i]=s*palm[4+i]+c*palm[8+i];
        model[12+i]+=-.010f*palm[i]+.015f*palm[8+i];
    }
}

// 2boxer.4ds over the curled fingers of the cutscene hand. The original
// model is wider than the fist. Scale around its socket, in palm space.
static inline void knuckle_pose(float model[16],const float palm[16]) {
    const float c=.98768834f,s=.15643447f; // 9 degrees
    memcpy(model,palm,16*sizeof(float));
    for (int i=0;i<3;++i) {
        model[i]=.8f*palm[i];
        model[4+i]=.8f*(c*palm[4+i]-s*palm[8+i]);
        model[8+i]=.8f*(s*palm[4+i]+c*palm[8+i]);
        model[12+i]+=.006f*palm[i]-.004f*palm[4+i]-.007f*palm[8+i];
    }
}

static inline int fit_melee(int kind,float model[16],const float palm[16]) {
    if (kind==ITEM_BAT) bat_pose(model,palm);
    else if (kind==ITEM_KNUCKLES) knuckle_pose(model,palm);
    else return 0;
    return 1;
}

static inline enum SwingPhase swing_phase(uint32_t action, unsigned clip, int32_t upperBody) {
    // Action 5 also plays the landing pose. Only melee clips
    // (0x583b1c..0x583e7f) accept a follow-up.
    if (action==ACTION_SWING)
        return clip>=0xa9 && clip<=0xc3 ? SWING_RECOVERY : SWING_BLOCKED;
    if (action!=1 && action!=2 && action!=9) return SWING_BLOCKED;
    // Walking attacks play on the upper body without changing action.
    return upperBody>=0 ? SWING_RECOVERY : SWING_READY;
}

// Detect gestures in tracking space. The player tick records the world
// transform once, before movement or turning can move a past sample.
typedef struct {
    XrPosef pose;
    float world[16], origin[3];
    int placed;
} HandSample;

typedef struct {
    HandSample from;
    float delta[3], dt;
} SwingStep;

typedef struct {
    HandSample last;
    XrVector3f head;
    int sampled, armed, count;
    SwingStep steps[10];  // 80 ms at up to 120 Hz
} Stroke;

// At 120 Hz the detection window spans up to ten steps, followed by
// up to 21 more samples of outward movement before contact.
enum { SWEEP_POSES=32, MAX_MARKERS=4, MAX_SEGMENTS=4 };
typedef struct {
    HandSample poses[SWEEP_POSES];
    int count;
    float speed, age;
    float direction[3]; // Initial weapon travel, excluding head movement.
    int side, finished, hit, windup, obstructed;
} Strike;

typedef struct {
    Stroke hand[2]; // left, right
    float pulse, cooldown, pending;
    int direct, baseballBat;
    uint32_t kind, owner, lastAttack;
    unsigned combo;
    uint16_t item;
    struct {
        uint32_t root, muzzle;
        float barrel, x, y; // Fixed offsets from the controller ray.
    } gun;
    Strike strike, next;
} Swing;

static inline int strike_kind(const Swing *s) {
    return s->strike.side ? s->kind : ITEM_FISTS;
}

static inline int empty_windup(const Strike *strike) {
    return strike->windup && !strike->hit && !strike->obstructed;
}

static inline void discard_strike(Swing *s) {
    if (empty_windup(&s->strike)) s->cooldown=0;
    s->strike=(Strike){0};
}

// Measure speed along the stroke, in metres per second. A gesture can
// start or end partway through a frame. Exclude slow boundary samples
// from the speed estimate only at the start or end of a movement.
static inline int fast_swing(const Stroke *s, int count, const float sum[3], float duration,
                             float minSpeed) {
    const float minTravel=.125f;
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

// Outward velocity over 55 ms, in tracking space. sample_stroke
// already removed common head motion. For gesture detection pad short
// strokes with rest. For early contact average only the motion seen so
// far, or even a very fast jab that connects after 6 cm would score 1x.
static inline float stroke_speed(const Stroke *hand,int count,int pad) {
    const float window=.055f;
    float remaining=window, sum[3]={0};
    for (int i=0;i<count && i<hand->count && remaining>0;++i) {
        const SwingStep *step=&hand->steps[i];
        float fraction=fminf(1,remaining/step->dt);
        for (int j=0;j<3;++j) sum[j]+=fraction*step->delta[j];
        remaining-=step->dt;
    }
    float time=pad ? window : window-fmaxf(remaining,0);
    return time>0 ? sqrtf(dot3(sum,sum))/time : 0;
}

// Interpolate from the game's ordinary strike to its charged strike.
// An existing charged attack (including a combo finisher) is already
// at the ceiling and may have a special damage calculation of its own.
static inline float strike_power(int kind,float speed) {
    float low=punch_item(kind) ? 1.15f : 2.5f;
    float high=punch_item(kind) ? 3.65f : 4.5f;
    float t=fminf(1,fmaxf(0,(speed-low)/(high-low)));
    return 1+t*t*(3-2*t);
}

// 2bbat1.4ds hit1 relative to the Touch, after bat_pose and the
// OpenXR Z reflection. Use this only for recognising a short swing.
// Actual contact still uses the weapon's live hit nodes.
static inline void bat_tip(float out[3],XrQuaternionf rotation) {
    float a[3][3];
    axes(rotation,a);
    for (int j=0;j<3;++j) out[j]=-.010f*a[0][j]+.76888f*a[1][j]-.15740f*a[2][j];
}

static inline int short_bat_swing(const Stroke *s,int count,float distance,float time) {
    // Require deliberate grip travel as well as a fast tip. A wrist
    // turn in place or a single tracking jump must not start a strike.
    if (distance<fmaxf(.06f,1.15f*time)) return 0;
    float end[3],sum[3]={0},peak=0;
    bat_tip(end,s->last.pose.orientation);
    for (int i=0;i<count;++i) {
        const SwingStep *step=&s->steps[i];
        if (dot3(step->delta,step->delta)>.64f*distance*distance) return 0;
        float start[3],d[3];
        bat_tip(start,step->from.pose.orientation);
        for (int j=0;j<3;++j) {
            d[j]=step->delta[j]+end[j]-start[j];
            sum[j]+=d[j];
            end[j]=start[j];
        }
        peak=fmaxf(peak,dot3(d,d));
    }
    float travel=dot3(sum,sum),minimum=fmaxf(.18f,3.34f*time);
    return travel>=minimum*minimum && peak<=.64f*travel;
}

// Use net displacement so back-and-forth movements don't accumulate.
static inline int swing_stroke(const Stroke *s, const float *back, const float *right,
                               int side, int baseballBat, Strike *strike) {
    const float window=back ? .080f : .085f;
    float sum[3]={0}, time=0;
    for (int n=0;n<s->count;n++) {
        const SwingStep *step=&s->steps[n];
        time+=step->dt;
        if (time>window) break;
        for (int i=0;i<3;i++) sum[i]+=step->delta[i];
        if (!n) continue;
        float distance=sqrtf(dot3(sum,sum));
        if (!back) {
            // Accept a slower sustained sweep too. A short flick at the
            // end of a slow reach must still clear the fast threshold.
            float threshold=stroke_speed(s,n+1,1)>=2.5f ? 2.5f : 3.34f;
            if (!fast_swing(s,n+1,sum,time,threshold) &&
                !(baseballBat && short_bat_swing(s,n+1,distance,time))) continue;
        } else {
            float travel=-dot3(sum,back);
            int hook=right && travel>=-.12f*distance &&
                     (side ? 1 : -1)*dot3(sum,right)<-.67f*distance &&
                     fast_swing(s,n+1,sum,time,3.34f);
            if (!hook) {
                // An uppercut must also drive outwards. Simply lifting
                // the hand to the face or bringing it back is safe.
                int rising=right && sum[1]>.67f*distance && travel>.18f*distance &&
                           distance>=fmaxf(.10f,2.f*time);
                int straight=travel>=.55f*distance && travel>=fmaxf(.060f,1.15f*time);
                if (!straight && !rising) continue;
                // Reject a tracking jump with only a small adjacent sample.
                if (dot3(sum,step->delta)<=step->dt*distance ||
                    dot3(sum,s->steps[0].delta)<=s->steps[0].dt*distance) continue;
                int spike=0;
                for (int i=0;i<=n;++i)
                    if (dot3(sum,s->steps[i].delta)>.8f*distance*distance) spike=1;
                if (spike) continue;
            }
        }
        *strike=(Strike){.side=side,.speed=stroke_speed(s,n+1,0)};
        if (!back)
            for (int j=0;j<3;++j) strike->direction[j]=sum[j]/distance;
        // Include the rotation and full approach, even when the game
        // queues this gesture behind the previous attack.
        for (int j=n;j>=0;--j) strike->poses[strike->count++]=s->steps[j].from;
        strike->poses[strike->count++]=s->last;
        return 1;
    }
    return 0;
}

static inline void hand_delta(float out[3],XrVector3f from,XrVector3f to) {
    out[0]=to.x-from.x;
    out[1]=to.y-from.y;
    out[2]=to.z-from.z;
}

// Punches and windups need the same level heading. When looking straight
// down or up the gaze has no horizontal projection, but the headset's
// right axis still does. OpenXR forward is -Z.
static inline int swing_axes(XrQuaternionf view,float a[3][3]) {
    axes(view,a);
    float x=a[2][0], z=a[2][2], h=hypotf(x,z);
    if (h<.05f) {
        x=-a[0][2];
        z=a[0][0];
        h=hypotf(x,z);
    }
    if (!(h>.001f)) return 0;
    a[2][0]=x/h; a[2][1]=0; a[2][2]=z/h;
    a[1][0]=0; a[1][1]=1; a[1][2]=0;
    a[0][0]=a[2][2]; a[0][1]=0; a[0][2]=-a[2][0];
    return 1;
}

// Pulling a weapon back or raising it overhead can be as fast as a
// strike. Keep testing that motion for real contacts.
static inline int weapon_windup(const float direction[3],const float back[3]) {
    float pull=dot3(direction,back);
    return pull>.4f || (direction[1]>.7f && pull>-.15f);
}

// A definite reversal starts a fresh approach. Never mix the speed
// or contact points of the backswing into the new stroke.
static inline int reversed_windup(const Strike *strike,const SwingStep *step) {
    float travel2=dot3(step->delta,step->delta);
    return travel2>step->dt*step->dt &&
           dot3(strike->direction,step->delta)<-.6f*sqrtf(travel2);
}

// Only the outward movement contributes new contact segments.
static const float strikeWindow=.18f;

static inline void extend_strike(Strike *strike, const Stroke *hand, float dt, int weapon, int baseballBat) {
    strike->age+=dt;
    if (strike->finished || strike->age>strikeWindow || strike->count>=SWEEP_POSES) return;
    XrVector3f end=strike->poses[strike->count-1].pose.position;
    float path[3], step[3];
    hand_delta(path,strike->poses[0].pose.position,end);
    hand_delta(step,end,hand->last.pose.position);
    float distance=sqrtf(dot3(path,path)), speed=sqrtf(dot3(step,step))/dt;
    float along=dot3(path,step)/fmaxf(.001f,distance);
    XrQuaternionf a=strike->poses[strike->count-1].pose.orientation, b=hand->last.pose.orientation;
    float rotation=fabsf(a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w);
    // Near impact the handle can pivot back while the barrel is still
    // moving out. Follow the bat tip only while it advances on that arc.
    int rotating=weapon && rotation<.99995f;
    int advance=along>0 || (rotating && along>=-.001f);
    int reverse=along<-.008f;
    if (baseballBat && strike->side && rotating && along<=.001f) {
        float start[3],prev[3],next[3];
        bat_tip(start,strike->poses[0].pose.orientation);
        bat_tip(prev,a);
        bat_tip(next,b);
        for (int j=0;j<3;++j) {
            path[j]+=prev[j]-start[j];
            step[j]+=next[j]-prev[j];
        }
        float tipAlong=dot3(path,step)/fmaxf(.001f,sqrtf(dot3(path,path)));
        advance=tipAlong>0;
        reverse=tipAlong<-.008f;
    }
    if (reverse || speed>12.f || distance+along>.72f || (weapon && rotation<.866f))
        strike->finished=1;
    else if (advance) {
        strike->poses[strike->count++]=hand->last;
        strike->speed=fmaxf(strike->speed,stroke_speed(hand,strike->count-1,0));
    }
}

static inline int sample_stroke(Stroke *s, const XrPosef *pose, XrVector3f head,
                                float dt, int open) {
    if (!pose) {
        *s=(Stroke){0};
        return 0;
    }
    SwingStep step={.dt=dt,.from=s->last};
    float movement[3];
    hand_delta(step.delta,s->last.pose.position,pose->position);
    hand_delta(movement,s->head,head);
    s->last=(HandSample){.pose=*pose};
    s->head=head;
    if (!s->sampled) {
        s->sampled=1;
        return 0;
    }
    float speed=sqrtf(dot3(step.delta,step.delta))/dt;
    if (!isfinite(speed) || speed>12.f) {
        *s=(Stroke){0};
        return 0;
    }
    // Subtract only shared translation. A lean backwards cannot
    // propel a stationary fist, nor can walking propel both fists.
    float d2=dot3(step.delta,step.delta);
    if (d2>0) {
        float common=fmaxf(0,fminf(1,dot3(step.delta,movement)/d2));
        for (int i=0;i<3;i++) step.delta[i]*=1-common;
        speed*=1-common;
    }
    if (open) {
        s->count=0;
        s->armed=speed<.85f;
        return 0;
    }
    int reversal=s->count && speed>.6f && dot3(step.delta,s->steps[0].delta)<0;
    if (s->count<(int)(sizeof s->steps / sizeof s->steps[0])) s->count++;
    memmove(s->steps+1,s->steps,(s->count-1)*sizeof step);
    s->steps[0]=step;
    if (speed<.85f || reversal) s->armed=1;
    return 1;
}

// Both hands share a cooldown. Only the right hand wields the item.
// Keep sampling open palms so a jab can start on the grip press.
static inline int swing_hands(Swing *s, uint32_t kind, const XrPosef *left, const XrPosef *right,
                              XrPosef head, float dt, enum SwingPhase phase, unsigned open) {
    if (kind!=s->kind) *s=(Swing){.kind=kind};
    int punch=punch_item(kind);
    if (!punch && !swing_item(kind)) {
        if (!s->direct || kind<1 || kind>ITEM_THROWABLE) return 0;
        right=NULL;
    }
    if (kind!=ITEM_FISTS && !s->direct) left=NULL;
    if (!(dt>0 && dt<.08f) || phase==SWING_BLOCKED) {
        *s=(Swing){.kind=kind};
        return 0;
    }
    // In first person the gesture itself starts contact testing. Only
    // the exterior view waits for, and triggers, an animation.
    if (s->direct) phase=SWING_READY;
    int valid[2]={sample_stroke(&s->hand[0],left,head.position,dt,open&1),
                  sample_stroke(&s->hand[1],right,head.position,dt,open&2)};
    if (s->strike.speed) {
        if (!valid[s->strike.side]) s->strike.finished=1;
        extend_strike(&s->strike,&s->hand[s->strike.side],dt,swing_item(strike_kind(s)),s->baseballBat);
        // Only animation-driven attacks need to wait for a later hit
        // frame. A delayed player tick must not replay a VR gesture.
        if (s->strike.age>(s->direct ? strikeWindow : .85f)) discard_strike(s);
        else if (s->strike.finished && empty_windup(&s->strike)) {
            if (!valid[1]) discard_strike(s);
            else if (reversed_windup(&s->strike,&s->hand[1].steps[0])) {
                s->hand[1].count=1;
                s->hand[1].armed=1;
                discard_strike(s);
            }
        }
    }
    if (!valid[s->next.side]) s->pending=0;
    if (!(s->strike.side ? right : left)) s->pulse=0;
    s->cooldown=fmaxf(0,s->cooldown-dt);
    s->pending=fmaxf(0,s->pending-dt);
    s->pulse=fmaxf(0,s->pulse-dt);
    if (phase==SWING_RECOVERY) s->pulse=0;
    if (s->pulse>0) return 1;
    if (s->cooldown>0) return 0;

    if (s->pending>0) {
        extend_strike(&s->next,&s->hand[s->next.side],dt,!punch,0);
    } else {
        float a[3][3];
        if (!swing_axes(head.orientation,a)) return 0;
        int side=1;
        for (;side>=0;--side) {
            Stroke *hand=&s->hand[side];
            if (valid[side] && hand->armed && swing_stroke(hand,!side || punch ? a[2] : NULL,
                    !side || kind==ITEM_FISTS ? a[0] : NULL,side,s->baseballBat,&s->next)) break;
        }
        if (side<0) return 0;
        if (s->direct && side && swing_item(kind))
            s->next.windup=weapon_windup(s->next.direction,a[2]);
        s->hand[side].armed=0;
        if (phase==SWING_RECOVERY) s->pending=.20f;
    }
    if (phase!=SWING_READY) return 0;
    s->strike=s->next;
    s->pending=0;
    s->pulse=s->direct ? 0 : punch ? .035f : .025f;
    s->cooldown=punch_item(strike_kind(s)) ? .22f : .32f;
    return 1;
}

// Keep straight sweeps to one query. On an arc, split at the most
// distant recorded position until the error is below 2 cm or the
// per-marker query budget is reached.
typedef struct {
    int count;
    float point[MAX_SEGMENTS+1][3];
} MeleePath;

static inline void melee_path(MeleePath *path,const float samples[][3],int count) {
    int index[MAX_SEGMENTS+1]={0,count-1};
    int n=2;
    while (n<=MAX_SEGMENTS) {
        float worst=.02f*.02f;
        int at=0, split=0;
        for (int segment=1;segment<n;++segment) {
            const float *a=samples[index[segment-1]], *b=samples[index[segment]];
            float line[3];
            for (int j=0;j<3;++j) line[j]=b[j]-a[j];
            float length2=fmaxf(1.e-8f,dot3(line,line));
            for (int i=index[segment-1]+1;i<index[segment];++i) {
                float d[3];
                for (int j=0;j<3;++j) d[j]=samples[i][j]-a[j];
                float t=fminf(1,fmaxf(0,dot3(d,line)/length2));
                for (int j=0;j<3;++j) d[j]-=t*line[j];
                float error=dot3(d,d);
                if (error>worst) { worst=error; at=segment; split=i; }
            }
        }
        if (!at) break;
        memmove(index+at+1,index+at,(n-at)*sizeof index[0]);
        index[at]=split;
        ++n;
    }
    path->count=n;
    for (int i=0;i<n;++i) memcpy(path->point[i],samples[index[i]],sizeof path->point[i]);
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
