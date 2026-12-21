#pragma once

#include <stdint.h>

typedef struct {
    uint32_t skin, joint[2][3];
    float saved[2][3][16];
} DriverGrip;

void driver_grip(DriverGrip *grip, uint32_t player, const float actor[16],
                 const float wheel[16], const float rim[16]);
void restore_grip(const DriverGrip *grip);
