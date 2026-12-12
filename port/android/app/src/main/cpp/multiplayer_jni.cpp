#include <jni.h>

#include "debug_log.h"
#include "samp_game_bridge.h"
#include "samp_session.h"

#include <cstdint>
#include <string>
#include <vector>

namespace {

samp::Session session;

std::string from_java(JNIEnv* env, jstring value) {
    if (!value)
        return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (!chars)
        return {};
    std::string result(chars);
    env->ReleaseStringUTFChars(value, chars);
    return result;
}

}  // namespace

extern "C" int PortLocalPlayerSnapshot(float* out);
extern "C" int PortLocalPlayerIsDead(void);
extern "C" unsigned PortLocalPlayerDeathReason(void);

extern "C" void PortMultiplayerFrame() {
    static bool was_active;
    static size_t last_remote_count = static_cast<size_t>(-1);
    static SampWorldState pending_world;
    static bool has_pending_world;

    if (!session.active()) {
        if (was_active) {
            was_active = false;
            PortLogInfo("mpjni", "session inactive, clearing remote entities");
        }
        PortSampClearRemotePeds();
        PortSampClearRemoteVehicles();
        PortSampClearRemoteObjects();
        last_remote_count = static_cast<size_t>(-1);
        return;
    }
    if (!was_active) {
        was_active = true;
        PortLogInfo("mpjni", "session active, applying spawn and sync");
    }

    samp::SpawnInfo spawn;
    const bool has_pending_spawn = session.pending_spawn_info(spawn);
    if (has_pending_spawn) {
        PortLogInfo("mpjni", "pending spawn skin=%d pos=%.2f %.2f %.2f heading=%.3f", spawn.skin,
                    spawn.position[0], spawn.position[1], spawn.position[2], spawn.rotation);
    }

    float focus[3] = {};
    bool have_focus = false;
    if (has_pending_spawn) {
        for (int index = 0; index < 3; ++index)
            focus[index] = spawn.position[index];
        have_focus = true;
    } else {
        float probe[12];
        if (PortLocalPlayerSnapshot(probe)) {
            for (int index = 0; index < 3; ++index)
                focus[index] = probe[index];
            have_focus = true;
        }
    }

    const std::vector<samp::RemoteVehicle> vehicles = session.remote_vehicles();
    std::vector<SampRemoteVehicle> remote_vehicle_data;
    remote_vehicle_data.reserve(vehicles.size());
    for (const samp::RemoteVehicle& vehicle : vehicles) {
        SampRemoteVehicle remote = {};
        remote.id = vehicle.id;
        remote.model = vehicle.model;
        for (int index = 0; index < 3; ++index) {
            remote.position[index] = vehicle.position[index];
            remote.velocity[index] = vehicle.velocity[index];
        }
        for (int index = 0; index < 4; ++index)
            remote.rotation[index] = vehicle.rotation[index];
        remote.health = vehicle.health;
        remote.colour1 = vehicle.colour1;
        remote.colour2 = vehicle.colour2;
        remote.interior = vehicle.interior;
        remote.paint_job = vehicle.paint_job;
        remote.siren = vehicle.siren;
        remote.trailer = vehicle.trailer;
        remote_vehicle_data.push_back(remote);
    }
    if (have_focus) {
        PortSampUpdateRemoteVehicles(
            remote_vehicle_data.empty() ? nullptr : remote_vehicle_data.data(),
            static_cast<int>(remote_vehicle_data.size()), focus);
    } else {
        PortSampClearRemoteVehicles();
    }

    const std::vector<samp::RemoteObject> objects = session.remote_objects();
    std::vector<SampRemoteObject> remote_objects;
    remote_objects.reserve(objects.size());
    for (const samp::RemoteObject& object : objects) {
        SampRemoteObject remote = {};
        remote.id = object.id;
        remote.model = object.model;
        for (int index = 0; index < 3; ++index) {
            remote.position[index] = object.position[index];
            remote.rotation[index] = object.rotation[index];
            remote.attach_offset[index] = object.attach_offset[index];
            remote.attach_rotation[index] = object.attach_rotation[index];
        }
        remote.draw_distance = object.draw_distance;
        remote.no_camera_collision = object.no_camera_collision;
        remote.attached_vehicle = object.attached_vehicle;
        remote.attached_object = object.attached_object;
        remote.sync_rotation = object.sync_rotation;
        remote.material_count = object.material_count;
        remote_objects.push_back(remote);
    }
    if (have_focus) {
        PortSampUpdateRemoteObjects(remote_objects.empty() ? nullptr : remote_objects.data(),
                                    static_cast<int>(remote_objects.size()), focus);
    } else {
        PortSampClearRemoteObjects();
    }

    if (has_pending_spawn) {
        if (PortSampApplySpawn(spawn.position[0], spawn.position[1], spawn.position[2],
                               spawn.rotation, spawn.skin, spawn.weapons, spawn.ammo)) {
            session.mark_spawn_applied();
            PortLogInfo("mpjni", "pending spawn marked applied");
        } else {
            PortLogWarn("mpjni", "pending spawn not applied yet");
        }
    }

    if (has_pending_world && PortSampApplyWorldState(&pending_world)) {
        PortLogInfo("mpjni", "deferred world update fields=0x%x applied",
                    (unsigned)pending_world.fields);
        has_pending_world = false;
    }

    samp::WorldUpdate update;
    if (session.take_world_update(update)) {
        SampWorldState state = {};
        state.fields = update.fields;
        for (int index = 0; index < 3; ++index)
            state.position[index] = update.position[index];
        state.heading = update.heading;
        state.health = update.health;
        state.armour = update.armour;
        state.skin = update.skin;
        state.interior = update.interior;
        state.hour = update.hour;
        state.minute = update.minute;
        state.weather = update.weather;
        state.controllable = update.controllable;
        state.money = update.money;
        state.wanted = update.wanted;
        const int applied = PortSampApplyWorldState(&state);
        if (!applied) {
            pending_world = state;
            has_pending_world = true;
        }
        PortLogInfo("mpjni", "world update fields=0x%x applied=%d skin=%d interior=%d",
                    (unsigned)update.fields, applied, update.skin, update.interior);
    }

    float snapshot[12];
    if (!PortLocalPlayerSnapshot(snapshot)) {
        PortSampClearRemotePeds();
        PortSampClearRemoteVehicles();
        PortSampClearRemoteObjects();
        last_remote_count = static_cast<size_t>(-1);
        return;
    }

    const std::vector<samp::RemotePlayer> remote = session.remote_players();
    size_t visible_remote_count = 0;
    std::vector<SampRemotePed> peds;
    peds.reserve(remote.size());
    for (const samp::RemotePlayer& player : remote) {
        if (!player.has_sync)
            continue;
        visible_remote_count++;
        SampRemotePed ped = {};
        ped.id = player.id;
        ped.skin = player.skin;
        for (int index = 0; index < 3; ++index)
            ped.position[index] = player.position[index];
        for (int index = 0; index < 4; ++index)
            ped.rotation[index] = player.rotation[index];
        ped.health = player.health;
        ped.armour = player.armour;
        peds.push_back(ped);
    }
    if (visible_remote_count != last_remote_count) {
        last_remote_count = visible_remote_count;
        PortLogInfo("mpjni", "remote players: %zu synced of %zu joined", visible_remote_count,
                    remote.size());
    }
    PortSampUpdateRemotePeds(peds.empty() ? nullptr : peds.data(),
                             static_cast<int>(peds.size()));

    samp::PlayerState state;
    for (int index = 0; index < 3; ++index) {
        state.position[index] = snapshot[index];
        state.velocity[index] = snapshot[index + 3];
    }
    for (int index = 0; index < 4; ++index)
        state.rotation[index] = snapshot[index + 6];
    state.health = snapshot[10];
    state.armour = snapshot[11];
    if (PortLocalPlayerIsDead()) {
        state.valid = false;
        unsigned reason = PortLocalPlayerDeathReason();
        if (reason > 255)
            reason = 255;
        session.notify_death(static_cast<uint8_t>(reason), 0xFFFF);
    } else {
        state.valid = true;
    }
    session.set_player_state(state);
}

