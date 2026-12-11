#include <jni.h>

#include "samp_session.h"

#include <cstdint>
#include <string>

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
    if (!session.active())
        return;

    float snapshot[12];
    if (!PortLocalPlayerSnapshot(snapshot))
        return;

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
    session.start(from_java(env, host), static_cast<uint16_t>(port), from_java(env, name));
}

extern "C" JNIEXPORT void JNICALL
Java_mu_alma_gtasa_port_GameActivity_nativeStopMultiplayer(JNIEnv*, jclass) {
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
    session.send_chat(from_java(env, message));
}
