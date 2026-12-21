#pragma once
#include <math.h>
#include <openxr/openxr.h>

// Columns of the local-to-tracking rotation. OpenXR looks down -Z.
static inline void axes(XrQuaternionf q, float a[3][3]) {
    float x=q.x, y=q.y, z=q.z, w=q.w;
    a[0][0]=1-2*(y*y+z*z); a[0][1]=2*(x*y+z*w); a[0][2]=2*(x*z-y*w);
    a[1][0]=2*(x*y-z*w); a[1][1]=1-2*(x*x+z*z); a[1][2]=2*(y*z+x*w);
    a[2][0]=2*(x*z+y*w); a[2][1]=2*(y*z-x*w); a[2][2]=1-2*(x*x+y*y);
}
static inline float dot3(const float a[3], const float b[3]) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}
static inline void cross3(float out[3], const float a[3], const float b[3]) {
    out[0]=a[1]*b[2]-a[2]*b[1];
    out[1]=a[2]*b[0]-a[0]*b[2];
    out[2]=a[0]*b[1]-a[1]*b[0];
}

// Transform from a local space to another, both expressed in tracking space.
static inline void relative_pose(XrPosef src, XrPosef dst, float m[4][3]) {
    float a[4][3], b[3][3];
    axes(src.orientation, a);
    axes(dst.orientation, b);
    a[3][0]=src.position.x-dst.position.x;
    a[3][1]=src.position.y-dst.position.y;
    a[3][2]=src.position.z-dst.position.z;
    for (int i=0; i<4; ++i)
        for (int j=0; j<3; ++j) m[i][j]=dot3(a[i], b[j]);
}

static inline void tracked_camera(float out[16], const float world[16], XrPosef origin, XrPosef pose) {
    float rel[4][3];
    relative_pose(pose, origin, rel);
    // Change handedness on both sides. LS3D's camera looks along +Z.
    for (int i=0; i<4; ++i) {
        for (int j=0; j<3; ++j) {
            float d = world[j]*rel[i][0]+world[4+j]*rel[i][1]-world[8+j]*rel[i][2];
            out[4*i+j] = i==3 ? world[12+j]+d : (i==2 ? -d : d);
        }
        out[4*i+3] = world[4*i+3];
    }
}

// LS3D culls both eyes with one square frustum at the head centre.
// Leave 0.03 radians per edge for stereo parallax. Each eye still uses
// its full asymmetric OpenXR projection below.
static inline float visibility_fov(const XrView eyes[2]) {
    float half=0;
    for (int i=0; i<2; ++i) {
        XrFovf f=eyes[i].fov;
        half=fmaxf(half,fmaxf(fmaxf(f.angleRight,-f.angleLeft),fmaxf(f.angleUp,-f.angleDown)));
    }
    return fminf(2.9f,2.f*half+.06f);
}

// OpenGL clip coordinates, preserving the original D3D depth range.
static inline void eye_projection(float out[16], XrPosef base, const XrView *v, const float *projection) {
    float rel[4][3];
    relative_pose(base, v->pose, rel);
    float l=tanf(v->fov.angleLeft), r=tanf(v->fov.angleRight);
    float b=tanf(v->fov.angleDown), t=tanf(v->fov.angleUp);
    for (int i=0; i<4; ++i) {
        float s = i==2 ? -1.f : 1.f;
        float z = -s*rel[i][2];
        out[4*i]   = (2*s*rel[i][0]-(r+l)*z)/(r-l);
        out[4*i+1] = (2*s*rel[i][1]-(t+b)*z)/(t-b);
        out[4*i+2] = (2*projection[10]-1)*z + (i==3 ? 2*projection[14] : 0);
        out[4*i+3] = z;
    }
}

// A rifle scope has one optical axis. Both eyes see the same image at
// infinity. Keep each eye's cant and asymmetric FOV, but don't magnify
// the eye separation or move the centre as the magnification changes.
static inline void scene_projection(float out[16], XrPosef head, const XrView *eye,
                                    const float *projection, int zoom) {
    if (zoom) head.position = eye->pose.position;
    eye_projection(out,head,eye,projection);
    if (zoom > 1)
        for (int i=0; i<8; ++i) out[i] *= zoom;
}