extern "C" JNIEXPORT void JNICALL
Java_mu_alma_gtasa_port_GameActivity_nativeStartMultiplayer(JNIEnv* env, jclass, jstring host,
                                                            jint port, jstring name) {
    const std::string server = from_java(env, host);
    const std::string player = from_java(env, name);
    PortLogInfo("mpjni", "nativeStartMultiplayer host=%s port=%d name=%s", server.c_str(),
                static_cast<int>(port), player.c_str());
    const bool started = session.start(server, static_cast<uint16_t>(port), player);
    PortLogInfo("mpjni", "nativeStartMultiplayer started=%d status=%s", started ? 1 : 0,
                session.status().c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_mu_alma_gtasa_port_GameActivity_nativeStopMultiplayer(JNIEnv*, jclass) {
    PortLogInfo("mpjni", "nativeStopMultiplayer status=%s", session.status().c_str());
    session.stop();
}

extern "C" JNIEXPORT jstring JNICALL
Java_mu_alma_gtasa_port_GameActivity_nativeMultiplayerStatus(JNIEnv* env, jclass) {
    return env->NewStringUTF(session.status().c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_mu_alma_gtasa_port_GameActivity_nativeMultiplayerPoll(JNIEnv* env, jclass) {
    return env->NewStringUTF(session.poll_events().c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_mu_alma_gtasa_port_GameActivity_nativeSendChat(JNIEnv* env, jclass, jstring message) {
    const std::string text = from_java(env, message);
    PortLogInfo("mpjni", "nativeSendChat length=%zu", text.size());
    session.send_chat(text);
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_mu_alma_gtasa_port_GameActivity_nativeMultiplayerDialog(JNIEnv* env, jclass) {
    samp::Dialog dialog;
    uint32_t generation = 0;
    if (!session.pending_dialog(dialog, generation))
        return nullptr;

    jclass string_class = env->FindClass("java/lang/String");
    if (!string_class)
        return nullptr;
    jobjectArray result = env->NewObjectArray(7, string_class, nullptr);
    if (!result)
        return nullptr;

    const std::string values[7] = {
        std::to_string(generation),
        std::to_string(dialog.id),
        std::to_string(dialog.style),
        dialog.title,
        dialog.button1,
        dialog.button2,
        dialog.body,
    };
    for (int index = 0; index < 7; ++index) {
        jstring value = env->NewStringUTF(values[index].c_str());
        env->SetObjectArrayElement(result, index, value);
        env->DeleteLocalRef(value);
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL
Java_mu_alma_gtasa_port_GameActivity_nativeSubmitDialog(JNIEnv* env, jclass, jint id,
                                                        jint response, jint list_item,
                                                        jstring text) {
    const std::string body = from_java(env, text);
    PortLogInfo("mpjni", "nativeSubmitDialog id=%d response=%d listitem=%d text=%zu",
                static_cast<int>(id), static_cast<int>(response), static_cast<int>(list_item),
                body.size());
    session.submit_dialog_response(static_cast<int>(id), static_cast<int>(response),
                                   static_cast<int>(list_item), body);
}
