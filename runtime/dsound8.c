/*
 * dsound8.c - DirectSound 8 and 3D sound for LS3DF.dll on top of win32hle's
 * software mixer (dsound.c).
 *
 * win32hle answers DirectSound 1 and keys each buffer's host state by its
 * guest object. This layer keeps those objects but installs DS8 vtables on
 * them: most slots tail-call win32hle's shim with the stack untouched, while
 * QueryInterface hands out real IDirectSound3DBuffer / IDirectSound3DListener
 * objects (win32hle's own QueryInterface returns the same object for any IID,
 * which would send 3D calls into 2D slots). EAX (IKsPropertySet) is refused.
 *
 * Keep app parameters separate from effective gains and pitch. Deferred
 * listener and source updates reach the mixer in a single transaction.
 */
#include <stddef.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "com.h"
#include "dsound_slots.h"
extern const char *g_cur_import;

FAM_DEFINE_IFACE(DS8, IDirectSound8, IDIRECTSOUND8)
FAM_DEFINE_IFACE(DSB8, IDirectSoundBuffer8, IDIRECTSOUNDBUFFER8)
FAM_DEFINE_IFACE(DS3D, IDirectSound3DBuffer, IDIRECTSOUND3DBUFFER)
FAM_DEFINE_IFACE(DSL, IDirectSound3DListener, IDIRECTSOUND3DLISTENER)

#define DS_OK 0u
#define DSBCAPS_CTRL3D 0x10u
#define DS3DMODE_NORMAL 0u
#define DS3DMODE_HEADRELATIVE 1u
#define DS3DMODE_DISABLE 2u

/* Match the guest DS3DBUFFER and DS3DLISTENER layouts, including dwSize. */
typedef struct {
    uint32_t size;
    float pos[3], velocity[3];
    uint32_t angles[2];
    float cone[3];
    int32_t outside_volume;
    float minD, maxD;
    uint32_t mode;
} source_params;
typedef struct {
    uint32_t size;
    float pos[3], velocity[3], front[3], top[3];
    float dist_factor, rolloff, doppler;
} listener_params;
_Static_assert(sizeof(source_params) == 64 && sizeof(listener_params) == 64, "DirectSound 3D ABI");

typedef struct {
    uint32_t buf, obj3d;
    int app_volume, app_pan;
    int is3d, playing;
    source_params current, pending; /* pending.size is zero until a deferred write */
} sbuf;

/* Indexed by win32hle's buffer slot (stored at object +8), same capacity as
 * its mixer (MAX_BUFS). Listener moves only re-spatialize the 3D buffers in
 * g_play, the ones started with Play and not yet seen stopped. */
#define MAXB 4096
static sbuf g_b[MAXB];
static uint16_t g_play[MAXB];
static int g_nplay;
static listener_params g_l = {
    .size = sizeof(listener_params), .front = {0, 0, 1}, .top = {0, 1, 0},
    .dist_factor = 1.f, .rolloff = 1.f, .doppler = 1.f
};
static listener_params pending_listener;
static uint32_t listener_obj;
static int sources_pending;

/* win32hle shims by name. hle_resolve is a linear strcmp search over every
 * registered shim; positional-sound updates call this constantly, so each
 * name (always a string literal here) is resolved once and cached by its
 * address. */
static uint32_t shim(const char *name) {
    static struct { const char *name; uint32_t va; } cache[32];
    static int n;
    for (int i = 0; i < n; i++) if (cache[i].name == name) return cache[i].va;
    uint32_t v = hle_resolve(name);
    if (!v) hle_fatal("dsound8: no shim %s", name);
    if (n < 32) { cache[n].name = name; cache[n].va = v; n++; }
    return v;
}

static sbuf *find(uint32_t buf) {
    uint32_t slot = buf ? MEM32(buf + 8) : MAXB;
    return slot < MAXB && g_b[slot].buf == buf ? &g_b[slot] : NULL;
}
static void play_remove(sbuf *s) {
    if (!s->playing) return;
    uint16_t idx = (uint16_t)(s - g_b);
    for (int i = 0; i < g_nplay; i++) if (g_play[i] == idx) { g_play[i] = g_play[--g_nplay]; break; }
    s->playing = 0;
}
static void play_add(sbuf *s) {
    if (s->playing || !s->is3d || g_nplay >= MAXB) return;
    g_play[g_nplay++] = (uint16_t)(s - g_b);
    s->playing = 1;
}
static sbuf *track(uint32_t buf, int is3d) {
    sbuf *s = find(buf);
    if (s) return s;
    uint32_t slot = MEM32(buf + 8);
    if (slot >= MAXB) hle_fatal("dsound8: buffer slot %u out of range", slot);
    s = &g_b[slot];
    if (s->buf) play_remove(s);               /* a stale entry for a freed object */
    memset(s, 0, sizeof *s);
    s->buf = buf;
    s->is3d = is3d;
    s->current = (source_params){
        .size = sizeof(source_params), .angles = {360, 360}, .cone = {0, 0, 1},
        .minD = 1.f, .maxD = 1e9f, .mode = DS3DMODE_NORMAL
    };
    return s;
}

