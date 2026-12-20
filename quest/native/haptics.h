#pragma once
#include <stdint.h>

// DirectInput 7 joystick methods called by IJoy.dll.
void quest_enum_effects(void);
void quest_create_effect(void);
void quest_force_command(void);

typedef struct {
    float amplitude;
    uint32_t end_ms;
} QuestPulse;

QuestPulse quest_haptics(uint32_t now);
void quest_cancel_haptics(void);
