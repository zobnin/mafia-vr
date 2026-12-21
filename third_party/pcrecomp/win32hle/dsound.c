/*
 * dsound.c - DirectSound on SDL2 audio: IDirectSound and IDirectSoundBuffer,
 * with a software mixer.
 *
 * A secondary buffer is guest memory the game Locks and writes, as it would
 * be on Windows; the mixer (SDL's audio thread) reads it at the buffer's
 * frequency, volume and pan and moves its play cursor in real time, so a
 * game that streams into a looping buffer by watching GetCurrentPosition
 * keeps doing so. The primary buffer is only its format: everything is mixed
 * at the device's rate. One mutex covers the buffers' state, between the
 * mixer and the shims.
 *
 * With no audio device (SDL_AUDIODRIVER=dummy, a headless box) SDL's dummy
 * driver still runs the callback in real time, so the cursors still move.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include <SDL2/SDL.h>
#include "win32hle.h"

#define DS_OK               0u
#define DSERR_INVALIDPARAM  0x80070057u
#define DSERR_NODRIVER      0x88780078u
#define DSERR_INVALIDCALL   0x88780032u
#define DSERR_PRIOLEVELNEEDED 0x88780046u
#define DSERR_BUFFERLOST    0x88780096u
#define DSBCAPS_PRIMARYBUFFER 0x00000001u
#define DSBPLAY_LOOPING     0x00000001u
#define DSBSTATUS_PLAYING   0x00000001u
#define DSBSTATUS_LOOPING   0x00000004u

#define OUT_RATE 44100

typedef struct {
    uint8_t *data;              /* the samples, guest-visible */
    int *data_refs;             /* shared with duplicates */
    uint32_t bytes, flags;
    int channels, bits, rate, block;
    int playing, looping, primary;
    double pos;                 /* the play cursor, in frames */
    int volume, pan;            /* hundredths of a dB; -10000..10000 */
    float gl, gr;
    /* [familia] Source format, requested rate and Doppler are independent. */
    int original_rate;
    float pitch;
    int world;
    float position[3];
} dsbuf;

static pthread_mutex_t g_mix = PTHREAD_MUTEX_INITIALIZER;
#define MAX_BUFS 4096   /* [familia] Mafia keeps hundreds of 3D sounds loaded per level (was 256) */
static dsbuf *g_buf[MAX_BUFS];
static SDL_AudioDeviceID g_dev;
static int g_audio_ok = -1;
static _Atomic float g_master = 1.0f;  /* [familia] read once per callback */
void hle_dsound_set_master(float gain) { g_master = gain; }

static void gains(dsbuf *b) {
    float v = b->volume <= -10000 ? 0.0f : powf(10.0f, (float)b->volume / 2000.0f);
    float l = 1.0f, r = 1.0f;
    if (b->pan < 0) r = b->pan <= -10000 ? 0.0f : powf(10.0f, (float)b->pan / 2000.0f);
    if (b->pan > 0) l = b->pan >= 10000 ? 0.0f : powf(10.0f, (float)-b->pan / 2000.0f);
    b->gl = v * l, b->gr = v * r;
}

static inline float sample(const dsbuf *b, uint32_t frame, int ch) {
    const uint8_t *p = b->data + (size_t)frame * (uint32_t)b->block + (b->channels > 1 ? (size_t)ch * (uint32_t)(b->bits / 8) : 0);
    return b->bits == 16 ? (float)*(const int16_t *)p / 32768.0f : ((float)*p - 128.0f) / 128.0f;
}

/* [familia] Keep the fractional cursor when pitch changes with engine RPM. */
static inline float interpolate(const dsbuf *b, uint32_t at, uint32_t next, float frac, int ch) {
    float x = sample(b, at, ch);
    return x + (sample(b, next, ch) - x) * frac;
}

static int audio_open(void);
static int audio_open_once(void) { return audio_open(); }

/* Host streams: PCM a host pushes (a movie's sound), mixed with the
 * buffers. A ring of interleaved s16 at the stream's rate, played at that
 * rate. */