static float dot(const float *a, const float *b) {
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}
static float clamp(float x, float lo, float hi) {
    return fminf(hi, fmaxf(lo, x));
}
static int cone_volume(const source_params *p, const float *dir) {
    if (p->angles[0] == 360 || !p->outside_volume) return 0;
    float length = sqrtf(dot(p->cone, p->cone));
    if (!(length > 0)) return 0;
    /* dir points away from the listener. Cone angles are full apertures. */
    float cosine = clamp(-dot(p->cone, dir) / length, -1, 1);
    float angle = acosf(cosine) * (360.f / 3.14159265f);
    if (angle <= p->angles[0]) return 0;
    if (angle >= p->angles[1]) return p->outside_volume;
    return (int)(p->outside_volume * (angle - p->angles[0]) / (p->angles[1] - p->angles[0]));
}

static hle_dsound_params spatial_params(const sbuf *s) {
    const source_params *p = &s->current;
    hle_dsound_params out = {s->buf, s->app_volume, s->app_pan, 1.f, NULL};
    if (!s->is3d || p->mode == DS3DMODE_DISABLE) return out;
    int relative = p->mode == DS3DMODE_HEADRELATIVE;
    if (!relative) out.position = p->pos;
    float dir[3];
    for (int i = 0; i < 3; i++) dir[i] = relative ? p->pos[i] : p->pos[i] - g_l.pos[i];
    float dist = sqrtf(dot(dir, dir));
    if (dist < 1e-5f || !isfinite(dist)) return out;
    for (int i = 0; i < 3; i++) dir[i] /= dist;

    /* Positions and distances share world units. The distance factor converts
     * velocities to metres per second for the Doppler calculation below. */
    float extra = fminf(dist, p->maxD) - p->minD;
    if (extra > 0) {
        float gain = p->minD / (p->minD + g_l.rolloff * extra);
        out.volume += gain > 1e-5f ? (int)(2000.f * log10f(gain)) : -10000;
    }
    out.volume += cone_volume(p, dir);
    if (out.volume < -10000) out.volume = -10000;

    float side = dir[0];
    if (!relative) {
        const float *t = g_l.top, *f = g_l.front;
        float right[3] = {t[1]*f[2] - t[2]*f[1], t[2]*f[0] - t[0]*f[2], t[0]*f[1] - t[1]*f[0]};
        float length = sqrtf(dot(right, right));
        side = length > 0 ? dot(dir, right) / length : 0.f;
    }
    out.pan = (int)clamp(out.pan + side * 3000.f, -10000, 10000);

    if (g_l.doppler > 0) {
        float scale = g_l.dist_factor * g_l.doppler;
        float listener = relative ? 0.f : dot(g_l.velocity, dir) * scale;
        float source = dot(p->velocity, dir) * scale;
        /* Bound discontinuous velocities (e.g. teleports) near the speed of sound. */
        out.pitch = clamp((343.f + clamp(listener, -340, 340)) /
                          (343.f + clamp(source, -340, 340)), 0.5f, 2.f);
    }
    return out;
}
static void spatialize(sbuf *s) {
    hle_dsound_params p = spatial_params(s);
    hle_dsound_apply(&p, 1);
}
static void spatialize_all(void) {
    static hle_dsound_params batch[MAXB];
    for (int i = 0; i < g_nplay; ) {
        sbuf *s = &g_b[g_play[i]];
        if (!s->buf || !hle_dsound_is_playing(s->buf)) {
            s->playing = 0;
            g_play[i] = g_play[--g_nplay];
            continue;
        }
        batch[i++] = spatial_params(s);
    }
    hle_dsound_apply(batch, g_nplay);
}

