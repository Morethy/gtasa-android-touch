#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SampRemotePed {
    uint16_t id;
    uint16_t padding;
    float position[3];
    float rotation[4];
    float health;
    float armour;
} SampRemotePed;

int PortSampApplySpawn(float x, float y, float z, float heading_radians, int skin,
                       const int* weapons, const int* ammo);
void PortSampUpdateRemotePeds(const SampRemotePed* peds, int count);
void PortSampClearRemotePeds(void);

#ifdef __cplusplus
}
#endif
