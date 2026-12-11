#include <jni.h>
#include <android/log.h>

#include "debug_log.h"
#include "samp_client.h"

#include <cstdio>
#include <string>

namespace {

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

extern "C" JNIEXPORT void JNICALL
Java_mu_alma_gtasa_port_GateActivity_nativeLog(JNIEnv* env, jclass, jstring message) {
    const std::string text = from_java(env, message);
    __android_log_print(ANDROID_LOG_INFO, "gtasa-launcher", "%s", text.c_str());
    PortLogInfo("launcher", "%s", text.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_mu_alma_gtasa_port_GateActivity_nativeTestServer(JNIEnv* env, jclass, jstring host,
                                                      jint port, jstring name) {
    const std::string server = from_java(env, host);
    const std::string player = from_java(env, name);

    PortLogInfo("samptest", "nativeTestServer host=%s port=%d name=%s", server.c_str(),
                static_cast<int>(port), player.c_str());
    samp::Client client;
    samp::JoinResult result;
    const bool joined =
        client.join(server, static_cast<uint16_t>(port), player, 15000, result);

    char token[16] = {};
    std::snprintf(token, sizeof(token), "0x%08X", result.token);
    const std::string message =
        joined ? "JOIN_OK " + std::to_string(result.player_id) + " " + token
               : "JOIN_FAILED " + result.error;
    PortLogInfo("samptest", "nativeTestServer result=%s", message.c_str());
    return env->NewStringUTF(message.c_str());
}