/* ---- forwarding: jump into win32hle's shim with the guest stack as is ---- */
/* recomp_lookup_import returns win32hle's generic shim trampoline and arms it
 * with the target's index, so it must be looked up right before each call
 * (a cached pointer would re-enter whichever shim is running: this one). */
#define FWD(fn, name) static void fn(void) { static uint32_t va; if (!va) va = shim(name); recomp_lookup_import(va)(); }
FWD(f_ds_SetCooperativeLevel, "IDirectSound::SetCooperativeLevel")
FWD(f_ds_Compact, "IDirectSound::Compact")
FWD(f_ds_GetSpeakerConfig, "IDirectSound::GetSpeakerConfig")
FWD(f_ds_SetSpeakerConfig, "IDirectSound::SetSpeakerConfig")
FWD(f_ds_Initialize, "IDirectSound::Initialize")
FWD(f_ds_AddRef, "IDirectSound::AddRef")
FWD(f_ds_Release, "IDirectSound::Release")
FWD(f_b_AddRef, "IDirectSoundBuffer::AddRef")
FWD(f_b_GetCaps, "IDirectSoundBuffer::GetCaps")
FWD(f_b_GetCurrentPosition, "IDirectSoundBuffer::GetCurrentPosition")
FWD(f_b_GetFormat, "IDirectSoundBuffer::GetFormat")
FWD(f_b_GetFrequency, "IDirectSoundBuffer::GetFrequency")
FWD(f_b_GetStatus_raw, "IDirectSoundBuffer::GetStatus")
FWD(f_b_Initialize, "IDirectSoundBuffer::Initialize")
FWD(f_b_Lock, "IDirectSoundBuffer::Lock")
FWD(f_b_Play_raw, "IDirectSoundBuffer::Play")
FWD(f_b_SetCurrentPosition, "IDirectSoundBuffer::SetCurrentPosition")
FWD(f_b_SetFormat, "IDirectSoundBuffer::SetFormat")
FWD(f_b_SetFrequency, "IDirectSoundBuffer::SetFrequency")
FWD(f_b_Stop_raw, "IDirectSoundBuffer::Stop")
FWD(f_b_Unlock, "IDirectSoundBuffer::Unlock")
FWD(f_b_Restore, "IDirectSoundBuffer::Restore")
FWD(f_b_Release_raw, "IDirectSoundBuffer::Release")

static uint32_t g_ds_vt, g_b_vt;
static void adopt_buffer(uint32_t obj, int is3d) { MEM32(obj) = g_b_vt; track(obj, is3d); }

static void f_ds_QueryInterface(void) { if (A32(2)) MEM32(A32(2)) = A32(0); MEM32(A32(0) + 4)++; RET(DS_OK, 3); }
static void f_ds_CreateSoundBuffer(void) {            /* (this, DSBUFFERDESC*, out**, outer) */
    uint32_t desc = A32(1), out = A32(2);
    int is3d = desc && (MEM32(desc + 4) & DSBCAPS_CTRL3D);
    uint32_t a[4] = { A32(0), desc, out, A32(3) };
    uint32_t r = hle_call_guest(shim("IDirectSound::CreateSoundBuffer"), 4, a);
    if (r == DS_OK && out && MEM32(out)) adopt_buffer(MEM32(out), is3d);
    {   /* diagnostics: every failure, and the first few successes */
        static int nok;
        uint32_t wfx = desc ? MEM32(desc + 16) : 0;
        if (r != DS_OK || nok++ < 6)
            fprintf(stderr, "[dsound8] CreateSoundBuffer flags %08X bytes %u fmt tag %u ch %u rate %u bits %u -> %08X\n",
                    desc ? MEM32(desc + 4) : 0, desc ? MEM32(desc + 8) : 0, wfx ? MEM16(wfx) : 0, wfx ? MEM16(wfx + 2) : 0,
                    wfx ? MEM32(wfx + 4) : 0, wfx ? MEM16(wfx + 14) : 0, r);
    }
    RET(r, 4);
}
static void f_ds_DuplicateSoundBuffer8(void) {        /* (this, src, out**) */
    uint32_t a[3] = { A32(0), A32(1), A32(2) };
    uint32_t r = hle_call_guest(shim("IDirectSound::DuplicateSoundBuffer"), 3, a);
    if (r != DS_OK) fprintf(stderr, "[dsound8] DuplicateSoundBuffer(0x%08X) -> %08X\n", A32(1), r);
    if (r == DS_OK && MEM32(A32(2))) {
        sbuf *src = find(A32(1));
        uint32_t copy = MEM32(A32(2));
        adopt_buffer(copy, src ? src->is3d : 0);
        if (src) {
            sbuf *dst = find(copy);
            dst->app_volume = src->app_volume;
            dst->app_pan = src->app_pan;
            dst->current = src->current;
            dst->pending = src->pending;
        }
    }
    RET(r, 3);
}
/* GetCaps: win32hle reports mixing voices but no 3D voices. LS3D sizes its 3D
 * sound pool from dwFreeHw3DAllBuffers ("0 free 3D channels claimed") and
 * then cannot create positional sounds, leaving NULL buffers it later uses.
 * This layer implements 3D (see spatialize), so report 3D voices too.
 * DSCAPS offsets: 44 MaxHw3DAll, 48 MaxHw3DStatic, 52 MaxHw3DStreaming,
 * 56 FreeHw3DAll, 60 FreeHw3DStatic, 64 FreeHw3DStreaming. */
