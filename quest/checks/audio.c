// Drive SDL's mixer callback directly without a device or game files.
#include "../../third_party/pcrecomp/win32hle/dsound.c"
#include <assert.h>

static void pitch(void) {
    int16_t pcm[] = {0, 16384};
    dsbuf b = {.data = (uint8_t *)pcm, .bytes = sizeof pcm, .block = 2,
               .channels = 1, .bits = 16, .rate = OUT_RATE / 2, .playing = 1,
               .looping = 1, .gl = 1, .gr = 0.5f};
    g_buf[0] = &b;
    int16_t out[LOOKAHEAD + 6][2];
    mix(NULL, (Uint8 *)out, 3 * 4);
    assert(b.pos == 1.5);
    b.rate = OUT_RATE;
    mix(NULL, (Uint8 *)(out + 3), 3 * 4);
    assert(b.playing && b.pos == 2.5);
    g_buf[0] = NULL;
    mix(NULL, (Uint8 *)(out + 6), LOOKAHEAD * 4);
    // The last half-step interpolates back to the start of the loop.
    int expected[] = {0, 8191, 16383, 8191, 8191, 8191};
    for (int i = 0; i < 6; i++) {
        assert(out[LOOKAHEAD + i][0] == expected[i]);
        assert(out[LOOKAHEAD + i][1] == expected[i] / 2);
    }
}

static void one_shot(void) {
    uint8_t pcm[] = {64, 192, 192, 64};
    dsbuf b = {.data = pcm, .bytes = sizeof pcm, .block = 2,
               .channels = 2, .bits = 8, .rate = OUT_RATE / 2,
               .playing = 1, .gl = 1, .gr = 1};
    int16_t out[LOOKAHEAD + 5][2];
    g_buf[0] = &b;
    mix(NULL, (Uint8 *)out, sizeof out);
    assert(!b.playing && b.pos == 0);
    int expected[] = {-16383, 0, 16383, 16383, 0};
    for (int i = 0; i < 5; i++) {
        assert(out[LOOKAHEAD + i][0] == expected[i]);
        assert(out[LOOKAHEAD + i][1] == -expected[i]);
    }
    g_buf[0] = NULL;
}

static void layers(void) {
    int16_t pcm = 8192;
    dsbuf a = {.data = (uint8_t *)&pcm, .bytes = 2, .block = 2, .channels = 1,
               .bits = 16, .rate = OUT_RATE, .playing = 1, .looping = 1,
               .gl = 1, .gr = .5f, .world = 1, .position = {3, 4, 5}};
    dsbuf b = a, other = a;
    b.gl = .5f;
    b.gr = .25f;
    g_buf[0] = &a;
    g_buf[1] = &b;
    g_buf[2] = &other;
    int16_t out[LOOKAHEAD + 4][2];
    mix(NULL, (Uint8 *)out, 4);
    other.position[0] = 4;
    mix(NULL, (Uint8 *)(out + 1), 4);
    other.position[0] = 3;
    other.world = 0;
    mix(NULL, (Uint8 *)(out + 2), 4);
    other.world = 1;
    other.looping = 0;
    other.pos = 0;
    mix(NULL, (Uint8 *)(out + 3), 4);
    g_buf[0] = g_buf[1] = g_buf[2] = NULL;
    mix(NULL, (Uint8 *)(out + 4), LOOKAHEAD * 4);
    for (int i = 0; i < 4; i++) {
        // Changing position, disabling 3D or playing a one-shot isolates the third voice.
        assert(out[LOOKAHEAD + i][0] == (i ? 16383 : 8191));
        assert(out[LOOKAHEAD + i][1] == (i ? 8191 : 4095));
    }
}

static void peaks(void) {
    // A second voice starts exactly at a callback boundary. Both channels
    // must follow the same smooth ramp even when only one would clip.
    int16_t pcm[] = {24576, -12288};
    dsbuf b = {.data = (uint8_t *)pcm, .bytes = sizeof pcm, .block = 4,
               .channels = 2, .bits = 16, .rate = OUT_RATE, .looping = 1,
               .playing = 1, .gl = 1, .gr = 1};
    dsbuf other = b;
    int16_t out[1024][2];
    g_buf[0] = &b;
    mix(NULL, (Uint8 *)out, sizeof out);
    assert(out[1023][0] == 24575);
    g_buf[1] = &other;
    mix(NULL, (Uint8 *)out, sizeof out);
    for (int i = 0; i < 1024; i++) {
        int l = out[i][0], r = out[i][1];
        assert(abs(l + 2 * r) <= 1);
        if (i < LOOKAHEAD) {
            int prev = i ? out[i-1][0] : 24575;
            assert(l <= prev && prev - l < 200);
        } else {
            assert(l > 32000 && l < 32200);
        }
    }
    g_buf[1] = NULL;
    int prev = out[1023][0] / 2;
    for (int block = 0; block < 50; block++) {
        mix(NULL, (Uint8 *)out, sizeof out);
        for (int i = block ? 0 : LOOKAHEAD; i < 1024; i++) {
            int l = out[i][0];
            assert(l >= prev && l - prev <= 3);
            prev = l;
        }
    }
    assert(prev >= 24574 && prev <= 24575);
    g_buf[0] = NULL;
}

static void repeated_peak(void) {
    // A slightly smaller peak arrives just as the hold expires. The release
    // must not raise the gain before this second peak reaches the output.
    enum { gap = OUT_RATE / 50 };
    float input[gap + LOOKAHEAD + 1][2] = {{5.5f, 0}, [gap] = {0, -5.49f}};
    int16_t out[gap + LOOKAHEAD + 1][2];
    output_mix(input[0], out[0], gap + LOOKAHEAD + 1);
    assert(out[LOOKAHEAD][0] > 32000 && out[LOOKAHEAD][0] < 32200);
    assert(out[gap + LOOKAHEAD][1] < -32000 && out[gap + LOOKAHEAD][1] > -32200);
}

int main(void) {
    pitch();
    one_shot();
    layers();
    peaks();
    repeated_peak();
    puts("Audio: pitch, looping, layers, one-shot stereo and linked peak limiting passed");
}