#define MAX_STREAMS 4
#define STREAM_FRAMES (1 << 17)
static struct { int used, channels, rate; float gain; int16_t *ring; uint32_t rd, wr; double pos; } g_stream[MAX_STREAMS];
int hle_audio_stream_open(int rate, int channels) {
    if (rate <= 0 || channels < 1 || channels > 2 || !audio_open_once()) return -1;
    pthread_mutex_lock(&g_mix);
    int id = -1;
    for (int i = 0; i < MAX_STREAMS && id < 0; i++)
        if (!g_stream[i].used) {
            g_stream[i].ring = (int16_t *)calloc(STREAM_FRAMES * 2, 2);
            if (!g_stream[i].ring) break;
            id = i;
            g_stream[i].used = 1, g_stream[i].channels = channels, g_stream[i].rate = rate, g_stream[i].gain = 1.0f;
            g_stream[i].rd = g_stream[i].wr = 0, g_stream[i].pos = 0;
        }
    pthread_mutex_unlock(&g_mix);
    return id;
}
void hle_audio_stream_push(int id, const int16_t *pcm, int frames) {
    if (id < 0 || id >= MAX_STREAMS) return;
    pthread_mutex_lock(&g_mix);
    for (int f = 0; g_stream[id].used && f < frames && g_stream[id].wr - g_stream[id].rd < STREAM_FRAMES - 1; f++, g_stream[id].wr++) {
        uint32_t k = g_stream[id].wr % STREAM_FRAMES;
        g_stream[id].ring[2 * k] = pcm[f * g_stream[id].channels];
        g_stream[id].ring[2 * k + 1] = pcm[f * g_stream[id].channels + (g_stream[id].channels > 1)];
    }
    pthread_mutex_unlock(&g_mix);
}
int hle_audio_stream_queued(int id) {                    /* frames not yet played */
    if (id < 0 || id >= MAX_STREAMS) return 0;
    pthread_mutex_lock(&g_mix);
    int n = (int)(g_stream[id].wr - g_stream[id].rd);
    pthread_mutex_unlock(&g_mix);
    return n;
}
void hle_audio_stream_gain(int id, float gain) {  /* [familia] synchronized with mix */
    if (id < 0 || id >= MAX_STREAMS) return;
    pthread_mutex_lock(&g_mix);
    g_stream[id].gain = gain;
    pthread_mutex_unlock(&g_mix);
}
void hle_audio_stream_close(int id) {
    if (id < 0 || id >= MAX_STREAMS) return;
    pthread_mutex_lock(&g_mix);
    free(g_stream[id].ring);
    memset(&g_stream[id], 0, sizeof g_stream[id]);
    pthread_mutex_unlock(&g_mix);
}