static void f_ds_GetCaps(void) {                       /* (this, DSCAPS*) */
    uint32_t c = A32(1);
    uint32_t a[2] = { A32(0), c };
    uint32_t r = hle_call_guest(shim("IDirectSound::GetCaps"), 2, a);
    if (r == DS_OK && c && MEM32(c) >= 68)
        for (uint32_t off = 44; off <= 64; off += 4) MEM32(c + off) = 64;
    RET(r, 2);
}
static void f_ds_VerifyCertification(void) { if (A32(1)) MEM32(A32(1)) = 0; RET(DS_OK, 2); }   /* DS_UNCERTIFIED */

/* buffers */
static const uint32_t IID_3DBUFFER = 0x279AFA86u, IID_3DLISTENER = 0x279AFA84u, IID_DSB = 0x279AFA85u, IID_DSB8 = 0x6825A449u;
static void f_b_QueryInterface(void) {                /* (this, riid, out**) */
    if (!A32(1) || !A32(2)) RET(E_INVALIDARG, 3);
    uint32_t iid = MEM32(A32(1)), self = A32(0), out = A32(2);
    if (!hle_dsound_alive(self)) { MEM32(out) = 0; RET(E_NOINTERFACE, 3); }
    sbuf *s = find(self);
    if (iid == IID_DSB || iid == IID_DSB8 || iid == 0 /* IUnknown */) { MEM32(self + 4)++; MEM32(out) = self; RET(DS_OK, 3); }
    /* 3D interfaces share their buffer's reference count, as in DirectSound:
     * querying one adds a reference to the buffer, releasing it drops one. */
    if (iid == IID_3DBUFFER && s) {
        if (!s->obj3d) s->obj3d = fam_com_new(&DS3D_iface, (void *)(uintptr_t)self);
        s->is3d = 1;
        MEM32(self + 4)++;
        MEM32(out) = s->obj3d; RET(DS_OK, 3);
    }
    if (iid == IID_3DLISTENER) {                       /* asked of the primary buffer */
        if (!listener_obj) listener_obj = fam_com_new(&DSL_iface, (void *)(uintptr_t)self);
        else { uint64_t h = (uint64_t)self; memcpy(hle_ptr(listener_obj + 8), &h, 8); }
        MEM32(self + 4)++;
        MEM32(out) = listener_obj; RET(DS_OK, 3);
    }
    {   /* refused: say which interface, once per IID */
        static uint32_t seen[16]; static int ns; int k = 0;
        while (k < ns && seen[k] != iid) k++;
        if (k == ns && ns < 16) { seen[ns++] = iid; fprintf(stderr, "[dsound8] QueryInterface: no interface %08X on buffer 0x%08X\n", iid, self); }
    }
    if (out) MEM32(out) = 0;
    RET(E_NOINTERFACE, 3);
}
static void f_b_SetVolume(void) {
    sbuf *s = find(A32(0));
    int v = (int32_t)A32(1);
    if (!s || v < -10000 || v > 0) RET(E_INVALIDARG, 2);
    s->app_volume = v;
    spatialize(s);
    RET(DS_OK, 2);
}
static void f_b_SetPan(void) {
    sbuf *s = find(A32(0));
    int v = (int32_t)A32(1);
    if (!s || v < -10000 || v > 10000) RET(E_INVALIDARG, 2);
    s->app_pan = v;
    spatialize(s);
    RET(DS_OK, 2);
}
static void f_b_GetVolume(void) {
    sbuf *s = find(A32(0));
    if (!s || !A32(1)) RET(E_INVALIDARG, 2);
    MEM32(A32(1)) = (uint32_t)s->app_volume;
    RET(DS_OK, 2);
}
static void f_b_GetPan(void) {
    sbuf *s = find(A32(0));
    if (!s || !A32(1)) RET(E_INVALIDARG, 2);
    MEM32(A32(1)) = (uint32_t)s->app_pan;
    RET(DS_OK, 2);
}

