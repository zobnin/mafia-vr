// Exercise the guest vtables and the actual mixer without SDL hardware or game data.
#include "../../third_party/pcrecomp/win32hle/dsound.c"
#include "dsound_slots.h"
#include <assert.h>

extern uint64_t hle_mem_small_used, hle_mem_large_live;
void fam_register_vorbis(void);
void fam_register_dsound8(void);

static FILE *ogg;
static void read_ogg(void) {
    g_eax = (uint32_t)fread(APTR(0), A32(1), A32(2), ogg);
    g_esp += 4; // cdecl
}
const recomp_dispatch_entry_t recomp_dispatch_table[] = {{0x1000, read_ogg}};
const uint32_t recomp_dispatch_count = 1;

#define CALL(va, ...) hle_call_guest(va, sizeof((uint32_t[]){__VA_ARGS__}) / 4, (uint32_t[]){__VA_ARGS__})
#define METHOD(obj, slot, ...) CALL(MEM32(MEM32(obj) + 4*(slot)), obj, ##__VA_ARGS__)
#define DS(name, ...) METHOD(ds, IDIRECTSOUND8_##name, ##__VA_ARGS__)
#define B(obj, name, ...) METHOD(obj, IDIRECTSOUNDBUFFER8_##name, ##__VA_ARGS__)
#define S(obj, name, ...) METHOD(obj, IDIRECTSOUND3DBUFFER_##name, ##__VA_ARGS__)
#define L(name, ...) METHOD(listener, IDIRECTSOUND3DLISTENER_##name, ##__VA_ARGS__)
#define OV(name, ...) CALL(hle_resolve("vorbisfile.dll!ov_" #name), __VA_ARGS__)

static uint32_t ds, desc, result, iid, listener;
static uint32_t bits(float v) {
    uint32_t u;
    memcpy(&u, &v, 4);
    return u;
}
static uint32_t make(void) {
    assert(!DS(CreateSoundBuffer, desc, result, 0));
    return MEM32(result);
}
static uint32_t query(uint32_t b, uint32_t id) {
    MEM32(iid) = id;
    assert(!B(b, QueryInterface, iid, result));
    return MEM32(result);
}
static uint32_t source(uint32_t b) { return query(b, 0x279AFA86); }

static void copy_and_gain(void) {
    uint32_t a = make(), s = source(a);
    assert(!B(a, SetVolume, -1200));
    assert(!B(a, SetPan, 200));
    assert(!B(a, SetFrequency, 33230));
    assert(!B(a, GetFormat, result, 18, 0));
    assert(MEM32(result + 4) == 22050 && MEM32(result + 8) == 44100);
    assert(!S(s, SetPosition, 0, 0, bits(2), 0));
    assert(!S(s, SetPosition, bits(2), 0, 0, 1));
    assert(!B(a, Play, 0, 0, 1));
    assert(!DS(DuplicateSoundBuffer, a, result));
    uint32_t b = MEM32(result), t = source(b);
    assert(t != s && !hle_dsound_is_playing(b));
    assert(!B(b, GetVolume, result) && (int)MEM32(result) == -1200);
    assert(!B(b, GetPan, result) && MEM32(result) == 200);
    assert(!B(b, GetFrequency, result) && MEM32(result) == 33230);
    assert(!B(b, SetFrequency, 0));
    assert(!B(b, GetFrequency, result) && MEM32(result) == 22050);
    assert(!B(b, Play, 0, 0, 1));
    assert(buf_of(b)->gl == buf_of(a)->gl && buf_of(b)->gr == buf_of(a)->gr);
    assert(B(b, SetVolume, 1200) == DSERR_INVALIDPARAM);
    assert(B(b, SetVolume, -10001) == DSERR_INVALIDPARAM);
    assert(B(b, SetPan, -10001) == DSERR_INVALIDPARAM);
    assert(B(b, SetPan, 10001) == DSERR_INVALIDPARAM);
    assert(CALL(hle_resolve("IDirectSoundBuffer::SetVolume"), b, 1) == DSERR_INVALIDPARAM);
    assert(CALL(hle_resolve("IDirectSoundBuffer::SetPan"), b, -10001) == DSERR_INVALIDPARAM);
    assert(buf_of(a)->gl == buf_of(b)->gl && buf_of(b)->pan == 200);
    assert(!S(t, GetPosition, result) && !MEM32(result) && MEM32(result + 8) == bits(2));
    assert(!B(b, SetVolume, -400)); // unrelated immediate edit
    assert(!S(s, SetPosition, 0, 0, bits(3), 0)); // supersede only a's pending position
    assert(!L(CommitDeferredSettings));
    assert(buf_of(b)->pan == 3200 && buf_of(a)->pan == 200);
    assert(buf_of(b)->volume == -1002 && buf_of(a)->volume == -2154);
    assert(S(s, Release) == 1 && !B(a, Release));
    assert(!B(a, GetStatus, result) && !MEM32(result)); // LS3D's late query
    assert(S(s, GetPosition, result) == DSERR_INVALIDPARAM);
    assert(hle_dsound_is_playing(b) && *buf_of(b)->data_refs == 1);
    assert(S(t, Release) == 1 && !B(b, Release));
}

