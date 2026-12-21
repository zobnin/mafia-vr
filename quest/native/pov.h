#pragma once

#include <math.h>
#include <string.h>
#include <strings.h>
#include "quest.h"
#include "view_math.h"

// Game.exe 1.2. A car uses mode 7 temporarily while the player is
// climbing through the door, regardless of the selected driving view.
enum { WALK_VIEW = 1, DOOR_VIEW = 7, CHASE_VIEW = 8 };
enum PlayerView { NATIVE_VIEW, SEATED, THROUGH_DOOR, WALKING };

// Borrow the player's glass transforms for one scene draw. LS3D can update
// them during visibility processing, before submitting the world matrix.
typedef struct {
    const float *chassis;
    const float *panes[32]; // The bus has 17 separate panes.
    unsigned count;
    int open;
} CabinGlass;

// Base names from vehicles.bin with no roof over SEAT0. Convertibles
// with a removable top instead follow the roof visual's current state.
static inline int always_open_cabin(const char *family) {
    static const char *const names[] = {
        "alfa", "alfa8c", "bugatti", "cad_phaeton", "cad_road", "deusejco",
        "duesenberg", "flamer", "hartmann", "hearseca", "hotrodp6", "lowgas",
        "miller", "speedster"
    };
    if (!family) return 0;
    for (unsigned i=0; i<sizeof names/sizeof *names; ++i)
        if (!strcasecmp(family,names[i])) return 1;
    return 0;
}

enum { DEFORM_GLASS = 3, DEFORM_ROOF = 9 };

static inline void cabin_part(CabinGlass *glass, unsigned kind, int visible, const float world[16]) {
    if (kind == DEFORM_ROOF) glass->open = !visible;
    if (kind == DEFORM_GLASS && visible && glass->count < sizeof glass->panes/sizeof *glass->panes)
        glass->panes[glass->count++] = world;
}

static inline int cabin_window(const CabinGlass *glass, const float world[16]) {
    if (!glass) return 0;
    for (unsigned i=0; i<glass->count; ++i)
        if (!memcmp(glass->panes[i],world,16*sizeof(float))) return 1;

    // Some cars (e.g. the Bugatti) share a mesh between glass and body.
    // Keep the original proximity test for untagged window materials.
    const float *chassis = glass->chassis;
    float d[3];
    for (int i=0; i<3; ++i) d[i] = world[12+i] - chassis[12+i];
    float height = dot3(d,chassis+4);
    return height > .55f && height < 2.3f && fabsf(dot3(d,chassis)) < 1.12f &&
           fabsf(dot3(d,chassis+8)) < 2.1f && dot3(chassis+4,world+4) > .6f;
}

static inline float glass_opacity(const CabinGlass *glass, const float world[16]) {
    if (!cabin_window(glass,world)) return 1.f;
    return glass->open ? .5f : .12f;
}

// Game 1.2 copies the active animation to human+0x70 at 0x5741dc.
// The person pulling (0x588117) stays on foot. The occupant (0x588eee)
// loses the car camera at 0x58906d, before the animation finishes.
static inline int vehicle_transition(uint32_t animation) {
    unsigned id = animation & 0x1ff; // strip pose flags as at 0x57437e
    return id == 0xf5 ||                         // picking a car lock
           (id >= 0x10f && id <= 0x116) ||       // getting in
           (id >= 0x11f && id <= 0x126) ||       // getting out
           (id >= 0x12f && id <= 0x131) ||       // leaving a wreck, changing seats
           (id >= 0x132 && id <= 0x13b) ||       // pulling or being pulled out
           (id >= 0x13c && id <= 0x141);         // race cars and trams
}

static inline enum PlayerView player_view(int mode, int seated, int attached, int cockpit,
                                          int thirdPerson, uint32_t animation) {
    if (mode == DOOR_VIEW && attached) return THROUGH_DOOR;
    if ((mode == WALK_VIEW || mode == CHASE_VIEW) && vehicle_transition(animation)) return THROUGH_DOOR;
    if (mode == CHASE_VIEW && seated && attached && cockpit) return SEATED;
    if (mode == WALK_VIEW && !seated && !attached && !thirdPerson) return WALKING;
    return NATIVE_VIEW;
}

// Follow the actual seat occupied by the player. The actor's origin is
// already offset from the vehicle centre. Use the chassis axes to avoid
// coupling the view to steering animations or chase-camera lag.
static inline void seated_view(float out[16], const float chassis[16], const float actor[16],
                               float hips, int glance) {
    memcpy(out, chassis, sizeof(float)*16);
    float height = fminf(1.54f, fmaxf(1.05f, hips + .64f));
    for (int i=0; i<3; ++i) {
        out[12+i] = actor[12+i] + height*chassis[4+i] + .025f*chassis[8+i];
        if (glance == GLANCE_REAR) {
            out[i] = -chassis[i];
            out[8+i] = -chassis[8+i];
        } else if (glance) {
            out[i] = -glance*chassis[8+i];
            out[8+i] = glance*chassis[i];
        }
    }
}