/* LS3DF 1.2 keeps non-owning buffer pointers at +4 in both voice lists.
 * A scene can release a sound without Stop removing its entries. Once the
 * buffer address is reused, GetStatus at 0x1007cc06 dispatches through
 * unrelated data, before our GetStatus shim can check the buffer.
 * Match Stop's swap-with-last removal (0x1007cfc9 and 0x1007d015). */
static void remove_voice(uint32_t list, uint32_t stride, uint32_t buffer) {
    uint32_t base = MEM32(list), count = MEM32(list + 8);
    if (!base || count > MEM32(list + 4)) return;
    for (uint32_t i = count; i > 0; ) {
        uint32_t entry = base + --i * stride;
        if (MEM32(entry + 4) != buffer) continue;
        --count;
        if (i != count) memcpy(hle_ptr(entry), hle_ptr(base + count * stride), stride);
        MEM32(list + 8) = count;
    }
}

/* As with the parent buffers, keep late LS3D calls safe but bound the
 * number of detached 3D interfaces retained in guest memory. */
static void retire_3d(uint32_t obj) {
    static uint32_t retired[MAXB];
    static unsigned next;
    memset(hle_ptr(obj + 8), 0, 8);
    if (retired[next]) hle_com_free(retired[next]);
    retired[next] = obj;
    next = (next + 1) % MAXB;
}

static void f_b_Release(void) {
    uint32_t self = A32(0);
    if (MEM32(self + 4) == 0) {                       /* over-release: never wrap the count */
        static int once; if (!once++) fprintf(stderr, "[dsound8] Release of a buffer with no references (0x%08X)\n", self);
        RET(0, 1);
    }
    if (MEM32(self + 4) == 1) {
        remove_voice(0x101c6300, 20, self);   /* active */
        remove_voice(0x101c62e4, 24, self);   /* waiting for a free channel */
        uint64_t z = 0;
        sbuf *s = find(self);
        if (s) {
            play_remove(s);
            if (s->obj3d) retire_3d(s->obj3d);
            s->buf = 0;
        }
        if (listener_obj && (uint32_t)(uintptr_t)fam_com_host(listener_obj) == self) {
            memcpy(hle_ptr(listener_obj + 8), &z, 8);
            pending_listener.size = 0;
        }
    }
    f_b_Release_raw();
}
static void f_b_Play(void) {                          /* (this, reserved, priority, flags) */
    sbuf *s = find(A32(0));
    if (s && s->is3d) { spatialize(s); play_add(s); }  /* position applied before the first sample */
    f_b_Play_raw();
}
static void f_b_Stop(void) {
    sbuf *s = find(A32(0));
    if (s) play_remove(s);
    f_b_Stop_raw();
}
static void f_b_GetStatus(void) {                     /* (this, DWORD *status) */
    if (!hle_dsound_alive(A32(0))) {                    /* released earlier: reads as stopped, like Windows */
        if (A32(1)) MEM32(A32(1)) = 0;
        RET(DS_OK, 2);
    }
    f_b_GetStatus_raw();
}
static void f_b_SetFX(void) { RET(0x80004001u /* E_NOTIMPL */, 4); }

/* 3D buffer: the underlying buffer VA is kept in the object's host slot */
static sbuf *of3d(void) { uint32_t b = (uint32_t)(uintptr_t)fam_com_host(A32(0)); return b ? find(b) : NULL; }

static int valid_vector(const float *v) {
    return isfinite(v[0]) && isfinite(v[1]) && isfinite(v[2]);
}
static int valid_source(const source_params *p) {
    return p->size == sizeof *p && valid_vector(p->pos) && valid_vector(p->velocity) &&
           valid_vector(p->cone) && p->angles[0] <= p->angles[1] && p->angles[1] <= 360 &&
           p->outside_volume >= -10000 && p->outside_volume <= 0 &&
           isfinite(p->minD) && p->minD > 0 && isfinite(p->maxD) && p->maxD > 0 &&
           p->mode <= DS3DMODE_DISABLE;
}
static int valid_listener(const listener_params *p) {
    return p->size == sizeof *p && valid_vector(p->pos) && valid_vector(p->velocity) &&
           valid_vector(p->front) && valid_vector(p->top) &&
           isfinite(p->dist_factor) && p->dist_factor > 0 &&
           p->rolloff >= 0 && p->rolloff <= 10 && p->doppler >= 0 && p->doppler <= 10;
}

