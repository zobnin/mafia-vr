#pragma once

#include <math.h>
#include <SDL2/SDL_gamecontroller.h>
#include "quest.h"

typedef struct {
    enum TouchMode mode;
    Uint32 down, blocked;
    int a_held, modifier, map_tap, map_open, direction, stick_held;
    Uint32 a_at, map_at;
    int click, switching;
    Uint32 click_at;
    float steer, gas, brake, walk_x, walk_y;
} TouchState;

static inline int touch_playing(enum TouchMode mode) {
    return mode == TOUCH_CAR || mode == TOUCH_FOOT || mode == TOUCH_GUNNER;
}

/* The mission title can stay on black for several seconds before the
 * script accepts Enter. Keep one tap only for that fade and consume it
 * on the first skippable frame, even if A has already been released. */
typedef struct { Uint32 at; int pending; } FadeSkip;
static inline void touch_fade(FadeSkip *skip, TouchState *s, int *b, int fading, Uint32 now) {
    const int a = SDL_CONTROLLER_BUTTON_A;
    if (s->mode == TOUCH_MENU || now - skip->at > 15000) skip->pending = 0;
    if (s->mode == TOUCH_CUTSCENE && skip->pending) {
        b[a] = 1;
        skip->pending = 0;
    } else if (!fading) {
        skip->pending = 0;
    } else if (touch_playing(s->mode)) {
        // Input precedes rendering. On the first black frame A may
        // already have started a tap, even a one-frame press.
        int first = s->a_held && now - s->a_at <= 450;
        if (first || (b[a] && !s->a_held)) *skip = (FadeSkip){now, 1};
        s->map_tap = 0;
        if (b[a]) s->blocked |= 1u << a;
        b[a] = 0;
    }
    if (b[a] && !s->a_held) s->a_at = now;
    s->a_held = b[a];
}

/* Do not transfer held controls into the new layout. For example, B
 * closes the pause menu and must not then reload or toggle the limiter.
 * Group both axes of a stick so rolling it cannot bypass the lock. */
static inline void touch_transition(TouchState *s, int *b, float *axis, enum TouchMode mode) {
    if (mode != s->mode)
        *s = (TouchState){.mode=mode, .blocked=s->down};
    Uint32 down = 0;
    for (int i = 0; i <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT; ++i) {
        if (b[i]) down |= 1u << i;
        if (s->blocked & (1u << i)) b[i] = 0;
    }
    for (int i = 0; i < SDL_CONTROLLER_AXIS_MAX;) {
        int stick = i < SDL_CONTROLLER_AXIS_TRIGGERLEFT;
        Uint32 bit = 1u << (SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1 + i);
        if (fabsf(axis[i]) > .15f || (stick && fabsf(axis[i + 1]) > .15f)) down |= bit;
        if (s->blocked & bit) {
            axis[i] = 0;
            if (stick) axis[i + 1] = 0;
        }
        i += stick ? 2 : 1;
    }
    s->down = down;
    s->blocked &= down;
}

static inline int touch_centered(float x, float y) {
    return fabsf(x) < .35f && fabsf(y) < .35f;
}

/* The game displays the map for as long as Back is held. Toggle it on
 * release so the same press can never also send a stick command. */
static inline void touch_modifier(TouchState *s, int *b, float *axis, Uint32 now, int vrCharacter) {
    if (s->mode == TOUCH_CUTSCENE) {
        // A is Enter here. Keep Menu and recenter, suppress gameplay chords.
        for (int i = 0; i <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT; ++i)
            if (i != SDL_CONTROLLER_BUTTON_A && i != SDL_CONTROLLER_BUTTON_START &&
                i != SDL_CONTROLLER_BUTTON_LEFTSTICK && i != SDL_CONTROLLER_BUTTON_RIGHTSTICK) b[i] = 0;
        for (int i = 0; i < SDL_CONTROLLER_AXIS_MAX; ++i) axis[i] = 0;
        return;
    }
    int playing = touch_playing(s->mode);
    // Physical X is always the map modifier. A drives the virtual pad's
    // existing X binding (jump on foot, handbrake in a car) immediately.
    int modifier = playing && b[SDL_CONTROLLER_BUTTON_X];
    if (playing) {
        b[SDL_CONTROLLER_BUTTON_X] = b[SDL_CONTROLLER_BUTTON_A];
        b[SDL_CONTROLLER_BUTTON_A] = 0;
    }
    if (modifier && !s->modifier) {
        s->map_at = now;
        s->map_tap = !s->stick_held;
    }
    if (b[SDL_CONTROLLER_BUTTON_X] || (s->blocked & (1u << SDL_CONTROLLER_BUTTON_A))) s->map_tap = 0;
    if (!modifier && s->modifier && s->map_tap && now - s->map_at <= 450)
        s->map_open = !s->map_open;
    s->modifier = modifier;
    if (s->map_open) b[SDL_CONTROLLER_BUTTON_BACK] = 1;
    float x = axis[SDL_CONTROLLER_AXIS_RIGHTX], y = axis[SDL_CONTROLLER_AXIS_RIGHTY];
    if (touch_centered(x, y)) s->stick_held = s->direction = 0;
    if (!modifier) s->direction = 0;
    // In either walking view reserve Y for selection. The truck gunner
    // needs both axes for third-person aim with the mission weapon.
    if (vrCharacter && s->mode == TOUCH_FOOT) {
        axis[SDL_CONTROLLER_AXIS_RIGHTY] = 0;
        if (!modifier && !s->stick_held && fabsf(y) >= .70f && fabsf(y) > fabsf(x)) {
            b[y < 0 ? SDL_CONTROLLER_BUTTON_DPAD_RIGHT : SDL_CONTROLLER_BUTTON_DPAD_LEFT] = 1;
            s->stick_held = 1;
        }
    }
    if (modifier && !s->stick_held && (fabsf(x) > .6f || fabsf(y) > .6f)) {
        s->map_tap = 0;
        if (fabsf(x) < fabsf(y))
            s->direction = y < 0 ? SDL_CONTROLLER_BUTTON_DPAD_UP : SDL_CONTROLLER_BUTTON_DPAD_DOWN;
        else if (!vrCharacter)
            s->direction = x < 0 ? SDL_CONTROLLER_BUTTON_DPAD_LEFT : SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
        s->stick_held = 1;
    }
    if (s->direction) b[s->direction] = 1;
    if (modifier || s->stick_held) axis[SDL_CONTROLLER_AXIS_RIGHTX] = axis[SDL_CONTROLLER_AXIS_RIGHTY] = 0;
}