static void spatial(void) {
    uint32_t b = make(), t = source(b);
    dsbuf *v = buf_of(b);
    assert(!S(t, SetPosition, 0, 0, bits(1), 0));
    assert(!B(b, Play, 0, 0, 1));
    assert(!S(t, SetVelocity, 0, 0, bits(-50), 1));
    assert(!S(t, SetConeAngles, 30, 90, 1));
    assert(!S(t, SetConeOutsideVolume, -1600, 1));
    assert(!L(SetVelocity, 0, 0, bits(20), 1));
    assert(!L(SetDistanceFactor, bits(.5f), 0));
    assert(!S(t, SetMinDistance, bits(2), 0));
    assert(!L(GetVelocity, result) && !MEM32(result + 8));
    assert(v->volume == 0 && v->pitch == 1);
    assert(!L(CommitDeferredSettings));
    assert(!S(t, GetConeAngles, result, result+4));
    assert(MEM32(result) == 30 && MEM32(result + 4) == 90);
    assert(v->volume == -1600 && fabsf(v->pitch - 353.f/318.f) < 1e-5f);
    assert(!B(b, GetFrequency, result) && MEM32(result) == 22050);
    assert(!B(b, GetCurrentPosition, result, result + 4));
    assert(MEM32(result + 4) == ((unsigned)(220.5 * 353/318) * 2) % 128);
    assert(!L(SetVelocity, 0, 0, bits(-50), 0) && v->pitch == 1);
    assert(!S(t, SetConeOrientation, 0, 0, bits(-1), 0) && v->volume == 0);
    assert(!S(t, SetConeOrientation, bits(.5), 0, bits(-.8660254), 0));
    assert(abs(v->volume + 800) <= 1);
    assert(!S(t, SetMode, 1, 0) && v->pitch > 1 && !v->world);
    assert(!L(SetDopplerFactor, 0, 0) && v->pitch == 1);
    assert(!L(SetDopplerFactor, bits(1), 0));
    assert(!S(t, SetMode, 2, 0) && v->volume == 0 && v->pitch == 1);
    assert(S(t, SetMode, 3, 0) == DSERR_INVALIDPARAM);
    assert(S(t, SetPosition, bits(NAN), 0, 0, 0) == DSERR_INVALIDPARAM);
    MEM32(result) = 64;
    assert(!S(t, GetAllParameters, result));
    assert(MEM32(result + 24) == bits(-50) && MEM32(result + 52) == bits(2));
    MEM32(result + 60) = 0;
    assert(!S(t, SetAllParameters, result, 1));
    assert(!L(GetAllParameters, result));
    assert(MEM32(result + 24) == bits(-50) && MEM32(result + 52) == bits(.5f));
    MEM32(result + 4) = bits(1);
    assert(!L(SetAllParameters, result, 1));
    assert(!L(GetPosition, result) && !MEM32(result));
    assert(!L(CommitDeferredSettings) && v->pan < 0 && v->world);
    assert(S(t, Release) == 1 && !B(b, Release));
}

static void *finish_one_shot(void *unused) {
    int16_t out[256][2];
    mix(unused, (Uint8 *)out, sizeof out);
    return NULL;
}
static void playback_status(void) {
    // Under ThreadSanitizer this also checks the race with a natural stop.
    uint32_t b = make();
    assert(!B(b, Play, 0, 0, 0));
    pthread_t thread;
    assert(!pthread_create(&thread, NULL, finish_one_shot, NULL));
    assert(!B(b, GetCurrentPosition, result, result + 4));
    assert(!B(b, GetStatus, result));
    int playing = hle_dsound_is_playing(b);
    assert(!playing || MEM32(result) == DSBSTATUS_PLAYING);
    assert(!pthread_join(thread, NULL));
    assert(!hle_dsound_is_playing(b));
    assert(!B(b, GetStatus, result) && !MEM32(result));
    assert(!B(b, Release));
}