// Aim, muzzle effects and rendering can all sample the same game tick.
// Advance once on the game clock, reversing in place on a short grip tap.
typedef struct {
    uint32_t model, last;
    float phase;
} CrouchView;

static inline float walking_height(CrouchView *view, uint32_t model, uint32_t now, int crouched) {
    uint32_t elapsed = now - view->last;
    if (view->model != model) view->phase = crouched ? 1.f : 0.f;
    else {
        float step = elapsed / 240.f;
        view->phase = crouched ? fminf(1.f, view->phase + step) : fmaxf(0.f, view->phase - step);
    }
    view->model = model;
    view->last = now;
    float t = view->phase;
    return 1.68f - .65f*t*t*(3.f - 2.f*t);
}

// The stock gunner camera (0x5f1178) is already at eye height in the
// truck's frame. Pull back along its aim line for third person. For VR
// aiming, face the tailgate independently of stick pitch and recoil.
static inline void gunner_view(float camera[16], const float truck[16], int thirdPerson) {
    if (thirdPerson) {
        // Shorten the offset on steep or sideways shots so the camera
        // stays inside the canvas. Measure clearance in the tilted bed.
        float side = fabsf(dot3(camera+8,truck)) / .70f;
        float vertical = fabsf(dot3(camera+8,truck+4)) / .24f;
        float back = 1.f / fmaxf(1.f, fmaxf(side, vertical));
        for (int i=0; i<3; ++i) camera[12+i] -= back*camera[8+i];
    } else {
        for (int i=0; i<3; ++i) {
            camera[i] = -truck[i];
            camera[4+i] = truck[4+i];
            camera[8+i] = -truck[8+i];
        }
    }
}

// Keep the exterior camera until the avatar has settled. Switch at
// full black rather than rotating the user or travelling through glass.
typedef struct {
    int active, exterior;
    uint32_t last;
    float opacity;
    float camera[16];
} DoorView;

static inline void door_view(DoorView *d, enum PlayerView view, uint32_t now, float base[16]) {
    if (view == THROUGH_DOOR) {
        if (!d->exterior) memcpy(d->camera, base, sizeof d->camera);
        d->active = d->exterior = 1;
        d->opacity = 0;
        d->last = now;
    } else if (d->active) {
        // The game reports the driver as seated 550 ms before the
        // upper body has finished moving through the door.
        float t = (float)(now - d->last) - (view == SEATED ? 550.f : 150.f);
        d->exterior = t < 0;
        float a = fmaxf(0.f, 1.f - fabsf(t) / (d->exterior ? 150.f : 250.f));
        d->opacity = a*a*(3.f - 2.f*a);
        if (t >= 250.f || view == NATIVE_VIEW) *d = (DoorView){0};
    }
    if (d->exterior) memcpy(base, d->camera, sizeof d->camera);
}

// Horizontal head rotation is transferred to the character on foot.
// Keep the rest of the headset motion (pitch, roll and lean) in OpenXR.
static inline float head_yaw(XrPosef origin, XrPosef pose, float previous) {
    float r[4][3];
    relative_pose(pose, origin, r);
    return hypotf(r[2][2], r[2][0]) < .05f ? previous : atan2f(-r[2][0], r[2][2]);
}

static inline XrPosef yaw_origin(XrPosef origin, float yaw) {
    float c = cosf(yaw*.5f), s = sinf(yaw*.5f);
    XrQuaternionf q = origin.orientation;
    origin.orientation = (XrQuaternionf){q.x*c-q.z*s, q.y*c+q.w*s, q.z*c+q.x*s, q.w*c-q.y*s};
    return origin;
}

static inline void turn_player(float direction[3], float delta) {
    float c = cosf(delta), s = sinf(delta), x = direction[0], z = direction[2];
    direction[0] = x*c + z*s;
    direction[2] = z*c - x*s;
}

// Keep a fixed horizontal offset at both heights. Undo only physical yaw
// so head turns don't orbit the neck or move a stationary controller.
static inline void walking_view(float base[16], const float actor[16], float height, float yaw) {
    float d[3] = {base[8], 0, base[10]};
    turn_player(d,-yaw);
    base[12] = actor[12] + .12f*d[0];
    base[13] = actor[13] + height;
    base[14] = actor[14] + .12f*d[2];
}

// Both climb tracks move the model in uneven steps. Use the measured
// ledge height for the eyes and follow only collision-resolved forward
// travel. Headset translation and rotation are added after this pass.
typedef struct {
    uint32_t model, startMs, last, lastPose, duration, ticks;
    unsigned pose;
    float start[3], forward[3], height, travel;
} ClimbView;

