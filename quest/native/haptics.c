/* Mafia 1.2 creates four player effects at 0x5877A0 and five car effects
 * at 0x41EB00. Use IJoy's actual DirectInput calls, including the gain
 * changes after Start and the playing status queried by C_car::Update. */
#include <math.h>
#include <string.h>
#include <SDL2/SDL_timer.h>
#include "com.h"
#include "haptics.h"

enum { CONSTANT, RAMP, SQUARE, SINE, SPRING = 7, FRICTION = 10 };
enum { DURATION = 1, GAIN = 4, DIRECTION = 0x40, TYPE_PARAMS = 0x100 };
static const uint32_t types[] = { CONSTANT, RAMP, SQUARE, SINE, SPRING, FRICTION };
static const uint32_t guid[] = { 0x13541c20, 0x11d08e33, 0xa000d09a, 0x356ea0c9 };

// Guest COM object. All references, including the list links, are 32-bit VAs.
typedef struct {
    uint32_t vtable, refs, next, type;
    uint32_t duration_us, start_ms, period_us, pulse_ms;
    float gain, magnitude, ramp_end;
    int playing;
} Effect;
static uint32_t first;

void quest_enum_effects(void) {
    // IJoy 0x11105CD0 compares the GUID then copies the entire DIEFFECTINFOA.
    uint32_t info = hle_va(hle_alloc(0x124));
    memcpy(hle_ptr(info + 4), guid, sizeof guid);
    MEM32(info) = 0x124;
    MEM32(info + 24) = MEM32(info + 28) = DURATION | GAIN | DIRECTION | TYPE_PARAMS;
    uint32_t args[] = { info, A32(2) };
    for (unsigned i = 0; i < sizeof types / sizeof *types; i++) {
        uint32_t type = types[i];
        MEM32(info + 4) = guid[0] + type;
        MEM32(info + 20) = type < SQUARE ? type + 1 : type <= SINE ? 3 : 4;
        if (!hle_call_guest(A32(1), 2, args)) break;
    }
    hle_free(hle_ptr(info));
    RET(S_OK, 4);
}

static void release_effect(void) {
    uint32_t obj = A32(0), refs = fam_com_release(obj);
    if (!refs) {
        uint32_t *link = &first;
        while (*link && *link != obj) link = &((Effect *)hle_ptr(*link))->next;
        if (*link) *link = ((Effect *)hle_ptr(obj))->next;
        hle_com_free(obj);
    }
    RET(refs, 1);
}

static int playing(Effect *e, uint32_t now) {
    if (e->duration_us != UINT32_MAX && (uint64_t)(now - e->start_ms) * 1000 >= e->duration_us)
        e->playing = 0;
    return e->playing;
}

static void start_pulse(Effect *e) {
    e->start_ms = SDL_GetTicks();
    // An infinite car sine stays active for IJoy. Play just the first
    // cycle on Touch. Later RPM/road updates must not extend the pulse.
    e->pulse_ms = e->period_us / 1000;
    if (e->pulse_ms > 200) e->pulse_ms = 200;
}

static void parameters(Effect *e, uint32_t p, uint32_t flags) {
    // 32-bit DIEFFECT. Copy values now, the caller reuses both buffers.
    if (flags & DURATION) e->duration_us = MEM32(p + 8);
    if (flags & GAIN) {
        uint32_t gain = MEM32(p + 16);
        if (e->playing && e->duration_us == UINT32_MAX && !e->gain && gain)
            start_pulse(e);
        e->gain = fminf(1, gain / 10000.f);
    }
    if (!(flags & TYPE_PARAMS)) return;
    uint32_t size = MEM32(p + 44), data = MEM32(p + 48);
    if (!data || size < 4) return;
    // Spring and friction are wheel resistance. Keep their state for IJoy
    // without turning steering forces into a constant vibration.
    if (e->type >= SPRING) return;
    e->magnitude = (int32_t)MEM32(data) / 10000.f;
    if (e->type == RAMP && size >= 8) e->ramp_end = (int32_t)MEM32(data + 4) / 10000.f;
    if (e->type >= SQUARE && size >= 16) e->period_us = MEM32(data + 12);
}

