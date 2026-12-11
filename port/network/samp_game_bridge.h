#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SampRemotePed {
    uint16_t id;
    uint16_t skin;
    float position[3];
    float rotation[4];
    float health;
    float armour;
} SampRemotePed;

enum SampWorldField {
    SAMP_WORLD_POSITION = 1u << 0,
    SAMP_WORLD_HEADING = 1u << 1,
    SAMP_WORLD_HEALTH = 1u << 2,
    SAMP_WORLD_ARMOUR = 1u << 3,
    SAMP_WORLD_SKIN = 1u << 4,
    SAMP_WORLD_INTERIOR = 1u << 5,
    SAMP_WORLD_TIME = 1u << 6,
    SAMP_WORLD_WEATHER = 1u << 7,
    SAMP_WORLD_CONTROLLABLE = 1u << 8,
    SAMP_WORLD_MONEY = 1u << 9,
    SAMP_WORLD_WANTED = 1u << 10,
};

typedef struct SampWorldState {
    uint32_t fields;
    float position[3];
    float heading;
    float health;
    float armour;
    int skin;
    int interior;
    int hour;
    int minute;
    int weather;
    int controllable;
    int money;
    int wanted;
} SampWorldState;

int PortSampApplySpawn(float x, float y, float z, float heading_degrees, int skin,
                       const int* weapons, const int* ammo);
int PortSampApplyWorldState(const SampWorldState* state);
void PortSampUpdateRemotePeds(const SampRemotePed* peds, int count);
void PortSampClearRemotePeds(void);

#ifdef __cplusplus
}
#endif
