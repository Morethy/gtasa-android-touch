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

typedef struct SampRemoteVehicle {
    uint16_t id;
    int32_t model;
    float position[3];
    float rotation[4];
    float velocity[3];
    float health;
    uint8_t colour1;
    uint8_t colour2;
    uint8_t interior;
    uint8_t paint_job;
    uint8_t siren;
    uint16_t trailer;
} SampRemoteVehicle;

typedef struct SampRemoteObject {
    uint16_t id;
    int32_t model;
    float position[3];
    float rotation[3];
    float draw_distance;
    uint8_t no_camera_collision;
    uint16_t attached_vehicle;
    uint16_t attached_object;
    float attach_offset[3];
    float attach_rotation[3];
    uint8_t sync_rotation;
    uint8_t material_count;
} SampRemoteObject;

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
void PortSampUpdateRemoteVehicles(const SampRemoteVehicle* vehicles, int count,
                                  const float* focus_position);
void PortSampClearRemoteVehicles(void);
void PortSampUpdateRemoteObjects(const SampRemoteObject* objects, int count,
                                 const float* focus_position);
void PortSampClearRemoteObjects(void);

#ifdef __cplusplus
}
#endif
