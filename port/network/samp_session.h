#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace samp {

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
};

}  // namespace samp