// Keep the horizon level without changing the controller's shot ray.
static inline void level_scope(float camera[16]) {
    float x=camera[8], y=camera[9], z=camera[10], h=hypotf(x,z);
    if (h < .001f) return;
    camera[0]=z/h; camera[1]=0; camera[2]=-x/h;
    camera[4]=-x*y/h; camera[5]=h; camera[6]=-z*y/h;
}

// LS3D submits lens glows in window pixels with z=0 and rhw=1. Recover
// the depth from the light frame. Map the quad centre to that point in
// each eye and preserve its pixel proportions on the square VR frustum.
static inline int flare_projection(float out[2][16], XrPosef head, const XrView eyes[2],
                                    const float camera[16], const float source[3],
                                    const float projection[16], float cx, float cy,
                                    unsigned width, unsigned height, int zoom) {
    if (!width || !height || !(projection[0] > 0) || projection[11] < .5f) return 0;
    float d[3];
    for (int i=0; i<3; ++i) d[i] = source[i] - camera[12+i];
    float z = dot3(d,camera+8);
    if (!(z > 0)) return 0;
    float sx = z / projection[0], sy = sx * height / width;
    // Match the half-pixel convention in the XYZRHW vertex shader.
    float x = dot3(d,camera)   - sx * ((2*cx+1)/width - 1);
    float y = dot3(d,camera+4) - sy * (1 - (2*cy+1)/height);
    for (int i=0; i<2; ++i) {
        float p[16];
        scene_projection(p,head,&eyes[i],projection,zoom);
        for (int j=0; j<4; ++j) {
            out[i][j] = p[j]*sx;
            out[i][4+j] = p[4+j]*sy;
            out[i][8+j] = 0;
            out[i][12+j] = p[j]*x + p[4+j]*y + p[8+j]*z + p[12+j];
        }
    }
    return 1;
}

// Both eyes see one fixed point along the hand or headset axis. Crossing a
// collision volume or a gap in a fence must never move that point.
static const float reticleDistance = 10.f;
static inline int reticle_center(float xy[2], XrPosef pointer, const XrView *eye) {
    const float projection[16] = {0};
    float m[16];
    eye_projection(m, pointer, eye, projection);
    float w = m[11]*reticleDistance + m[15];
    if (!(w >= .05f)) return 0;
    xy[0] = (m[8]*reticleDistance + m[12])/w;
    xy[1] = (m[9]*reticleDistance + m[13])/w;
    return 1;
}

// Trace through the fixed marker from the midpoint between the eyes.
// Start at the muzzle plane so geometry behind the barrel can't turn a
// shot backwards. Only the targeting camera moves, never the weapon.
static inline void reticle_camera(float aim[16], const float eye[3], float barrel) {
    float ray[3];
    for (int i=0; i<3; ++i)
        ray[i] = (aim[12+i]-eye[i]) + reticleDistance*aim[8+i];
    float depth = dot3(ray,aim+8);
    if (!(depth > .05f)) return;
    float start = fmaxf(0, 1.f - (reticleDistance-barrel)/depth);
    float length = sqrtf(dot3(ray,ray));
    for (int i=0; i<3; ++i) {
        aim[12+i] = eye[i] + start*ray[i];
        aim[8+i] = ray[i]/length;
    }
    // Keep the controller's up reference, even when aiming vertically.
    cross3(aim,aim+4,aim+8);
    float width = sqrtf(dot3(aim,aim));
    for (int i=0; i<3; ++i) aim[i] /= width;
    cross3(aim+4,aim+8,aim);
}

// Normal to the game horizon in the same screen coordinates as the HUD
// strokes. Only the eye and world up matter, even when the wrist rolls.
static inline void reticle_up(float up[2], XrPosef origin, const XrView *eye) {
    float rel[4][3];
    relative_pose(eye->pose,origin,rel);
    XrFovf f=eye->fov;
    float x=rel[0][1]*(tanf(f.angleRight)-tanf(f.angleLeft));
    float y=rel[1][1]*(tanf(f.angleUp)-tanf(f.angleDown));
    float length=hypotf(x,y);
    // Looking straight up or down leaves no well-defined horizon.
    if (length < .01f) { up[0]=0; up[1]=1; return; }
    up[0]=x/length;
    up[1]=y/length;
}