static inline int16_t pcm16(float v) {  /* [familia] final conversion guard */
    return (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
}

/* [familia] Overlapping engine loops and traffic can exceed full scale.
 * Delay the mix by 64 frames (1.45 ms) and average the gain reduction over
 * that window. Holding each peak longer than the delay ensures the entire
 * ramp has taken effect by the time we play it. Link both ears to keep pan. */
#define LOOKAHEAD 64
static void output_mix(const float *acc, int16_t *out, int frames) {
    static struct { float l, r, reduction; } delay[LOOKAHEAD];
    static int head, hold;
    static float reduction;
    static double sum;
    const float release = 10.0f / OUT_RATE;  /* 100 ms time constant */
    const float master = g_master;
    for (int f = 0; f < frames; f++) {
        float l = acc[2 * f] * master, r = acc[2 * f + 1] * master;
        float peak = fmaxf(fabsf(l), fabsf(r));
        float needed = peak > 0.98f ? 1.0f - 0.98f / peak : 0.0f;
        if (hold) {
            hold--;
        } else {
            reduction *= 1.0f - release;
            if (reduction < 1e-6f) reduction = 0;
        }
        /* Renew the hold even for a slightly lower peak if the release
         * could fall below its required reduction during the delay. */
        if (needed > reduction * (1.0f - LOOKAHEAD * release)) {
            reduction = fmaxf(needed, reduction);
            hold = OUT_RATE / 50;  /* 20 ms across low engine notes */
        }

        float scale = (float)(1.0 - sum / LOOKAHEAD) * 32767.0f;
        out[2 * f] = pcm16(delay[head].l * scale);
        out[2 * f + 1] = pcm16(delay[head].r * scale);
        sum += (double)reduction - delay[head].reduction;
        delay[head].l = l;
        delay[head].r = r;
        delay[head].reduction = reduction;
        head = (head + 1) % LOOKAHEAD;
    }
}

/* [familia] LS3D layers several loops at exactly the same engine position.
 * Give those layers one source's gain budget, retaining their relative levels
 * and pan. Independent sounds and one-shots never share that budget. */
typedef struct { const float *position; float level; } loop_group;
static loop_group *group_loop(dsbuf *b, loop_group *groups, int *count) {
    if (!b->looping || !b->world) return NULL;
    int i = 0;
    while (i < *count && memcmp(groups[i].position, b->position, sizeof b->position)) i++;
    if (i == *count) groups[(*count)++] = (loop_group){b->position, 0};
    groups[i].level += fmaxf(b->gl, b->gr);
    return &groups[i];
}

static double playback_rate(const dsbuf *b) {
    return b->rate * (b->pitch > 0 ? (double)b->pitch : 1.0);
}

static void mix(void *ud, Uint8 *stream, int len) {
    (void)ud;
    int frames = len / 4;
    static float acc[2 * 8192];
    if (frames > 8192) frames = 8192;
    memset(acc, 0, sizeof(float) * 2 * (size_t)frames);
    /* [familia] Build the list once. Only actively playing loops are grouped. */
    static loop_group groups[MAX_BUFS];
    static struct { dsbuf *buf; loop_group *group; } voices[MAX_BUFS];
    int count = 0, ngroups = 0;
    pthread_mutex_lock(&g_mix);
    for (int i = 0; i < MAX_BUFS; i++) {
        dsbuf *b = g_buf[i];
        if (!b || !b->playing || b->primary || !b->block) continue;
        voices[count].buf = b;
        voices[count++].group = group_loop(b, groups, &ngroups);
    }
    for (int i = 0; i < count; i++) {
        dsbuf *b = voices[i].buf;
        loop_group *group = voices[i].group;
        float gain = group && group->level > 1.f ? 1.f / group->level : 1.f;
        float gl = b->gl * gain, gr = b->gr * gain;
        uint32_t nframes = b->bytes / (uint32_t)b->block;
        if (!nframes) { b->playing = 0; continue; }  /* [familia] no complete sample */
        double step = playback_rate(b) / OUT_RATE;
        for (int f = 0; f < frames && b->playing; f++) {
            uint32_t at = (uint32_t)b->pos;
            if (at >= nframes) {
                if (b->looping) { b->pos -= nframes; at = (uint32_t)b->pos; if (at >= nframes) b->pos = 0, at = 0; }
                else { b->playing = 0; b->pos = 0; break; }
            }
            /* [familia] Interpolate across the seam only for looping buffers. */
            uint32_t next = at + 1 < nframes ? at + 1 : (b->looping ? 0 : at);
            float frac = (float)(b->pos - at);
            float l = interpolate(b, at, next, frac, 0);
            float r = b->channels > 1 ? interpolate(b, at, next, frac, 1) : l;
            acc[2 * f] += l * gl;
            acc[2 * f + 1] += r * gr;
            b->pos += step;
        }
    }
    for (int i = 0; i < MAX_STREAMS; i++) {
        if (!g_stream[i].used) continue;
        double step = (double)g_stream[i].rate / OUT_RATE;
        /* [familia] Interpolate movie PCM too, including a ring wrap. Never
         * read past the last frame that the decoder has actually supplied. */
        for (int f = 0; f < frames && g_stream[i].rd != g_stream[i].wr; f++) {
            uint32_t k = g_stream[i].rd % STREAM_FRAMES;
            uint32_t next = g_stream[i].wr - g_stream[i].rd > 1 ? (k + 1) % STREAM_FRAMES : k;
            float frac = (float)g_stream[i].pos;
            for (int ch = 0; ch < 2; ch++) {
                float a = g_stream[i].ring[2 * k + ch], b = g_stream[i].ring[2 * next + ch];
                acc[2 * f + ch] += (a + (b - a) * frac) / 32768.f * g_stream[i].gain;
            }
            g_stream[i].pos += step;
            while (g_stream[i].pos >= 1.0 && g_stream[i].rd != g_stream[i].wr) g_stream[i].pos -= 1.0, g_stream[i].rd++;
            if (g_stream[i].rd == g_stream[i].wr) g_stream[i].pos = 0;
        }
    }
    pthread_mutex_unlock(&g_mix);
    output_mix(acc, (int16_t *)stream, frames);  /* [familia] */
}

static int audio_open(void) {
    if (g_audio_ok >= 0) return g_audio_ok;
    g_audio_ok = 0;
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");      /* SIGINT and SIGTERM end the process, not WM_CLOSE */
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = OUT_RATE, want.format = AUDIO_S16SYS, want.channels = 2, want.samples = 1024, want.callback = mix;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!g_dev) {
        /* No sound card (a server, a container): a silent device whose
         * cursors still move, rather than DirectSound failing. A game whose
         * sound DLL takes the failure for granted (Civilization III's
         * sound.dll) would fault on it. */
        fprintf(stderr, "[dsound] no audio device (%s): silent\n", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
        if (!g_dev) { fprintf(stderr, "[dsound] no audio: %s\n", SDL_GetError()); return 0; }
    }
    SDL_PauseAudioDevice(g_dev, 0);
    fprintf(stderr, "[dsound] %s, %d Hz\n", SDL_GetCurrentAudioDriver(), have.freq);
    return g_audio_ok = 1;
}

/* the object: vtable, refs, then the buffer slot */
#define SLOT(self) MEM32((self) + 8)
static dsbuf *buf_of(uint32_t self) { uint32_t i = SLOT(self); return i < MAX_BUFS ? g_buf[i] : NULL; }

/* [familia] Snapshot playback state under the callback lock. */
int hle_dsound_is_playing(uint32_t self) {
    pthread_mutex_lock(&g_mix);
    dsbuf *b = buf_of(self);
    int playing = b && b->playing;
    pthread_mutex_unlock(&g_mix);
    return playing;
}
int hle_dsound_alive(uint32_t self) { return buf_of(self) != NULL; }

/* [familia] Commit one DS8 update or a whole deferred scene between callbacks. */
void hle_dsound_apply(const hle_dsound_params *params, int count) {
    pthread_mutex_lock(&g_mix);
    for (int i = 0; i < count; i++) {
        const hle_dsound_params *p = &params[i];
        dsbuf *b = buf_of(p->buffer);
        if (!b) continue;
        if (b->volume != p->volume || b->pan != p->pan) {
            b->volume = p->volume;
            b->pan = p->pan;
            gains(b);
        }
        b->pitch = p->pitch;
        b->world = p->position != NULL;
        if (b->world) memcpy(b->position, p->position, sizeof b->position);
    }
    pthread_mutex_unlock(&g_mix);
}

static uint32_t g_vt_ds, g_vt_buf;
static uint32_t new_buffer(dsbuf *b) {
    pthread_mutex_lock(&g_mix);
    int slot = -1;
    for (int i = 0; i < MAX_BUFS && slot < 0; i++) if (!g_buf[i]) slot = i;
    if (slot >= 0) g_buf[slot] = b;
    pthread_mutex_unlock(&g_mix);
    if (slot < 0) return 0;
    uint32_t o = hle_com_new(g_vt_buf, 12);
    SLOT(o) = (uint32_t)slot;
    return o;
}

/* ---- IDirectSoundBuffer ---- */
static void b_Release(void) {
    uint32_t self = A32(0), n = --MEM32(self + 4);
    if (!n) {
        pthread_mutex_lock(&g_mix);
        dsbuf *b = buf_of(self);
        g_buf[SLOT(self)] = NULL;
        pthread_mutex_unlock(&g_mix);
        if (b) {
            if (--*b->data_refs == 0) { hle_free(b->data); free(b->data_refs); }
            free(b);
        }
        /* [familia] Delayed reuse: some games (Mafia's LS3D) query a buffer
         * after its last Release. On Windows the freed object still reads as
         * a stopped buffer; here its slot is invalidated (buf_of -> NULL) and
         * the guest object stays allocated until 4096 newer ones are freed. */
        static uint32_t ring[4096]; static unsigned head;
        SLOT(self) = 0xFFFFFFFFu;
        pthread_mutex_lock(&g_mix);
        uint32_t old = ring[head & 4095]; ring[head++ & 4095] = self;
        pthread_mutex_unlock(&g_mix);
        if (old) hle_com_free(old);
    }
    RET(n, 1);
}
static void b_GetCaps(void) {                            /* (this, &DSBCAPS) */
    dsbuf *b = buf_of(A32(0));
    uint32_t c = A32(1);
    if (!b || !c) RET(DSERR_INVALIDPARAM, 2);
    MEM32(c + 4) = b->flags | 0x8u /* LOCSOFTWARE */, MEM32(c + 8) = b->bytes, MEM32(c + 12) = 0, MEM32(c + 16) = 0;
    RET(DS_OK, 2);
}
/* [familia] Use the effective rate for the 10 ms lead. Caller holds g_mix. */
static uint32_t cursor(const dsbuf *b, int write) {
    if (!b->bytes || !b->block) return 0;
    uint32_t frames = (uint32_t)b->pos;
    if (write && b->playing) frames += (uint32_t)(playback_rate(b) / 100);
    return frames * (uint32_t)b->block % b->bytes;
}
static void b_GetCurrentPosition(void) {                 /* (this, &play, &write) */
    dsbuf *b = buf_of(A32(0));
    if (!b) RET(DSERR_INVALIDPARAM, 3);
    pthread_mutex_lock(&g_mix);
    uint32_t play = cursor(b, 0), write = cursor(b, 1);
    pthread_mutex_unlock(&g_mix);
    if (A32(1)) MEM32(A32(1)) = play;
    if (A32(2)) MEM32(A32(2)) = write;
    RET(DS_OK, 3);
}
static void b_GetFormat(void) {                          /* (this, &wfx, size, &written) */
    dsbuf *b = buf_of(A32(0));
    uint32_t w = A32(1);
    if (!b) RET(DSERR_INVALIDPARAM, 4);
    if (w && A32(2) >= 16) {
        MEM16(w) = 1, MEM16(w + 2) = (uint16_t)b->channels, MEM32(w + 4) = (uint32_t)b->original_rate;
        MEM32(w + 8) = (uint32_t)b->original_rate * b->block, MEM16(w + 12) = (uint16_t)b->block, MEM16(w + 14) = (uint16_t)b->bits;
        if (A32(2) >= 18) MEM16(w + 16) = 0;
    }
    if (A32(3)) MEM32(A32(3)) = 18;
    RET(DS_OK, 4);
}
static void b_GetVolume(void)    { dsbuf *b = buf_of(A32(0)); if (A32(1) && b) MEM32(A32(1)) = (uint32_t)b->volume; RET(b ? DS_OK : DSERR_INVALIDPARAM, 2); }
static void b_GetPan(void)       { dsbuf *b = buf_of(A32(0)); if (A32(1) && b) MEM32(A32(1)) = (uint32_t)b->pan; RET(b ? DS_OK : DSERR_INVALIDPARAM, 2); }
static void b_GetFrequency(void) { dsbuf *b = buf_of(A32(0)); if (A32(1) && b) MEM32(A32(1)) = (uint32_t)b->rate; RET(b ? DS_OK : DSERR_INVALIDPARAM, 2); }
static void b_GetStatus(void) {
    pthread_mutex_lock(&g_mix);
    dsbuf *b = buf_of(A32(0));
    if (A32(1) && b) MEM32(A32(1)) = (b->playing ? DSBSTATUS_PLAYING : 0u) | (b->playing && b->looping ? DSBSTATUS_LOOPING : 0u);
    pthread_mutex_unlock(&g_mix);
    RET(b ? DS_OK : DSERR_INVALIDPARAM, 2);
}
static void b_Initialize(void) { RET(DSERR_INVALIDCALL, 3); }   /* already initialized */
static void b_Lock(void) {                               /* (this, offset, bytes, &p1, &n1, &p2, &n2, flags) */
    dsbuf *b = buf_of(A32(0));
    if (!b || b->primary) RET(b ? DSERR_PRIOLEVELNEEDED : DSERR_INVALIDPARAM, 8);
    uint32_t off = A32(1), n = A32(2), fl = A32(7);
    if (fl & 2u) off = 0, n = b->bytes;                  /* DSBLOCK_ENTIREBUFFER */
    else if (fl & 1u) {                                  /* DSBLOCK_FROMWRITECURSOR */
        pthread_mutex_lock(&g_mix);
        off = cursor(b, 1);
        pthread_mutex_unlock(&g_mix);
    }
    if (off >= b->bytes || n > b->bytes) RET(DSERR_INVALIDPARAM, 8);
    uint32_t n1 = off + n <= b->bytes ? n : b->bytes - off;
    if (A32(3)) MEM32(A32(3)) = hle_va(b->data + off);
    if (A32(4)) MEM32(A32(4)) = n1;
    if (A32(5)) MEM32(A32(5)) = n1 < n ? hle_va(b->data) : 0;
    if (A32(6)) MEM32(A32(6)) = n - n1;
    RET(DS_OK, 8);
}
static void b_Unlock(void) { RET(DS_OK, 5); }            /* (this, p1, n1, p2, n2): the memory is the buffer */
static void b_Play(void) {                               /* (this, reserved, priority, flags) */
    dsbuf *b = buf_of(A32(0));
    if (!b) RET(DSERR_INVALIDPARAM, 4);
    pthread_mutex_lock(&g_mix);
    b->playing = 1, b->looping = (A32(3) & DSBPLAY_LOOPING) != 0;
    pthread_mutex_unlock(&g_mix);
    RET(DS_OK, 4);
}
static void b_SetCurrentPosition(void) {
    dsbuf *b = buf_of(A32(0));
    if (!b || !b->block) RET(DSERR_INVALIDPARAM, 2);
    pthread_mutex_lock(&g_mix);
    b->pos = (double)((A32(1) % (b->bytes ? b->bytes : 1)) / (uint32_t)b->block);
    pthread_mutex_unlock(&g_mix);
    RET(DS_OK, 2);
}
/* [familia] Validate the frame stride used by both interpolation taps. */
static int pcm_format(dsbuf *b, uint32_t w) {
    int ch = MEM16(w + 2), bits = MEM16(w + 14), rate = (int)MEM32(w + 4);
    if (MEM16(w) != 1 || (bits != 8 && bits != 16) || ch < 1 || ch > 2 ||
        rate <= 0 || MEM16(w + 12) != ch * (bits / 8)) return 0;
    b->channels = ch;
    b->bits = bits;
    b->block = ch * (bits / 8);
    b->rate = b->original_rate = rate;
    return 1;
}
static void b_SetFormat(void) {                          /* the primary's: the mix is at the device rate anyway */
    dsbuf *b = buf_of(A32(0));
    uint32_t w = A32(1);
    if (!b || !w) RET(DSERR_INVALIDPARAM, 2);
    if (!b->primary) RET(DSERR_INVALIDCALL, 2);
    pthread_mutex_lock(&g_mix);
    int ok = pcm_format(b, w);
    pthread_mutex_unlock(&g_mix);
    RET(ok ? DS_OK : DSERR_INVALIDPARAM, 2);
}
static void b_SetVolume(void) {
    dsbuf *b = buf_of(A32(0));
    if (!b || (int32_t)A32(1) < -10000 || (int32_t)A32(1) > 0) RET(DSERR_INVALIDPARAM, 2);
    pthread_mutex_lock(&g_mix);
    b->volume = (int)A32(1);
    gains(b);
    pthread_mutex_unlock(&g_mix);
    RET(DS_OK, 2);
}
static void b_SetPan(void) {
    dsbuf *b = buf_of(A32(0));
    if (!b || (int32_t)A32(1) < -10000 || (int32_t)A32(1) > 10000) RET(DSERR_INVALIDPARAM, 2);
    pthread_mutex_lock(&g_mix);
    b->pan = (int)A32(1);
    gains(b);
    pthread_mutex_unlock(&g_mix);
    RET(DS_OK, 2);
}
static void b_SetFrequency(void) {
    dsbuf *b = buf_of(A32(0));
    uint32_t rate = A32(1);
    if (!b || (rate && (rate < 100 || rate > 100000))) RET(DSERR_INVALIDPARAM, 2);
    pthread_mutex_lock(&g_mix);
    b->rate = rate ? (int)rate : b->original_rate;  /* [familia] DSBFREQUENCY_ORIGINAL */
    pthread_mutex_unlock(&g_mix);
    RET(DS_OK, 2);
}
static void b_Stop(void) {
    dsbuf *b = buf_of(A32(0));
    if (!b) RET(DSERR_INVALIDPARAM, 1);
    pthread_mutex_lock(&g_mix);
    b->playing = 0;
    pthread_mutex_unlock(&g_mix);
    RET(DS_OK, 1);
}
static void b_Restore(void) { RET(DS_OK, 1); }

/* ---- IDirectSound ---- */
static void d_Release(void) {
    uint32_t self = A32(0), n = --MEM32(self + 4);
    if (!n) hle_com_free(self);
    RET(n, 1);
}
static void d_CreateSoundBuffer(void) {                  /* (this, &DSBUFFERDESC, &out, outer) */
    uint32_t d = A32(1), out = A32(2);
    if (!d || !out) RET(DSERR_INVALIDPARAM, 4);
    uint32_t flags = MEM32(d + 4), bytes = MEM32(d + 8), wfx = MEM32(d + 16);
    MEM32(out) = 0;
    dsbuf *b = (dsbuf *)calloc(1, sizeof *b);
    if (!b) RET(0x8007000Eu, 4);
    b->flags = flags, b->primary = (flags & DSBCAPS_PRIMARYBUFFER) != 0;
    b->channels = 2, b->bits = 16, b->rate = b->original_rate = 22050, b->block = 4;
    b->pitch = 1.f;
    if (wfx && !pcm_format(b, wfx)) {
        free(b);
        RET(DSERR_INVALIDPARAM, 4);
    }
    if (b->primary) bytes = 4096 * 4;
    b->bytes = bytes;
    b->data = (uint8_t *)hle_alloc(bytes ? bytes : 4);
    b->data_refs = (int *)malloc(sizeof(int));
    if (!b->data || !b->data_refs) { hle_free(b->data); free(b->data_refs); free(b); RET(0x8007000Eu, 4); }
    if (b->bits == 8) memset(b->data, 128, bytes);
    *b->data_refs = 1;
    gains(b);
    uint32_t o = new_buffer(b);
    if (!o) { hle_free(b->data); free(b->data_refs); free(b); RET(DSERR_INVALIDPARAM, 4); }
    MEM32(out) = o;
    RET(DS_OK, 4);
}
static void d_GetCaps(void) {                            /* (this, &DSCAPS) */
    uint32_t c = A32(1);
    if (c) {
        uint32_t size = MEM32(c);
        memset(hle_ptr(c + 4), 0, size > 4 ? size - 4 : 0);
        MEM32(c + 4) = 0x0F5Fu;                          /* the primary/secondary 8/16-bit mono/stereo, continuous rate */
        MEM32(c + 8) = 100, MEM32(c + 12) = 100000;      /* min/max secondary rate */
        MEM32(c + 16) = 1;                               /* primary buffers */
        MEM32(c + 20) = 64, MEM32(c + 24) = 64, MEM32(c + 28) = 64;   /* max hw mixing: all, static, streaming */
        MEM32(c + 32) = 64, MEM32(c + 36) = 64, MEM32(c + 40) = 64;   /* free hw */
    }
    RET(DS_OK, 2);
}
static void d_DuplicateSoundBuffer(void) {               /* (this, original, &out) */
    if (!A32(1) || !A32(2)) RET(DSERR_INVALIDPARAM, 3);
    MEM32(A32(2)) = 0;
    dsbuf *src = buf_of(A32(1));
    if (!src || src->primary) RET(DSERR_INVALIDPARAM, 3);
    dsbuf *b = (dsbuf *)malloc(sizeof *b);
    if (!b) RET(0x8007000Eu, 3);
    pthread_mutex_lock(&g_mix);
    *b = *src;
    (*b->data_refs)++;
    pthread_mutex_unlock(&g_mix);
    b->playing = 0, b->pos = 0;
    uint32_t o = new_buffer(b);
    if (!o) { --*b->data_refs; free(b); RET(DSERR_INVALIDPARAM, 3); } /* [familia] pool full */
    MEM32(A32(2)) = o;
    RET(DS_OK, 3);
}
static void d_SetCooperativeLevel(void) { RET(DS_OK, 3); }
static void d_Compact(void) { RET(DS_OK, 1); }
static void d_GetSpeakerConfig(void) { if (A32(1)) MEM32(A32(1)) = 4; RET(DS_OK, 2); }   /* DSSPEAKER_STEREO */
static void d_SetSpeakerConfig(void) { RET(DS_OK, 2); }
static void d_Initialize(void) { RET(DS_OK, 2); }

static void vtables(void) {
    if (g_vt_ds) return;
    static const win32hle_shim ds[] = {
        { "IDirectSound::QueryInterface", hle_com_QueryInterface }, { "IDirectSound::AddRef", hle_com_AddRef },
        { "IDirectSound::Release", d_Release }, { "IDirectSound::CreateSoundBuffer", d_CreateSoundBuffer },
        { "IDirectSound::GetCaps", d_GetCaps }, { "IDirectSound::DuplicateSoundBuffer", d_DuplicateSoundBuffer },
        { "IDirectSound::SetCooperativeLevel", d_SetCooperativeLevel }, { "IDirectSound::Compact", d_Compact },
        { "IDirectSound::GetSpeakerConfig", d_GetSpeakerConfig }, { "IDirectSound::SetSpeakerConfig", d_SetSpeakerConfig },
        { "IDirectSound::Initialize", d_Initialize }, { 0, 0 } };
    static const win32hle_shim buf[] = {
        { "IDirectSoundBuffer::QueryInterface", hle_com_QueryInterface }, { "IDirectSoundBuffer::AddRef", hle_com_AddRef },
        { "IDirectSoundBuffer::Release", b_Release }, { "IDirectSoundBuffer::GetCaps", b_GetCaps },
        { "IDirectSoundBuffer::GetCurrentPosition", b_GetCurrentPosition }, { "IDirectSoundBuffer::GetFormat", b_GetFormat },
        { "IDirectSoundBuffer::GetVolume", b_GetVolume }, { "IDirectSoundBuffer::GetPan", b_GetPan },
        { "IDirectSoundBuffer::GetFrequency", b_GetFrequency }, { "IDirectSoundBuffer::GetStatus", b_GetStatus },
        { "IDirectSoundBuffer::Initialize", b_Initialize }, { "IDirectSoundBuffer::Lock", b_Lock },
        { "IDirectSoundBuffer::Play", b_Play }, { "IDirectSoundBuffer::SetCurrentPosition", b_SetCurrentPosition },
        { "IDirectSoundBuffer::SetFormat", b_SetFormat }, { "IDirectSoundBuffer::SetVolume", b_SetVolume },
        { "IDirectSoundBuffer::SetPan", b_SetPan }, { "IDirectSoundBuffer::SetFrequency", b_SetFrequency },
        { "IDirectSoundBuffer::Stop", b_Stop }, { "IDirectSoundBuffer::Unlock", b_Unlock },
        { "IDirectSoundBuffer::Restore", b_Restore }, { 0, 0 } };
    g_vt_ds = hle_com_vtable(ds);
    g_vt_buf = hle_com_vtable(buf);
}

static void s_DirectSoundCreate(void) {                  /* (guid, &out, outer) */
    vtables();
    if (!A32(1)) RET(DSERR_INVALIDPARAM, 3);
    if (!audio_open()) { MEM32(A32(1)) = 0; RET(DSERR_NODRIVER, 3); }
    MEM32(A32(1)) = hle_com_new(g_vt_ds, 12);
    RET(DS_OK, 3);
}
static void s_DirectSoundEnumerateA(void) {              /* (callback, context): the one device */
    static uint32_t desc, mod;                           /* the guest may keep them */
    if (!desc) desc = hle_guest_strdup("Primary Sound Driver"), mod = hle_guest_strdup("");
    uint32_t a[4] = { 0, desc, mod, A32(1) };
    if (A32(0)) hle_call_guest(A32(0), 4, a);
    RET(DS_OK, 2);
}

/* CoCreateInstance(CLSID_DirectSound): the object DirectSoundCreate makes;
 * the caller's IDirectSound::Initialize follows. */
static uint32_t ds_create(const uint8_t *iid, uint32_t *out) {
    (void)iid;
    vtables();
    if (!audio_open()) { *out = 0; return DSERR_NODRIVER; }
    *out = hle_com_new(g_vt_ds, 12);
    return DS_OK;
}
void hle_dsound_register_com(void) {
    static const uint8_t CLSID_DirectSound[16] = { 0x46, 0xD9, 0xD4, 0x47, 0xE8, 0x62, 0xCF, 0x11,
                                                   0x93, 0xBC, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 };
    hle_com_register_class(CLSID_DirectSound, ds_create);
}

const win32hle_shim win32hle_dsound[] = {
    { "dsound.dll#1", s_DirectSoundCreate }, { "DirectSoundCreate", s_DirectSoundCreate },
    { "dsound.dll#2", s_DirectSoundEnumerateA }, { "DirectSoundEnumerateA", s_DirectSoundEnumerateA },
    { 0, 0 }
};