static void release_cycles(void) {
    for (int i = 0; i < MAX_BUFS; i++) {
        uint32_t b = make(), t = source(b);
        assert(B(b, Release) == 1);
        assert(!S(t, Release));
    }
}
static void pool(void) {
    release_cycles(); // fill delayed reuse rings
    uint64_t base = hle_mem_small_used;
    release_cycles();
    assert(hle_mem_small_used == base);
    uint32_t ids[MAX_BUFS];
    ids[0] = make();
    for (int i = 1; i < MAX_BUFS; ++i) {
        assert(!DS(DuplicateSoundBuffer, ids[0], result));
        ids[i] = MEM32(result);
    }
    assert(DS(DuplicateSoundBuffer, ids[0], result) && !MEM32(result));
    assert(*buf_of(ids[0])->data_refs == MAX_BUFS);
    for (int i = 0; i < MAX_BUFS; ++i) assert(!B(ids[i], Release));
    assert(hle_mem_small_used == base);
}
static void music(const char *file) {
    uint32_t vf = hle_va(hle_alloc(2048));
    ogg = fopen(file, "rb");
    assert(ogg);
    uint64_t base = hle_mem_small_used, big = hle_mem_large_live;
    for (int i = 0; i < 100; i++) {
        rewind(ogg);
        assert(!OV(open_callbacks, 1, vf, 0, 0, 0x1000, 0, 0, 0));
        assert(OV(info, vf, -1));
        assert((int)OV(read, vf, result, 64, 0, 2, 1, 0) > 0);
        assert(!OV(clear, vf) && !MEM32(vf));
    }
    assert(!fseek(ogg, 0, SEEK_END));
    assert(OV(open_callbacks, 1, vf, 0, 0, 0x1000, 0, 0, 0) && !MEM32(vf));
    assert(hle_mem_small_used == base && hle_mem_large_live == big);
    fclose(ogg);
    hle_free(hle_ptr(vf));
}
static void movie(void) {
    int id = hle_audio_stream_open(22050, 2);
    assert(id >= 0);
    g_stream[id].rd = g_stream[id].wr = UINT32_MAX;
    int16_t input[] = {0, 0, 16384, -16384, 0, 0, -16384, 16384};
    int16_t out[LOOKAHEAD + 9][2];
    hle_audio_stream_push(id, input, 4);
    mix(NULL, (Uint8 *)out, sizeof out);
    int expected[] = {0, 8191, 16383, 8191, 0, -8191, -16383, -16383, 0};
    for (int t = 0; t < 9; ++t) {
        assert(out[LOOKAHEAD+t][0] == expected[t]);
        assert(out[LOOKAHEAD+t][1] == -expected[t]);
    }
    assert(!hle_audio_stream_queued(id));
    hle_audio_stream_close(id);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    hle_mem_init();
    assert(hle_vm_reserve(0x101c0000, 65536)); // LS3D voice lists
    win32hle_register(win32hle_dsound);
    fam_register_dsound8();
    fam_register_vorbis();
    g_audio_ok = 1;
    result = hle_va(hle_alloc(64));
    desc = hle_va(hle_alloc(40));
    iid = hle_va(hle_alloc(16));
    assert(!CALL(hle_resolve("DirectSoundCreate8"), 0, result, 0));
    ds = MEM32(result);
    MEM32(desc) = 36;
    MEM32(desc + 4) = DSBCAPS_PRIMARYBUFFER | 0x10;
    uint32_t primary = make();
    listener = query(primary, 0x279AFA84);
    uint32_t w = hle_va(hle_alloc(18));
    MEM32(desc + 4) = 0x400b0;
    MEM32(desc + 8) = 128;
    MEM32(desc + 16) = w;
    MEM16(w) = 1;
    MEM16(w + 2) = 1;
    MEM32(w + 4) = 22050;
    MEM16(w + 12) = 2;
    MEM16(w + 14) = 16;
    copy_and_gain();
    spatial();
    playback_status();
    assert(L(Release) == 1 && !B(primary, Release));
    pool();
    music(argv[1]);
    movie();
    assert(!DS(Release));
    puts("DirectSound buffers, 3D, pool exhaustion, Vorbis and movie streams passed");
}