static void set_parameters(void) {
    if (!A32(1)) RET(E_INVALIDARG, 3);
    parameters(APTR(0), A32(1), A32(2));
    RET(S_OK, 3);
}

static void start_effect(void) {
    Effect *e = APTR(0);
    start_pulse(e);
    e->playing = 1;
    RET(S_OK, 3);
}

static void stop_effect(void) {
    Effect *e = APTR(0);
    e->playing = 0;
    RET(S_OK, 1);
}

static void effect_status(void) {
    MEM32(A32(1)) = playing(APTR(0), SDL_GetTicks()); // DIEGES_PLAYING
    RET(S_OK, 2);
}

static void download(void) { RET(S_OK, 1); }
static void unsupported2(void) { RET(0x80004001u, 2); }
static void unsupported3(void) { RET(0x80004001u, 3); }
static void unsupported4(void) { RET(0x80004001u, 4); }

void quest_create_effect(void) {
    static const win32hle_shim methods[] = {
        {"IDirectInputEffect::QueryInterface", hle_com_QueryInterface},
        {"IDirectInputEffect::AddRef", hle_com_AddRef},
        {"IDirectInputEffect::Release", release_effect},
        {"IDirectInputEffect::Initialize", unsupported4},
        {"IDirectInputEffect::GetEffectGuid", unsupported2},
        {"IDirectInputEffect::GetParameters", unsupported3},
        {"IDirectInputEffect::SetParameters", set_parameters},
        {"IDirectInputEffect::Start", start_effect},
        {"IDirectInputEffect::Stop", stop_effect},
        {"IDirectInputEffect::GetEffectStatus", effect_status},
        {"IDirectInputEffect::Download", download},
        {"IDirectInputEffect::Unload", stop_effect},
        {"IDirectInputEffect::Escape", unsupported2},
        {0, 0}
    };
    static uint32_t vtable;
    if (!A32(1) || !A32(2) || !A32(3)) RET(E_INVALIDARG, 5);
    uint32_t type = MEM32(A32(1)) - guid[0];
    if (type > SINE && type != SPRING && type != FRICTION) RET(E_INVALIDARG, 5);
    if (!vtable) vtable = hle_com_vtable(methods);
    uint32_t obj = hle_com_new(vtable, sizeof(Effect));
    Effect *e = hle_ptr(obj);
    e->type = type;
    parameters(e, A32(2), DURATION | GAIN | TYPE_PARAMS);
    e->next = first;
    first = obj;
    MEM32(A32(3)) = obj;
    RET(S_OK, 5);
}

void quest_cancel_haptics(void) {
    for (Effect *e = hle_ptr(first); e; e = hle_ptr(e->next)) e->playing = 0;
}

void quest_force_command(void) {
    // RESET, STOPALL, PAUSE, SETACTUATORSOFF
    if (A32(1) & (1 | 2 | 4 | 32)) quest_cancel_haptics();
    RET(S_OK, 2);
}

QuestPulse quest_haptics(uint32_t now) {
    QuestPulse best = {0};
    for (Effect *e = hle_ptr(first); e; e = hle_ptr(e->next)) {
        if (!playing(e, now) || !e->gain || e->type >= SPRING) continue;
        uint32_t ms = e->duration_us == UINT32_MAX ? e->pulse_ms : e->duration_us / 1000;
        uint32_t elapsed = now - e->start_ms;
        if (elapsed >= ms) continue;
        float magnitude = e->magnitude;
        if (e->type == RAMP) magnitude += (e->ramp_end - magnitude) * elapsed / ms;
        float amplitude = e->gain * fminf(1, fabsf(magnitude));
        if (amplitude > best.amplitude) best = (QuestPulse){amplitude, e->start_ms + ms};
    }
    return best;
}
