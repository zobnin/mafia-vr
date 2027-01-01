// First-person procedural pose for the Game 1.2 player skin. Only the
// drawing cache changes. Gameplay still sees the original frame hierarchy.
#include <math.h>
#include "body.h"
#include "skin.h"

typedef BodyPoint V;
typedef struct { V x,y,z; } Axes;
static const V up={0,1,0}, forward={0,0,1}, right={1,0,0};
static V vec(const float *p) { return (V){p[0],p[1],p[2]}; }
static V sub(V a,V b) { return (V){a.x-b.x,a.y-b.y,a.z-b.z}; }
static V add(V a,V b,float k) { return (V){a.x+k*b.x,a.y+k*b.y,a.z+k*b.z}; }
static V mul(V a,float k) { return (V){a.x*k,a.y*k,a.z*k}; }
static float dot(V a,V b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static float length(V a) { return sqrtf(dot(a,a)); }
static V cross(V a,V b) {
    return (V){a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
static V unit(V a,V fallback) {
    float n=length(a);
    return n>.0001f ? mul(a,1/n) : fallback;
}
static V mix(V a,V b,float t) { return add(a,sub(b,a),t); }
static float clamp(float x,float lo,float hi) { return fminf(hi,fmaxf(lo,x)); }
static float ease(float t) {
    t=clamp(t,0,1);
    return t*t*(3-2*t);
}
static V local(Axes a,V v) { return (V){dot(a.x,v),dot(a.y,v),dot(a.z,v)}; }
static V transform(Axes a,V v) { return add(add(mul(a.x,v.x),a.y,v.y),a.z,v.z); }
static V position(const float *m) { return vec(m+12); }
static void matrix(float *out,Axes a,V p,float scale) {
    V x=mul(a.x,scale), y=mul(a.y,scale), z=mul(a.z,scale);
    memcpy(out,(float[16]){x.x,x.y,x.z,0, y.x,y.y,y.z,0, z.x,z.y,z.z,0, p.x,p.y,p.z,1},
           16*sizeof(float));
}

static const char *const names[BODY_JOINTS]={
    "back1","back2","back3","neck",
    "l_thigh","l_shin","l_foot","l_shoulder","l_arm","l_elbow","l_hand",
    "r_thigh","r_shin","r_foot","r_shoulder","r_arm","r_elbow","r_hand"
};

static int read_body(BodyPose *p,uint32_t skin) {
    uint32_t list=MEM32(skin+0x220);
    for (unsigned i=0;i<MEM32(skin+0x21c);++i) {
        uint32_t j=MEM32(list+4*i);
        const char *name=joint_name(skin,j);
        for (int k=0;k<BODY_JOINTS;++k)
            if (!strcmp(name,names[k])) p->joint[k]=j;
    }
    static const int parent[BODY_JOINTS]={
        -1,BACK1,BACK2,BACK3,
        -1,LEFT+THIGH,LEFT+SHIN,BACK3,LEFT+SHOULDER,LEFT+ARM,LEFT+ELBOW,
        -1,RIGHT+THIGH,RIGHT+SHIN,BACK3,RIGHT+SHOULDER,RIGHT+ARM,RIGHT+ELBOW
    };
    for (int i=0;i<BODY_JOINTS;++i) {
        uint32_t j=p->joint[i];
        if (!j || MEM32(j+0x120)!=(parent[i]<0 ? skin : p->joint[parent[i]])) return 0;
    }
    for (int i=0;i<BODY_JOINTS;++i)
        if (!read_joint(p->joint[i],p->saved[i])) return 0;
    memcpy(p->base,hle_ptr(skin+0x10),sizeof p->base);
    return 1;
}

// A two-link chain with a bend preference projected onto the plane
// perpendicular to the reach. Leave a small bend at full extension.
static V hinge(V start,V end,V pole,float a,float b,float minBend) {
    V d=sub(end,start);
    float r=fmaxf(.001f,length(d));
    V axis=unit(d,forward);
    V bend=add(pole,axis,-dot(axis,pole));
    if (dot(bend,bend)<.0001f)
        bend=cross(axis,fabsf(axis.y)<.9f ? up : right);
    float along=clamp(.5f*(r+(a*a-b*b)/r),0,r);
    float h=sqrtf(fmaxf(minBend*minBend,a*a-along*along));
    return add(add(start,axis,along),unit(bend,up),h);
}

// Rotate a bind axis onto the bone without adding a roll around it.
static V rotate(V from,V to,V v) {
    float c=dot(from,to);
    if (c<-.9999f) {
        V axis=unit(cross(from,fabsf(from.y)<.9f ? up : right),forward);
        return add(mul(v,-1),axis,2*dot(axis,v));
    }
    V k=cross(from,to), q=cross(k,v);
    return add(add(v,q,1),cross(k,q),1/(1+c));
}

static Axes leg_axes(V bone) {
    V y=unit(mul(bone,-1),up);
    V x=unit(add(right,y,-y.x),forward);
    return (Axes){x,y,cross(x,y)};
}

static Axes arm_axes(V bone,float side,Axes reference) {
    V x=unit(mul(bone,side),reference.x);
    V y=unit(rotate(reference.x,x,reference.y),up);
    return (Axes){x,y,cross(x,y)};
}

static Axes roll_arm(Axes a,float angle) {
    V y=add(mul(a.y,cosf(angle)),a.z,sinf(angle));
    return (Axes){a.x,y,cross(a.x,y)};
}

// Measure wrist twist around the forearm independently of wrist flexion.
// The two projections are sin and cos of the twist, both scaled by
// 1 + dot(hand.x,lower.x). Fade them out as the hand folds back.
static float cuff_roll(Axes lower,Axes hand) {
    // The fist sockets turn towards -X on both arms when the palm opens up.
    const float neutral=-.72f;
    Axes rest=roll_arm(lower,neutral);
    float s=dot(hand.y,rest.z)-dot(hand.z,rest.y);
    float c=dot(hand.y,rest.y)+dot(hand.z,rest.z);
    float weight=fmaxf(.65f,1+dot(hand.x,lower.x));
    // Let the cloth at the wrist turn up to 30 degrees either way
    // from neutral, continuously across the +/- pi boundary.
    return .45f*s/(weight+.5f*c);
}

typedef struct {
    V foot[2];
    float pitch[2], sway, bounce;
} Gait;

// Keep each shoe on its own side, even during a lateral change of direction.
static V stride_offset(V offset,Axes frame,int i) {
    float side=i ? 1 : -1;
    float inward=-side*dot(offset,frame.x);
    return add(offset,frame.x,side*fmaxf(0,inward-.085f));
}

// Time in steps since touchdown runs from 0 to 2 for each foot. The
// stance ends when the planted foot reaches the limit of its travel.
// At running speed this happens before the opposite foot touches down.
static void run_step(BodyMotion *m,Gait *g,Axes frame,const V rest[2],V delta,float dt,float speed) {
    // Smooth the landing target itself. When the stick is reversed the
    // direction of a nearly zero velocity can flip in a single frame.
    V lead=m->leadOffset;
    float ahead=clamp(dot(lead,frame.z)/.32f,0,1);
    float lateral=clamp(fabsf(dot(lead,frame.x))/.32f,0,1);
    float pace=clamp((speed-3)*.5f,0,1);
    float cadence=2.85f+.40f*pace+.32f*lateral;
    float weight=m->runWeight;
    float drive=weight*ahead;
    float advance=dt*cadence;
    m->progress+=advance;
    int walking=0;
    if (m->progress>=1) {
        int i=m->swing;
        m->progress-=1;
        // Anchor at contact time, not the first frame after it.
        V target=add(stride_offset(lead,frame,i),delta,-m->progress/advance);
        m->foot[i]=add(rest[i],stride_offset(target,frame,i),1);
        m->stride[i]=(BodyStride){.release=-1};
        m->swing=1-i;
        walking=weight<.035f;
        if (walking && m->stride[1-i].release<0) {
            m->running=0;
            m->progress=0;
            g->foot[0]=m->foot[0];
            g->foot[1]=m->foot[1];
            return;
        }
    }
    float support=clamp((.64f+.12f*drive-.24f*lateral)/fmaxf(speed,.1f)*cadence,0,1);
    g->sway=(m->swing ? -1 : 1)*sinf(3.141593f*m->progress);
    g->bounce=-cosf(6.283185f*(m->progress-.5f*support));
    for (int i=0;i<2;++i) {
        BodyStride *leg=&m->stride[i];
        float phase=m->progress+(i==m->swing);
        V offset=sub(m->foot[i],rest[i]);
        if (leg->release<0) {
            float reach=.34f+.085f*drive;
            float inward=(i ? -1 : 1)*dot(offset,frame.x);
            float excess=fmaxf(length(offset)-reach,inward-.085f);
            if (excess>=0 || phase>=1) {
                // Retain the fraction of the frame already spent in the air.
                float over=excess>0 ? clamp(excess/fmaxf(.0001f,length(delta)),0,1) : 0;
                leg->release=clamp(phase-advance*over,0,1);
                offset=add(offset,delta,phase>1 ? (phase-1)/fmaxf(.001f,advance) : over);
                leg->offset=offset;
            }
            leg->roll=.48f*drive*ease((-dot(offset,frame.z)-.20f)/.22f);
        }
        float roll=leg->roll;
        if (leg->release>=0) {
            float t=clamp((phase-leg->release)/(2-leg->release),0,1);
            // Fold the shin early. Drive the knee forward while the
            // heel is high, then extend the leg for the next contact.
            float peak=.5f-.15f*drive;
            float lift=t<peak ? ease(t/peak) : ease((1-t)/(1-peak));
            offset=mix(leg->offset,stride_offset(lead,frame,i),ease(t));
            offset=add(offset,frame.z,-drive*.15f*sinf(6.283185f*t)*lift);
            // Sweep back relative to the hips just before landing so
            // the shoe slows in world space as it meets the ground.
            float remaining=(2-phase)/cadence;
            offset=add(offset,lead,speed/.32f*remaining*(1-ease(remaining/.055f)));
            offset.y=lift*(.09f+weight*.09f+drive*(.10f+.10f*pace));
            roll*=1-ease(t/.32f);
            g->pitch[i]=drive*(.15f*ease((t-.65f)/.22f)*(1-ease((t-.87f)/.13f))
                                -1.06f*lift*(1-ease((t-.37f)/.36f)));
        }
        // The longer work and taxi shoes need 20.7 cm of toe clearance.
        const float toe=.207f, ankle=.092f;
        offset=add(offset,frame.z,toe*(1-cosf(roll))+ankle*sinf(roll));
        offset.y+=toe*sinf(roll)+ankle*(cosf(roll)-1);
        g->pitch[i]-=roll;
        g->foot[i]=add(rest[i],stride_offset(offset,frame,i),1);
    }
    if (walking) {
        // In a sidestep the trailing shoe can already be airborne at
        // every touchdown. Finish that swing as a walking step.
        m->start=g->foot[m->swing];
        m->duration=(1-m->progress)/cadence;
        m->running=0;
        m->progress=0;
        g->sway=g->bounce=0;
    }
}

static void walk_step(BodyMotion *m,Gait *g,Axes frame,const V rest[2],float dt,float speed,float run) {
    V *feet=g->foot;
    if (!m->duration) {
        int i=m->swing;
        float threshold=speed>.2f ? .065f : .11f;
        // When starting diagonally, open the stance with the leading
        // foot. Moving the trailing one first can cross the ankles
        // before the first running contact.
        float across=dot(m->velocity,frame.x);
        int leading=across>0;
        if (fabsf(across)>.1f &&
            across*dot(sub(rest[leading],m->foot[leading]),frame.x)>0) i=leading;
        if (length(sub(m->foot[i],rest[i]))<threshold) i=1-i;
        if (length(sub(m->foot[i],rest[i]))>=threshold) {
            m->swing=i;
            m->start=m->foot[i];
            m->progress=0;
            m->duration=clamp(.65f/fmaxf(speed,.1f),.12f,.32f);
        }
    }
    feet[0]=m->foot[0];
    feet[1]=m->foot[1];
    if (m->duration) {
        int i=m->swing;
        float duration=fminf(m->duration,.64f/fmaxf(.1f,speed));
        // From rest, the other foot has no lead. Finish the first half
        // stride early, also when accelerating or reversing mid-step.
        V travel=unit(m->velocity,frame.z);
        // In a sidestep the leading foot opens the stance and the
        // trailing foot closes it. Keep the ankles from crossing.
        float lateral=dot(travel,frame.x)*(i ? 1 : -1);
        float limit=.34f-.25f*fmaxf(0,-lateral);
        float lag=dot(sub(rest[1-i],m->foot[1-i]),travel);
        float remaining=fmaxf(0,limit-lag)/fmaxf(.1f,speed);
        float advance=fmaxf(dt/duration,(1-m->progress)*dt/fmaxf(.001f,remaining+dt));
        m->progress+=advance;
        if (m->progress>.999f) m->progress=1;
        float t=m->progress, arc=4*t*(1-t);
        V target=add(rest[i],stride_offset(mul(travel,fminf(limit,.47f*speed*duration)),frame,i),1);
        feet[i]=mix(m->start,target,ease(t));
        feet[i].y+=arc*fmaxf(0,.045f+.023f*speed-m->start.y);
        g->sway=(i ? -1 : 1)*arc;
        if (t>=1) {
            m->foot[i]=target;
            m->swing=1-i;
            m->progress=m->duration=0;
            if (run>.05f) {
                m->running=1;
                for (int j=0;j<2;++j) m->stride[j]=(BodyStride){.release=-1};
            }
        }
    }
}

// Walking keeps a foot planted until its partner lands. Enter and leave
// the running cycle at contact so neither ankle snaps between gaits.
static Axes step(BodyMotion *m,uint32_t skin,const BodyInput *in,Gait *g) {
    V *feet=g->foot;
    V heading=vec(in->base+8), eye=position(in->eye);
    V lean=sub(eye,position(in->base));
    lean.y=0;
    V centre=add(eye,lean,-fminf(.65f,.14f/fmaxf(.001f,length(lean))));
    centre.y=0;
    float dt=(in->tick-m->tick)*.001f;
    V delta=sub(centre,m->centre);
    int reset=m->skin!=skin || dt>.16f || length(delta)>.6f || dot(heading,m->forward)<.78f;
    if (reset) {
        // A snap turn invalidates world-space foot anchors. Finger curl
        // and fore-end roll are relative to the hands and survive it.
        BodyMotion fresh={.skin=skin,.forward=heading};
        if (m->skin==skin) {
            memcpy(fresh.fingers,m->fingers,sizeof fresh.fingers);
            fresh.supportRoll=m->supportRoll;
        }
        *m=fresh;
        dt=0;
    } else if (dt>0) {
        V velocity=mul(delta,1/dt);
        if (length(velocity)>6) velocity=mul(unit(velocity,forward),6);
        m->velocity=mix(m->velocity,velocity,fminf(1,dt*17));
        // Let the player glance around before the hips turn.
        float follow=length(m->velocity)>.18f ? 12 : dot(m->forward,heading)<.96f ? 7 : 0;
        m->forward=unit(mix(m->forward,heading,fminf(1,dt*follow)),heading);
    }
    m->tick=in->tick;
    m->centre=centre;
    Axes frame={cross(up,m->forward),up,m->forward};
    float speed=fminf(5,length(m->velocity));
    V rest[2];
    for (int i=0;i<2;++i) {
        rest[i]=add(add(centre,frame.z,-.155f),frame.x,i ? .13f : -.13f);
        if (reset) m->foot[i]=rest[i];
    }

    float run=ease((speed-2.f)/.95f)*(1-ease(in->crouch/.35f));
    m->runWeight+=(run-m->runWeight)*fminf(1,dt*12);
    V lead=mul(unit(m->velocity,frame.z),fminf(.32f,speed*.15f));
    m->leadOffset=mix(m->leadOffset,lead,fminf(1,dt*14));
    if (in->airborne || in->ledge>0) {
        m->running=0;
        m->duration=m->landing=0;
        m->progress=0;
        m->flight+=dt;
        float climb=clamp(in->ledge,0,1);
        float tuck=ease(m->flight/.22f)*(1-ease((m->flight-.42f-.18f*climb)/.37f));
        for (int i=0;i<2;++i) {
            int lead=i==m->lead;
            feet[i]=add(rest[i],frame.z,(lead ? .09f+.20f*climb : -.12f)*tuck);
            feet[i].y=(lead ? .21f+.34f*climb : .115f)*tuck;
            float launch=1-ease(m->flight/.16f);
            feet[i]=add(feet[i],m->takeoff[i],launch);
            g->pitch[i]=m->takeoffPitch[i]*launch-(in->airborne ? feet[i].y*1.65f*(1-launch) : 0);
        }
        return frame;
    }
    if (m->flight>0) {
        m->landing=.24f;
        m->flight=0;
        for (int i=0;i<2;++i) m->foot[i]=rest[i];
    } else m->landing=fmaxf(0,m->landing-dt);

    if (!m->running) {
        walk_step(m,g,frame,rest,dt,speed,run);
        // The walk used this tick. Resolve the first running contact
        // now, even if the next draw has the same game time.
        dt=0;
        delta=(V){0};
    }
    if (m->running) run_step(m,g,frame,rest,delta,dt,speed);
    // Carry a running stride into the jump instead of resetting both
    // ankles to standing on the launch frame.
    for (int i=0;i<2;++i) {
        m->takeoff[i]=sub(feet[i],rest[i]);
        m->takeoffPitch[i]=g->pitch[i];
    }
    m->lead=dot(sub(m->takeoff[1],m->takeoff[0]),frame.z)>0;
    return frame;
}

static void leg(float out[][16],float side,V foot,float scale,float crouch,float pitch) {
    V hip={side*.094f,-.067f,-.004f};
    V knee=hinge(hip,foot,(V){side*(.12f+.16f*crouch),0,1},.463f,.45f,.02f);
    matrix(out[THIGH],leg_axes(sub(knee,hip)),hip,scale);
    matrix(out[SHIN],leg_axes(sub(foot,knee)),knee,scale);
    float toe=side*(.09f+.22f*crouch);
    V x={cosf(toe),0,-sinf(toe)}, z=add(mul(cross(x,up),cosf(pitch)),up,sinf(pitch));
    matrix(out[FOOT],(Axes){x,cross(z,x),z},foot,scale);
}

// Rotate the supporting palm onto the grip. Interpolating its two axes
// separately can flatten the frame and turn the palm over mid-grab.
static void support_axes(V *aim,V *lateral,V across,V thumb,float weight,float *roll) {
    V target=cross(thumb,across);
    if (weight<=0 || weight>=1) {
        *roll=0;
        if (weight>=1) {
            *aim=across;
            *lateral=target;
        }
        return;
    }
    V end=rotate(*aim,across,*lateral);
    float angle=atan2f(dot(across,cross(end,target)),dot(end,target));
    // While partially engaged, stay on the same turn through +/- pi.
    *roll+=remainderf(angle-*roll,6.2831853f);
    V next=unit(mix(*aim,across,weight),across);
    V x=rotate(*aim,next,*lateral);
    float turn=weight*(*roll);
    *lateral=add(mul(x,cosf(turn)),cross(next,x),sinf(turn));
    *aim=next;
}

// Fit the cutscene Rhand around each handle in model space (metres).
// Offset the hand before solving the wrist and sleeve. Moving the model
// instead would also move its muzzle, the off-hand target and hit nodes.
static BodyHand grasp(const BodyInput *in,V *palm,V *aim,V *lateral) {
    if (in->holding==BODY_BAT && in->item!=GRIP_PLANK) return (BodyHand){.84f,.84f};
    if (in->holding==BODY_KNUCKLES) return (BodyHand){1,1};

    Axes model={*lateral,cross(*aim,*lateral),*aim};
    V offset,along=forward,thumb=up;
    float trigger=in->fingers[1].trigger;
    BodyHand fingers={.76f,.53f+.20f*trigger};
    switch (in->item) {
    case GRIP_MOSIN:
    case GRIP_SPRINGFIELD:
    case GRIP_PUMP:
    case GRIP_PUMP_SILENT:
        // Reach diagonally down and in. The stock passes between the
        // thumb and fingers, with the wrist to its right.
        along=(V){-.334565f,-.378013f,.863233f};
        thumb=(V){.128428f,.889186f,.439153f};
        if (in->item==GRIP_MOSIN) offset=(V){.016f,-.013f,-.051f};
        else if (in->item==GRIP_SPRINGFIELD) offset=(V){.016f,-.008f,-.041f};
        else offset=(V){.019f,-.010f,-.041f};
        fingers=(BodyHand){.80f,.36f+.18f*trigger};
        break;
    case GRIP_SAWN:
        along=(V){-.400472f,-.352841f,.845651f};
        thumb=(V){.178302f,.875241f,.449624f};
        offset=(V){.019f,-.028f,-.024f};
        fingers=(BodyHand){.79f,.34f+.18f*trigger};
        break;
    case GRIP_THOMPSON:
    case GRIP_THOMPSON_SILENT: offset=(V){.015f,-.007f,-.008f}; break;
    case GRIP_DETECTIVE: offset=(V){.013f,-.010f,-.005f}; break;
    case GRIP_MAGNUM:    offset=(V){.020f,-.003f,-.012f}; break;
    case GRIP_SW10:      offset=(V){.015f,.004f,-.005f}; break;
    case GRIP_1911:      offset=(V){.014f,0,-.010f}; break;
    case GRIP_MOLOTOV:
        offset=(V){0,.045f,-.043f};
        fingers=(BodyHand){.35f,.35f};
        break;
    case GRIP_GRENADE:
        offset=(V){.016f,0,-.019f};
        fingers=(BodyHand){.50f,.50f};
        break;
    case GRIP_PLANK: {
        BodySupport edge=plank_grip(1);
        offset=edge.offset;
        along=edge.aim;
        thumb=edge.thumb;
        fingers=(BodyHand){edge.curl,edge.curl};
        break;
    }
    case GRIP_BOTTLE:
        // The melee bottle is held by its slanted neck.
        along=(V){.154912f,.387576f,.908728f};
        thumb=(V){-.021771f,.920948f,-.389076f};
        offset=(V){.015f,-.003f,-.017f};
        fingers=(BodyHand){.67f,.67f};
        break;
    default:
        return (BodyHand){.92f,in->barrel>0 ? .48f+.44f*trigger : .92f};
    }
    *palm=add(*palm,transform(model,offset),1);
    *aim=unit(transform(model,along),model.z);
    *lateral=transform(model,cross(thumb,along));
    return fingers;
}

// In the 4DS bind pose gun1/gun2 point along +/-X of each fist. Invert
// that socket, including the small offset from the wrist to the palm.
// The item has already been aligned with its muzzle by held_pose().
static BodyHand arm(BodyPose *pose,BodyMotion *motion,int index,float scale,Axes chest,V top,
                    Axes frame,V pelvis,const BodyInput *in,float stride) {
    float (*out)[16]=pose->posed+(index ? RIGHT : LEFT);
    float side=index ? 1 : -1;
    const float palmLength=.0645f*scale, shoulderTravel=.105f, armLength=.76f;
    V clavicle=add(top,transform(chest,(V){side*.072f,-.032f,.014f}),1);
    V shoulder=add(top,transform(chest,(V){side*.171f,.018f,.012f}),1);
    const float *controller=side<0 ? in->left : in->right;
    BodyHand fingers=controller ? in->fingers[side>0] : (BodyHand){.grip=.32f,.trigger=.32f};
    V palm,aim,lateral;
    if (controller) {
        aim=local(frame,vec(controller+8));
        lateral=local(frame,vec(controller));
        palm=local(frame,sub(position(controller),pelvis));
    } else {
        aim=unit((V){-side*.15f,-.76f,.63f},forward);
        lateral=unit(add(right,aim,-aim.x),right);
        palm=add(shoulder,(V){side*.065f,-.49f,.20f+side*stride},1);
        palm.y=fmaxf(palm.y,.08f-pelvis.y+in->actor[13]);
    }
    if (in->holding==BODY_BOX) {
        fingers=(BodyHand){.24f,.24f};
    } else if (side>0 && in->holding) {
        fingers=grasp(in,&palm,&aim,&lateral);
    } else if (controller) {
        // An idle controller represents a relaxed hand, not a flat palm.
        // A full squeeze tucks the index finger into the fist too.
        // With a relaxed grip it follows the trigger independently.
        float closed=ease((fingers.grip-.4f)/.3f);
        fingers.trigger=fmaxf(fingers.trigger,closed);
        fingers.grip=.26f+.74f*fmaxf(fingers.grip,closed);
        fingers.trigger=.19f+.81f*fingers.trigger;
    }
    // Proximity closes the left hand around the weapon. The right
    // controller continues to aim it and drive its contact markers.
    BodySupport handle=body_support(in->holding,in->barrel,in->item);
    if (side<0 && controller && in->right && !in->fallbackRight && handle.radius) {
        Axes grip={local(frame,vec(in->right)),local(frame,vec(in->right+4)),local(frame,vec(in->right+8))};
        V origin=local(frame,sub(position(in->right),pelvis));
        V support=add(origin,transform(grip,handle.offset),1);
        V centre=add(origin,transform(grip,support_center(handle,in->barrel)),1);
        V across=unit(transform(grip,handle.aim),grip.x);
        V thumb=transform(grip,handle.thumb);
        // The arm solver limits wrist travel. Measuring to the palm
        // instead makes the fingers slide off a reachable foregrip.
        V targetWrist=add(support,across,-palmLength);
        float excess=length(sub(targetWrist,shoulder))-(shoulderTravel+armLength);
        float weight=1-ease(excess/.10f);
        weight*=1-ease((length(sub(palm,centre))-handle.full)/(handle.radius-handle.full));
        weight*=ease((dot(aim,across)+1)*2);
        fingers.grip+=weight*(handle.curl-fingers.grip);
        fingers.trigger+=weight*(handle.curl-fingers.trigger);
        palm=mix(palm,support,weight);
        support_axes(&aim,&lateral,across,thumb,weight,&motion->supportRoll);
    } else if (side<0) motion->supportRoll=0;
    V normal=unit(cross(aim,lateral),unit(cross(aim,up),right));
    Axes hand={mul(aim,side),mul(cross(normal,aim),side),normal};
    // Solve to the centre of the wrist. The 4DS joint lies off axis,
    // so using its origin as a target would orbit the elbow on every roll.
    V wrist=add(palm,aim,-palmLength);
    V reach=sub(wrist,shoulder);
    float distance=length(reach);
    V direction=unit(reach,forward);
    // Protract the shoulder first, then allow modest sleeve extension.
    // A tracking jump must not pull an arm across the scene.
    shoulder=add(shoulder,direction,clamp((distance-.48f)*.5f,0,shoulderTravel));
    if (length(sub(wrist,shoulder))>armLength) wrist=add(shoulder,direction,armLength);
    // Carry the bend plane from a relaxed forward reach. Projecting a
    // fixed pole onto the arm flips the elbow when the wrist passes it.
    V relaxed=unit((V){0,-.5f,1},forward);
    V pole=rotate(relaxed,direction,(V){side*(.52f+.28f*fmaxf(0,direction.y)),-.84f,-.42f});
    // Reserve a bend at comfortable reach. Ease toward extension when
    // punching or reaching far, without moving the controller or gun.
    float bend=.125f-.075f*ease((distance-.53f)/.25f);
    V elbow=hinge(shoulder,wrist,pole,.305f,.305f,bend);
    Axes upper=arm_axes(sub(elbow,shoulder),side,chest);
    // Equal links put the reach axis on the bisector of the bend.
    // Transport through that frame even when the arm is folded back.
    // Pronation turns the distal sleeve, never the elbow or upper arm.
    Axes crease=arm_axes(direction,side,upper);
    Axes lower=arm_axes(sub(wrist,elbow),side,crease);
    Axes cuff=roll_arm(lower,cuff_roll(lower,hand));
    V centre={0,-.017f,.011f};
    matrix(out[SHOULDER],chest,clavicle,scale);
    matrix(out[ARM],upper,shoulder,scale);
    matrix(out[ELBOW],lower,elbow,scale);
    // The joint origins in the bind pose lie above the sleeve centres.
    V offset={0,-.015f,.008f};
    matrix(pose->crease[index],crease,add(elbow,transform(crease,offset),-scale),scale);
    matrix(pose->cuff[index],cuff,add(wrist,transform(cuff,centre),-scale),scale);
    matrix(out[HAND],hand,add(wrist,transform(hand,centre),-scale),scale);
    return fingers;
}

static void solve(BodyPose *p,float base[16],BodyMotion *m,uint32_t skin,
                  const BodyInput *in,float scale) {
    float (*out)[16]=p->posed;
    Gait gait={0};
    V *feet=gait.foot;
    float ms=m->skin==skin ? fminf(160,in->tick-m->tick) : 160;
    float blend=fminf(1,ms/55.f);
    Axes frame=step(m,skin,in,&gait);
    float sway=gait.sway, run=m->runWeight;
    V eyes=position(in->eye);
    float ground=in->actor[13];
    float crouch=in->crouch;
    float landing=sinf(m->landing*13.08997f); // 240 ms compression and recovery
    float speed=fminf(length(m->velocity),5);
    V velocity=local(frame,m->velocity);
    // Turning the head must not slide the belt relative to planted feet.
    float down=ease((-in->eye[9]-.25f)/.75f);
    float offset=.155f;
    V pelvis=add(m->centre,frame.z,-offset-.22f*crouch-.035f*landing);
    pelvis=add(pelvis,frame.x,(.026f-.012f*run)*sway);
    // Keep the resting hip just short of full leg extension, with the
    // same low endpoint when the game's crouch transition completes.
    pelvis.y=ground+1.065f-.573f*crouch-.085f*landing-.012f*speed+
             .018f*fabsf(sway)*(1-run)+run*(.032f*gait.bounce-.022f);
    // At contact the planted ankle takes priority over the vertical
    // oscillation. Keep the thigh and shin within their combined reach.
    if (!in->airborne && in->ledge<=0) for (int i=0;i<2;++i) {
        V ankle=local(frame,sub(feet[i],pelvis));
        float x=ankle.x-(i ? .094f : -.094f), z=ankle.z+.004f;
        float height=sqrtf(fmaxf(0,.911f*.911f-x*x-z*z));
        pelvis.y=fminf(pelvis.y,ground+feet[i].y+.092f+.067f+height);
    }
    matrix(base,frame,pelvis,1);

    // Bend the spine toward the headset, with the hips further back
    // when crouched. Neither the gait nor landing feeds into the camera.
    V lean=local(frame,sub(eyes,pelvis));
    // In the bind pose back3 sits 3 cm behind the hips. Let the shoulders
    // follow a nod below the recentered height without bending the knees.
    float dip=clamp(in->base[13]-eyes.y,0,.125f);
    lean.z-=offset+.03f;
    lean.x+=.012f*velocity.x;
    // The upper spine already flexes forward on a downward glance.
    // Ease off the running lean to keep the knees visible below the lapels.
    lean.z+=(.013f+.012f*run-.019f*run*down)*velocity.z;
    lean.y=.49f;
    // Flex the upper back toward the gaze. Keep the lower spine anchored
    // and the controller targets independent of the shoulder motion.
    V lower=unit(lean,up);
    V spine=unit(add(lower,forward,.115f*down),up);
    V middle=mul(lower,.25f);
    V top=add(middle,spine,.236f);
    middle.y-=.45f*dip;
    top.y-=dip;
    float stride=clamp(dot(sub(feet[1],feet[0]),frame.z)*.24f,-.14f,.14f);
    float twist=-stride;
    if (in->right && in->left) {
        V span=sub(position(in->right),position(in->left));
        twist+=clamp(.64f*dot(span,frame.z),-.32f,.32f);
    }
    V lateral={cosf(twist),0,sinf(twist)};
    V facing=unit(cross(lateral,spine),forward);
    Axes chest={cross(spine,facing),spine,facing};
    Axes lumbar={right,lower,unit(cross(right,lower),forward)};
    lumbar.x=cross(lower,lumbar.z);
    matrix(out[BACK1],lumbar,mul(lower,.037f),scale);
    matrix(out[BACK2],chest,middle,scale);
    matrix(out[BACK3],chest,top,scale);
    matrix(out[NECK],chest,add(top,spine,.1f),scale);
    for (int i=0;i<2;++i) {
        int first=i ? RIGHT : LEFT;
        float side=i ? 1 : -1;
        float pitch=m->running || in->airborne || in->ledge>0 ? gait.pitch[i] :
                    -1.4f*feet[i].y*side*stride*velocity.z;
        feet[i].y+=ground+.092f;
        leg(out+first,side,local(frame,sub(feet[i],pelvis)),scale,crouch,pitch);
        BodyHand target=arm(p,m,i,scale,chest,top,frame,pelvis,in,-stride);
        BodyHand *hand=&m->fingers[i];
        float curl=target.grip>.95f ? fminf(1,ms/22.f) : blend;
        if (in->holding==BODY_BOX || (i && in->holding==BODY_KNUCKLES)) curl=1;
        hand->grip+=curl*(clamp(target.grip,0,1)-hand->grip);
        hand->trigger+=curl*(clamp(target.trigger,0,1)-hand->trigger);
    }
}

// LS3D binds shadow geometry to individual frames (0x100511b5).
// The shadow pass reads world matrices, not the skinning cache, and
// reuses its vertices while the sum of frame revisions stays unchanged
// (0x10051b30). Controller motion alone must refresh the silhouette.
enum { SHADOW_FRAME=0x8000, WORLD_VALID=0x20 };
static void pose_shadow(BodyPose *p,const float base[16]) {
    Axes frame={vec(base),vec(base+4),vec(base+8)};
    for (int i=0;i<BODY_JOINTS;++i) {
        uint32_t j=p->joint[i];
        p->worldFlags[i]=MEM32(j+0xac);
        if (!(p->worldFlags[i]&SHADOW_FRAME)) continue;
        float *world=hle_ptr(j+0x10);
        memcpy(p->world[i],world,sizeof p->world[i]);
        const float *m=p->posed[i];
        Axes axes={transform(frame,vec(m)),transform(frame,vec(m+4)),transform(frame,vec(m+8))};
        matrix(world,axes,add(position(base),transform(frame,position(m)),1),1);
        MEM32(j+0xac)|=WORLD_VALID;
        ++MEM32(j+0x118);
    }
}

static void apply(const BodyPose *p,const float base[16],const float joints[][16]) {
    memcpy(hle_ptr(p->skin+0x10),base,sizeof p->base);
    for (int i=0;i<BODY_JOINTS;++i)
        memcpy(hle_ptr(p->joint[i]+0x1c4),joints[i],sizeof p->saved[i]);
    ++MEM32(p->skin+0x224);
    MEM32(p->skin+0xac)&=~0x100u; // World bounds
    if (!(MEM32(p->skin+0x1d8)&0x40)) MEM32(p->skin+0x1d8)&=~0x40000u;
}

void pose_body(BodyPose *p,BodyMotion *motion,uint32_t player,const BodyInput *in) {
    uint32_t skin=player_skin(player);
    if (!skin || !(MEM32(skin+0xac)&1)) return;
    // LS3D binds the joints lazily on the first ordinary draw (0x10054f70).
    // VR skips that traversal, so a freshly loaded skin may still be unbound.
    if (!MEM32(skin+0x220)) {
        if (MEM32(skin+0x21c) || !MEM32(skin+0x1e0) || !MEM32(skin+0x124) ||
            (MEM32(skin+0x1d8)&0x10000)) return;
        uint32_t saved=g_ecx;
        g_ecx=skin;
        hle_call_guest(0x10054c20,0,NULL);
        g_ecx=saved;
    }
    if (!skin_has_joints(skin)) return;
    if (!(MEM32(skin+0xac)&0x20)) {
        uint32_t saved=g_ecx;
        g_ecx=skin;
        hle_call_guest(0x1001c7d0,0,NULL);
        g_ecx=saved;
    }
    if (!(MEM32(skin+0xac)&0x20) || !read_body(p,skin)) return;
    float scale=length(vec(p->saved[BACK1]));
    if (!(scale>.85f && scale<1.2f)) return;
    float base[16];
    BodyMotion next=*motion;
    solve(p,base,&next,skin,in,scale);
    for (int j=-1;j<BODY_JOINTS;++j) {
        const float *mat=j<0 ? base : p->posed[j];
        for (int k=0;k<16;++k)
            if (!isfinite(mat[k])) return;
    }
    *motion=next;
    p->skin=skin;
    apply(p,base,p->posed);
    pose_shadow(p,base);
}

void restore_body(const BodyPose *p) {
    if (!p->skin) return;
    apply(p,p->base,p->saved);
    for (int i=0;i<BODY_JOINTS;++i) {
        if (!(p->worldFlags[i]&SHADOW_FRAME)) continue;
        uint32_t j=p->joint[i];
        memcpy(hle_ptr(j+0x10),p->world[i],sizeof p->world[i]);
        MEM32(j+0xac)=(MEM32(j+0xac)&~WORLD_VALID) | (p->worldFlags[i]&WORLD_VALID);
        ++MEM32(j+0x118);
    }
}
