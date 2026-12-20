// Exercise the 32-bit DirectInput ABI used by IJoy without game files.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "win32hle.h"
#include "haptics.h"

static uint32_t now = UINT32_MAX - 40, params, data, result, guids[11];
uint32_t SDL_GetTicks(void) { return now; }

static void enumerate(void) {
    uint32_t info = A32(0), type = MEM32(info + 4) - 0x13541c20;
    assert(MEM32(info) == 0x124 && type < 11 && !guids[type]);
    assert((MEM32(info + 28) & 0x105) == 0x105);
    guids[type] = hle_va(hle_alloc(16));
    memcpy(hle_ptr(guids[type]), hle_ptr(info + 4), 16);
    RET(1, 2);
}

enum { ENUM = 0x1000, CALLBACK, CREATE, COMMAND };
const recomp_dispatch_entry_t recomp_dispatch_table[] = {
    {ENUM, quest_enum_effects}, {CALLBACK, enumerate},
    {CREATE, quest_create_effect}, {COMMAND, quest_force_command}
};
const uint32_t recomp_dispatch_count = 4;

static uint32_t create(int type, uint32_t us) {
    assert(guids[type]);
    MEM32(params + 8) = us;
    MEM32(params + 16) = 10000;
    MEM32(data) = 10000;
    MEM32(data + 4) = (uint32_t)-10000;
    MEM32(data + 12) = 90000;
    uint32_t args[] = {0, guids[type], params, result, 0};
    assert(!hle_call_guest(CREATE, 5, args));
    return MEM32(result);
}

static void method(uint32_t obj, int slot, int n, uint32_t a, uint32_t b) {
    uint32_t args[] = {obj, a, b};
    assert(!hle_call_guest(MEM32(MEM32(obj) + 4 * slot), n + 1, args));
}
static void start(uint32_t obj) { method(obj, 7, 2, 1, 0); }
static void gain(uint32_t obj, unsigned level) {
    MEM32(params + 16) = level;
    method(obj, 6, 2, params, 0x40000004);
}
static int playing(uint32_t obj) {
    method(obj, 9, 1, result, 0);
    return MEM32(result);
}

int main(void) {
    hle_mem_init();
    params = hle_va(hle_alloc(56));
    data = hle_va(hle_alloc(16));
    result = hle_va(hle_alloc(4));
    MEM32(params) = 56;
    MEM32(params + 44) = 16;
    MEM32(params + 48) = data;
    assert(!hle_call_guest(ENUM, 4, (uint32_t[]){0, CALLBACK, 0, 0}));
    uint32_t shot = create(0, 120000), hit = create(0, 200000), car = create(2, 300000);
    assert(!quest_haptics(now).amplitude);
    MEM32(params + 8) = 80000;
    method(shot, 6, 2, params, 0x40000001);
    start(shot);
    gain(shot, 5000);
    assert(quest_haptics(now).end_ms == now + 80);
    start(hit);
    assert(quest_haptics(now).amplitude == 1);
    method(hit, 8, 0, 0, 0);
    assert(quest_haptics(now).amplitude == .5f);
    now += 80; // SDL tick counter wraps.
    assert(!playing(shot) && !quest_haptics(now).amplitude);
    start(car);
    assert(quest_haptics(now).end_ms == now + 300);
    method(car, 11, 0, 0, 0);
    assert(!playing(car));

    uint32_t ramp = create(1, 400000), road = create(3, UINT32_MAX);
    uint32_t spring = create(7, UINT32_MAX), friction = create(10, UINT32_MAX);
    start(spring);
    start(friction);
    assert(playing(spring) && playing(friction) && !quest_haptics(now).amplitude);
    start(ramp);
    now += 100;
    assert(quest_haptics(now).amplitude == .5f);
    method(ramp, 2, 0, 0, 0); // Release a playing effect in the middle of the list.
    assert(!quest_haptics(now).amplitude);
    start(road);
    assert(quest_haptics(now).end_ms == now + 90);
    now += 100;
    MEM32(data + 12) = 200000;
    method(road, 6, 2, params, 0x40000100);
    assert(playing(road) && !quest_haptics(now).amplitude);
    gain(road, 0);
    gain(road, 5000);
    assert(quest_haptics(now).amplitude == .5f);
    assert(!hle_call_guest(COMMAND, 2, (uint32_t[]){0, 2}));
    assert(!playing(road) && !playing(spring) && !quest_haptics(now).amplitude);
    uint32_t effects[] = {shot, hit, car, road, spring, friction};
    for (unsigned i = 0; i < sizeof effects / sizeof *effects; i++)
        method(effects[i], 2, 0, 0, 0);
    assert(!quest_haptics(now).amplitude);
    puts("Quest DirectInput haptics checks passed");
}