/* Each setter supplies either a complete structure or contiguous 32-bit
 * arguments on the guest stack. An immediate edit updates the same field in
 * any pending copy without publishing the other deferred fields. */
static uint32_t set_source(size_t offset, size_t bytes, uint32_t apply, const void *data) {
    sbuf *s = of3d();
    if (!s || !data || apply > 1) return E_INVALIDARG;
    source_params p = apply && s->pending.size ? s->pending : s->current;
    memcpy((char *)&p + offset, data, bytes);
    if (!valid_source(&p)) return E_INVALIDARG;
    if (apply) {
        s->pending = p;
        sources_pending = 1;
    } else {
        s->current = p;
        if (s->pending.size) memcpy((char *)&s->pending + offset, data, bytes);
        spatialize(s);
    }
    return DS_OK;
}
static uint32_t set_listener(size_t offset, size_t bytes, uint32_t apply, const void *data) {
    if (!fam_com_host(A32(0)) || !data || apply > 1) return E_INVALIDARG;
    listener_params p = apply && pending_listener.size ? pending_listener : g_l;
    memcpy((char *)&p + offset, data, bytes);
    if (!valid_listener(&p)) return E_INVALIDARG;
    if (apply) pending_listener = p;
    else {
        g_l = p;
        if (pending_listener.size) memcpy((char *)&pending_listener + offset, data, bytes);
        spatialize_all();
    }
    return DS_OK;
}
static void l_Commit(void) {
    if (!fam_com_host(A32(0))) RET(E_INVALIDARG, 1);
    if (pending_listener.size) {
        g_l = pending_listener;
        pending_listener.size = 0;
    }
    if (sources_pending) {
        for (int i = 0; i < MAXB; i++) {
            sbuf *s = &g_b[i];
            if (!s->buf || !s->pending.size) continue;
            s->current = s->pending;
            s->pending.size = 0;
        }
        sources_pending = 0;
    }
    spatialize_all();
    RET(DS_OK, 1);
}
static void d3_SetAllParameters(void) {
    RET(set_source(0, sizeof(source_params), A32(2), APTR(1)), 3);
}
static void l_SetAllParameters(void) {
    RET(set_listener(0, sizeof(listener_params), A32(2), APTR(1)), 3);
}
static void d3_GetAllParameters(void) {
    sbuf *s = of3d();
    if (!s || !A32(1) || MEM32(A32(1)) != sizeof s->current) RET(E_INVALIDARG, 2);
    memcpy(APTR(1), &s->current, sizeof s->current);
    RET(DS_OK, 2);
}
static void l_GetAllParameters(void) {
    if (!fam_com_host(A32(0)) || !A32(1) || MEM32(A32(1)) != sizeof g_l) RET(E_INVALIDARG, 2);
    memcpy(APTR(1), &g_l, sizeof g_l);
    RET(DS_OK, 2);
}

/* Scalar and vector properties have matching getters and setters. */
#define SOURCE_PROPERTY(name, field) \
    static void d3_Get##name(void) { \
        sbuf *s = of3d(); \
        if (!s || !A32(1)) RET(E_INVALIDARG, 2); \
        memcpy(APTR(1), &s->current.field, sizeof s->current.field); \
        RET(DS_OK, 2); \
    } \
    static void d3_Set##name(void) { \
        const int n = sizeof(g_b[0].current.field) / 4; \
        RET(set_source(offsetof(source_params, field), n * 4, A32(n + 1), hle_ptr(g_esp + 8)), n + 2); \
    }
SOURCE_PROPERTY(Position, pos)
SOURCE_PROPERTY(Velocity, velocity)
SOURCE_PROPERTY(MinDistance, minD)
SOURCE_PROPERTY(MaxDistance, maxD)
SOURCE_PROPERTY(ConeOrientation, cone)
SOURCE_PROPERTY(ConeOutsideVolume, outside_volume)
SOURCE_PROPERTY(Mode, mode)
#undef SOURCE_PROPERTY

