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

extern "C" void PortMultiplayerFrame() {
    static bool was_active;
    static size_t last_remote_count = static_cast<size_t>(-1);

    if (!session.active()) {
        if (was_active) {
            was_active = false;
            PortLogInfo("mpjni", "session inactive, clearing remote peds");
        }
        PortSampClearRemotePeds();
        last_remote_count = static_cast<size_t>(-1);
        return;
    }
    if (!was_active) {
        was_active = true;
        PortLogInfo("mpjni", "session active, applying spawn and sync");
    }

    samp::SpawnInfo spawn;
    if (session.pending_spawn_info(spawn)) {
        PortLogInfo("mpjni", "pending spawn skin=%d pos=%.2f %.2f %.2f heading=%.3f", spawn.skin,
                    spawn.position[0], spawn.position[1], spawn.position[2], spawn.rotation);
        const float heading = spawn.rotation * 0.017453292519943295f;
        if (PortSampApplySpawn(spawn.position[0], spawn.position[1], spawn.position[2],
                               heading, spawn.skin, spawn.weapons, spawn.ammo)) {
            session.mark_spawn_applied();
            PortLogInfo("mpjni", "pending spawn marked applied");
        } else {
            PortLogWarn("mpjni", "pending spawn not applied yet");
        }
    }

    float snapshot[12];
    if (!PortLocalPlayerSnapshot(snapshot)) {
        PortSampClearRemotePeds();
        last_remote_count = static_cast<size_t>(-1);
        return;
    }

    const std::vector<samp::RemotePlayer> remote = session.remote_players();
    if (remote.size() != last_remote_count) {
        last_remote_count = remote.size();
        PortLogInfo("mpjni", "remote players: %zu", remote.size());
    }
    std::vector<SampRemotePed> peds;
    peds.reserve(remote.size());
    for (const samp::RemotePlayer& player : remote) {
        SampRemotePed ped = {};
        ped.id = player.id;
        for (int index = 0; index < 3; ++index)
            ped.position[index] = player.position[index];
        for (int index = 0; index < 4; ++index)
            ped.rotation[index] = player.rotation[index];
        ped.health = player.health;
        ped.armour = player.armour;
        peds.push_back(ped);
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
    state.valid = true;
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