/* Consume a horizontal flick once, including across extra simulation ticks.
 * A held stick must pass through neutral before it can select another action. */
static inline int touch_snap(TouchState *s, float *axis, int walking) {
    float x = axis[SDL_CONTROLLER_AXIS_RIGHTX], y = axis[SDL_CONTROLLER_AXIS_RIGHTY];
    if (!walking) return 0;
    axis[SDL_CONTROLLER_AXIS_RIGHTX] = axis[SDL_CONTROLLER_AXIS_RIGHTY] = 0;
    if (s->stick_held || fabsf(x) < .70f || fabsf(x) <= fabsf(y)) return 0;
    s->stick_held = 1; // also consumes the modifier pressed after a snap
    return x < 0 ? -1 : 1;
}

static inline float touch_range(float x, float dz) {
    return fminf(1.f, fmaxf(0.f, (x-dz)/(1.f-dz)));
}

// Degrees for this XR frame. Keep vertical weapon flicks out of the turn.
static inline float touch_smooth_turn(float x, float y, float dt) {
    if (fabsf(x) <= fabsf(y)) return 0;
    return copysignf(touch_range(fabsf(x), .35f), x) * 120.f * dt;
}

/* One update per XR frame. Same settling time at different refresh rates.
 * Return the pedals faster than they rise, especially when changing feet. */
static inline float touch_smooth(float value, float target, float dt, float tau) {
    float v = target + (value - target) * expf(-dt / tau);
    return fabsf(v-target) < .002f ? target : v;
}

static inline void touch_analog(TouchState *s, const float *axis, float dt) {
    float x = axis[SDL_CONTROLLER_AXIS_LEFTX], y = axis[SDL_CONTROLLER_AXIS_LEFTY];
    if (s->mode == TOUCH_CAR) {
        float t = touch_range(fabsf(x), .08f);
        float steer = copysignf(t*(.55f+.45f*t*t), x);
        float gas = touch_range(axis[SDL_CONTROLLER_AXIS_TRIGGERRIGHT], .035f);
        float brake = touch_range(axis[SDL_CONTROLLER_AXIS_TRIGGERLEFT], .035f);
        s->steer = touch_smooth(s->steer, steer, dt, .060f);
        s->gas = touch_smooth(s->gas, gas, dt, gas > s->gas ? .055f : .023f);
        s->brake = touch_smooth(s->brake, brake, dt, brake > s->brake ? .038f : .023f);
    } else if (s->mode == TOUCH_FOOT) {
        float length = hypotf(x,y);
        float scale = length > .12f ? touch_range(length, .12f)/length : 0;
        s->walk_x = touch_smooth(s->walk_x, x*scale, dt, .035f);
        s->walk_y = touch_smooth(s->walk_y, y*scale, dt, .035f);
    }
}

enum TouchClick { CLICK_NONE, CLICK_SCREEN, CLICK_VIEW };

/* A short R3 click in stereo on foot or in the truck bed changes view on release.
 * Holding it passes objectives to the game. Both clicks always take
 * precedence and consume both releases. */
static inline enum TouchClick touch_clicks(TouchState *s, int *b, Uint32 now, int vrCharacter) {
    const int left = SDL_CONTROLLER_BUTTON_LEFTSTICK, right = SDL_CONTROLLER_BUTTON_RIGHTSTICK;
    int both = b[left] && b[right];
    int down = b[left] ? left : b[right] ? right : 0;
    b[left] = b[right] = 0;
    if (s->switching) {
        if (!down) s->switching = 0;
        return CLICK_NONE;
    }
    if (both) {
        s->switching = 1;
        s->click = 0;
        return CLICK_SCREEN;
    }
    if (s->mode == TOUCH_CUTSCENE) return CLICK_NONE;
    enum TouchClick result = CLICK_NONE;
    if (s->click != down) {
        if (vrCharacter && s->click == right && now - s->click_at < 350)
            result = CLICK_VIEW;
        else if (s->click) b[s->click] = 1;
        s->click = down;
        s->click_at = now;
    }
    Uint32 delay = vrCharacter && down == right ? 350 : 80;
    if (down && now - s->click_at >= delay) b[down] = 1;
    return result;
}