#define LISTENER_PROPERTY(name, field) \
    static void l_Get##name(void) { \
        if (!fam_com_host(A32(0)) || !A32(1)) RET(E_INVALIDARG, 2); \
        memcpy(APTR(1), &g_l.field, sizeof g_l.field); \
        RET(DS_OK, 2); \
    } \
    static void l_Set##name(void) { \
        const int n = sizeof(g_l.field) / 4; \
        RET(set_listener(offsetof(listener_params, field), n * 4, A32(n + 1), hle_ptr(g_esp + 8)), n + 2); \
    }
LISTENER_PROPERTY(Position, pos)
LISTENER_PROPERTY(Velocity, velocity)
LISTENER_PROPERTY(DistanceFactor, dist_factor)
LISTENER_PROPERTY(DopplerFactor, doppler)
LISTENER_PROPERTY(RolloffFactor, rolloff)
#undef LISTENER_PROPERTY

static void d3_GetConeAngles(void) {
    sbuf *s = of3d();
    if (!s || !A32(1) || !A32(2)) RET(E_INVALIDARG, 3);
    MEM32(A32(1)) = s->current.angles[0];
    MEM32(A32(2)) = s->current.angles[1];
    RET(DS_OK, 3);
}
static void d3_SetConeAngles(void) {
    RET(set_source(offsetof(source_params, angles), 8, A32(3), hle_ptr(g_esp + 8)), 4);
}
static void l_GetOrientation(void) {
    if (!fam_com_host(A32(0)) || !A32(1) || !A32(2)) RET(E_INVALIDARG, 3);
    memcpy(APTR(1), g_l.front, 12);
    memcpy(APTR(2), g_l.top, 12);
    RET(DS_OK, 3);
}
static void l_SetOrientation(void) {
    RET(set_listener(offsetof(listener_params, front), 24, A32(7), hle_ptr(g_esp + 8)), 8);
}
static void d3_AddRef(void) {
    uint32_t b = (uint32_t)(uintptr_t)fam_com_host(A32(0));
    RET(b ? ++MEM32(b + 4) : 0, 1);
}
static void d3_Release(void) {                       /* the parent buffer's Release, same stack shape */
    uint32_t b = (uint32_t)(uintptr_t)fam_com_host(A32(0));
    if (!b) RET(0, 1);
    MEM32(g_esp + 4) = b;
    f_b_Release();
}

static void d3_QueryInterface(void) {                /* to the buffer's own QueryInterface */
    uint32_t b = (uint32_t)(uintptr_t)fam_com_host(A32(0));
    if (!b) { if (A32(2)) MEM32(A32(2)) = 0; RET(E_NOINTERFACE, 3); }
    MEM32(g_esp + 4) = b;
    f_b_QueryInterface();
}