// Play the climb at 1.5x. Scale total elapsed time so odd frame
// lengths don't lose half a millisecond on every simulation tick.
static inline uint32_t climb_time(uint32_t ms) {
    return ms + ms / 2;
}

static inline ClimbView climb_start(uint32_t model, uint32_t now, unsigned pose,
                                    const float start[3], const float direction[3],
                                    float height, uint32_t duration) {
    float length = hypotf(direction[0], direction[2]);
    if (!(length > .5f && height > 0 && height < 2.5f) || !duration) return (ClimbView){0};
    ClimbView view = {.model=model, .startMs=now, .last=now, .lastPose=now,
                      .duration=duration, .pose=pose, .height=height,
                      .forward={direction[0]/length, 0, direction[2]/length}};
    memcpy(view.start, start, sizeof view.start);
    return view;
}

static inline float climb_ease(float t) {
    t = fminf(1.f, t);
    return t*t*(3.f - 2.f*t);
}

static inline void climb_view(ClimbView *v, uint32_t model, uint32_t now, unsigned pose,
                              unsigned action, const float root[3], float base[16]) {
    if (!v->model) return;
    uint32_t dt = now - v->last;
    int playing = action == 4 && pose == v->pose;
    if (playing) v->lastPose = now;
    uint32_t tail = now - v->lastPose;
    if (v->model != model || dt > 150 || (!playing && action != 1 && action != 2) ||
        tail >= 500) {
        *v = (ClimbView){0};
        return;
    }
    float delta[3];
    for (int i=0; i<3; ++i) delta[i] = root[i] - v->start[i];
    float forward = dot3(delta, v->forward);
    // The feet rock back midway through the climb. Don't reverse the
    // camera, and don't advance twice for aim and render in the same tick.
    v->travel += (1.f - expf(-(float)dt / 120.f)) * fmaxf(0, forward - v->travel);
    v->last = now;
    float rise = v->height * climb_ease(climb_time(now - v->startMs) / (float)v->duration);
    // The feet keep settling after the game switches to idle. Blend the
    // remaining offset out earlier if the player has started walking.
    if (action == 2 && tail < 250) {
        v->lastPose = now - 250;
        tail = 250;
    }
    float weight = 1.f - climb_ease(fmaxf(0, tail - 250.f) / 250.f);
    base[12] += weight * (v->travel*v->forward[0] - delta[0]);
    base[13] += weight * (rise - delta[1]);
    base[14] += weight * (v->travel*v->forward[2] - delta[2]);
}

// 0x57d360 and its strafe/backward counterparts set a world velocity
// for the selected walk/run animation. Keep those speeds at full travel
// and interpolate the heading continuously between animation sectors.
static inline void walk_velocity(float v[3], const float forward[3], float x, float y) {
    float speed = hypotf(v[0], v[2]);
    v[0] = speed * (x*forward[2] - y*forward[0]);
    v[2] = speed * (-x*forward[0] - y*forward[2]);
}

// Keep the model's native length. Place its sight line along the Touch
// aim ray, compensating for the grip pivot below and to the side of it.
static inline void held_pose(float out[16], const float pointer[16],
                             const float item[16], const float end[16]) {
    float d[3];
    for (int j=0; j<3; ++j) d[j] = end[12+j]-item[12+j];
    float x = dot3(d,item), y = dot3(d,item+4);
    memcpy(out, pointer, sizeof(float)*16);
    for (int j=0; j<3; ++j)
        out[12+j] -= x*pointer[j] + y*pointer[4+j];
}

// Use the character heading instead of the orbit camera's delayed yaw.
static inline void face_player(float base[16], const float direction[3]) {
    float length = hypotf(direction[0], direction[2]);
    if (!isfinite(length) || length < .5f || length > 1.5f) return;
    float x=direction[0]/length, z=direction[2]/length;
    float y=fminf(1.f, fmaxf(-1.f, base[9])), h=sqrtf(1-y*y);
    base[0]=z;      base[1]=0; base[2]=-x;
    base[4]=-x*y;   base[5]=h; base[6]=-z*y;
    base[8]=x*h;    base[9]=y; base[10]=z*h;
}

// The driver is one skinned mesh. Keep the hands and lap in view even
// if the player sits back or leans sideways after recentering. Clip the
// head at the near plane instead of toggling the whole driver on a lean.
static inline float driver_near(const float view[16], const float eye[3]) {
    float d[3];
    for (int i=0;i<3;++i) d[i] = eye[i]-view[12+i];
    return .155f+fminf(.125f,fmaxf(0,dot3(d,view+8)));
}

static inline int rear_glance(const float view[16], const float car[16]) {
    return dot3(view+8,car+8)<.12f;
}
