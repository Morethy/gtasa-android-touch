#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace samp {

struct SpawnInfo {
    int skin = 0;
    float position[3] = {};
    float rotation = 0.0f;
    int weapons[3] = {};
    int ammo[3] = {};
};

struct RemotePlayer {
    uint16_t id = 0xFFFF;
    float position[3] = {};
    float rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float velocity[3] = {};
    float health = 0.0f;
    float armour = 0.0f;
    uint16_t weapon = 0;
    uint16_t animation = 0;
    uint64_t last_seen_ms = 0;
};

struct PlayerState {
    float position[3] = {};
    float velocity[3] = {};
    float rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float health = 0.0f;
    float armour = 0.0f;
    bool valid = false;
};

class Session {
public:
    Session() = default;
    ~Session();

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    bool start(const std::string& host, uint16_t port, const std::string& name);
    void stop();
    bool active() const;
    std::string status() const;
    std::string poll_events();
    void send_chat(const std::string& message);
    void set_player_state(const PlayerState& state);
    bool pending_spawn_info(SpawnInfo& spawn) const;
    void mark_spawn_applied();
    std::vector<RemotePlayer> remote_players() const;

private:
    void run(std::string host, uint16_t port, std::string name);
    void set_status(const std::string& status);
    void push_event(const std::string& event);

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> active_{false};
    mutable std::mutex mutex_;
    std::string status_ = "offline";
    std::deque<std::string> events_;
    std::deque<std::string> chat_queue_;
    PlayerState player_;
    SpawnInfo spawn_info_;
    bool spawn_pending_ = false;
    std::atomic<bool> spawn_applied_{false};
    std::map<uint16_t, RemotePlayer> remote_players_;
};

}  // namespace samp