static void build_vtables(void) {
    if (g_ds_vt) return;
    static const fam_method ds[] = {
        { IDIRECTSOUND8_QueryInterface, f_ds_QueryInterface }, { IDIRECTSOUND8_AddRef, f_ds_AddRef },
        { IDIRECTSOUND8_Release, f_ds_Release }, { IDIRECTSOUND8_CreateSoundBuffer, f_ds_CreateSoundBuffer },
        { IDIRECTSOUND8_GetCaps, f_ds_GetCaps }, { IDIRECTSOUND8_DuplicateSoundBuffer, f_ds_DuplicateSoundBuffer8 },
        { IDIRECTSOUND8_SetCooperativeLevel, f_ds_SetCooperativeLevel }, { IDIRECTSOUND8_Compact, f_ds_Compact },
        { IDIRECTSOUND8_GetSpeakerConfig, f_ds_GetSpeakerConfig }, { IDIRECTSOUND8_SetSpeakerConfig, f_ds_SetSpeakerConfig },
        { IDIRECTSOUND8_Initialize, f_ds_Initialize }, { IDIRECTSOUND8_VerifyCertification, f_ds_VerifyCertification },
        { 0, 0 } };
    static const fam_method b[] = {
        { IDIRECTSOUNDBUFFER8_QueryInterface, f_b_QueryInterface }, { IDIRECTSOUNDBUFFER8_AddRef, f_b_AddRef },
        { IDIRECTSOUNDBUFFER8_Release, f_b_Release }, { IDIRECTSOUNDBUFFER8_GetCaps, f_b_GetCaps },
        { IDIRECTSOUNDBUFFER8_GetCurrentPosition, f_b_GetCurrentPosition }, { IDIRECTSOUNDBUFFER8_GetFormat, f_b_GetFormat },
        { IDIRECTSOUNDBUFFER8_GetVolume, f_b_GetVolume }, { IDIRECTSOUNDBUFFER8_GetPan, f_b_GetPan },
        { IDIRECTSOUNDBUFFER8_GetFrequency, f_b_GetFrequency }, { IDIRECTSOUNDBUFFER8_GetStatus, f_b_GetStatus },
        { IDIRECTSOUNDBUFFER8_Initialize, f_b_Initialize }, { IDIRECTSOUNDBUFFER8_Lock, f_b_Lock },
        { IDIRECTSOUNDBUFFER8_Play, f_b_Play }, { IDIRECTSOUNDBUFFER8_SetCurrentPosition, f_b_SetCurrentPosition },
        { IDIRECTSOUNDBUFFER8_SetFormat, f_b_SetFormat }, { IDIRECTSOUNDBUFFER8_SetVolume, f_b_SetVolume },
        { IDIRECTSOUNDBUFFER8_SetPan, f_b_SetPan }, { IDIRECTSOUNDBUFFER8_SetFrequency, f_b_SetFrequency },
        { IDIRECTSOUNDBUFFER8_Stop, f_b_Stop }, { IDIRECTSOUNDBUFFER8_Unlock, f_b_Unlock },
        { IDIRECTSOUNDBUFFER8_Restore, f_b_Restore }, { IDIRECTSOUNDBUFFER8_SetFX, f_b_SetFX },
        { 0, 0 } };
    static const fam_method d3[] = {
        { IDIRECTSOUND3DBUFFER_QueryInterface, d3_QueryInterface },
        { IDIRECTSOUND3DBUFFER_AddRef, d3_AddRef }, { IDIRECTSOUND3DBUFFER_Release, d3_Release },
#define SOURCE_METHODS(name) { IDIRECTSOUND3DBUFFER_Get##name, d3_Get##name }, { IDIRECTSOUND3DBUFFER_Set##name, d3_Set##name }
        SOURCE_METHODS(AllParameters), SOURCE_METHODS(Position), SOURCE_METHODS(Velocity),
        SOURCE_METHODS(MinDistance), SOURCE_METHODS(MaxDistance), SOURCE_METHODS(Mode),
        SOURCE_METHODS(ConeAngles), SOURCE_METHODS(ConeOrientation), SOURCE_METHODS(ConeOutsideVolume),
#undef SOURCE_METHODS
        { 0, 0 } };
    static const fam_method l[] = {
        { IDIRECTSOUND3DLISTENER_QueryInterface, d3_QueryInterface },
        { IDIRECTSOUND3DLISTENER_AddRef, d3_AddRef }, { IDIRECTSOUND3DLISTENER_Release, d3_Release },
#define LISTENER_METHODS(name) { IDIRECTSOUND3DLISTENER_Get##name, l_Get##name }, { IDIRECTSOUND3DLISTENER_Set##name, l_Set##name }
        LISTENER_METHODS(AllParameters), LISTENER_METHODS(Position), LISTENER_METHODS(Velocity),
        LISTENER_METHODS(Orientation), LISTENER_METHODS(RolloffFactor), LISTENER_METHODS(DistanceFactor),
        LISTENER_METHODS(DopplerFactor),
#undef LISTENER_METHODS
        { IDIRECTSOUND3DLISTENER_CommitDeferredSettings, l_Commit }, { 0, 0 } };
    g_ds_vt = fam_iface_vtable(&DS8_iface, ds);
    g_b_vt = fam_iface_vtable(&DSB8_iface, b);
    fam_iface_vtable(&DS3D_iface, d3);
    fam_iface_vtable(&DSL_iface, l);
}

static void s_DirectSoundCreate8(void) {   /* (guid, IDirectSound8**, outer) */
    build_vtables();
    uint32_t a[3] = { A32(0), A32(1), A32(2) };
    uint32_t r = hle_call_guest(shim("DirectSoundCreate"), 3, a);
    if (r == DS_OK && A32(1) && MEM32(A32(1))) MEM32(MEM32(A32(1))) = g_ds_vt;
    fprintf(stderr, "[dsound8] DirectSoundCreate8 -> 0x%08X\n", r);
    RET(r, 3);
}

static const win32hle_shim g_ds8[] = { { "dsound.dll#11", s_DirectSoundCreate8 }, { "DirectSoundCreate8", s_DirectSoundCreate8 }, { 0, 0 } };
void fam_register_dsound8(void) { win32hle_register(g_ds8); }
