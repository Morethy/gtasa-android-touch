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
    uint16_t skin = 0;
    bool has_skin = false;
    bool is_npc = false;
    bool has_sync = false;
    uint8_t team = 0;
    uint8_t fighting_style = 0;
    std::string name;
    uint32_t colour = 0;
    float position[3] = {};
    float rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float velocity[3] = {};
    float health = 0.0f;
    float armour = 0.0f;
    uint16_t weapon = 0;
    uint16_t animation = 0;
    uint64_t last_seen_ms = 0;
};

struct RemoteVehicle {
    uint16_t id = 0xFFFF;
    int32_t model = -1;
    float position[3] = {};
    float rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float velocity[3] = {};
    float health = 1000.0f;
    uint8_t colour1 = 0xFF;
    uint8_t colour2 = 0xFF;
    uint8_t interior = 0;
    uint8_t paint_job = 0;
    uint8_t siren = 0;
    uint16_t trailer = 0xFFFF;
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

struct RemoteObject {
    uint16_t id = 0xFFFF;
    int32_t model = -1;
    float position[3] = {};
    float rotation[3] = {};
    float draw_distance = 0.0f;
    uint8_t no_camera_collision = 0;
    uint16_t attached_vehicle = 0xFFFF;
    uint16_t attached_object = 0xFFFF;
    float attach_offset[3] = {};
    float attach_rotation[3] = {};
    uint8_t sync_rotation = 0;
    uint8_t material_count = 0;
};

struct Dialog {
    int id = 0;
    int style = 0;
    std::string title;
    std::string button1;
    std::string button2;
    std::string body;
};

struct DialogResponse {
    int id = 0;
    int response = 0;
    int list_item = 0;
    std::string text;
};

enum WorldField : uint32_t {
    kWorldPosition = 1u << 0,
    kWorldHeading = 1u << 1,
    kWorldHealth = 1u << 2,
    kWorldArmour = 1u << 3,
    kWorldSkin = 1u << 4,
    kWorldInterior = 1u << 5,
    kWorldTime = 1u << 6,
    kWorldWeather = 1u << 7,
    kWorldControllable = 1u << 8,
    kWorldMoney = 1u << 9,
    kWorldWanted = 1u << 10,
};

struct WorldUpdate {
    uint32_t fields = 0;
    float position[3] = {};
    float heading = 0.0f;
    float health = 0.0f;
    float armour = 0.0f;
    int skin = 0;
    int interior = 0;
    int hour = 0;
    int minute = 0;
    int weather = 0;
    int controllable = 1;
    int money = 0;
    int wanted = 0;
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
    void notify_death(uint8_t reason, uint16_t killer);
    bool pending_spawn_info(SpawnInfo& spawn) const;
    bool pending_dialog(Dialog& dialog, uint32_t& generation) const;
    void submit_dialog_response(int id, int response, int list_item, const std::string& text);
    bool take_world_update(WorldUpdate& update);
    void mark_spawn_applied();
    std::vector<RemotePlayer> remote_players() const;
    std::vector<RemoteVehicle> remote_vehicles() const;
    std::vector<RemoteObject> remote_objects() const;

private:
    void run(std::string host, uint16_t port, std::string name);
    void set_status(const std::string& status);
    void push_event(const std::string& event);
    bool queue_spawn_locked(const SpawnInfo& spawn);

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> active_{false};
    mutable std::mutex mutex_;
    std::string status_ = "offline";
    std::deque<std::string> events_;
    std::deque<std::string> chat_queue_;
    std::deque<DialogResponse> dialog_responses_;
    PlayerState player_;
    SpawnInfo spawn_info_;
    Dialog dialog_;
    bool dialog_active_ = false;
    uint32_t dialog_generation_ = 0;
    WorldUpdate world_;
    bool world_dirty_ = false;
    int local_skin_ = 0;
    int money_ = 0;
    int wanted_ = 0;
    bool spawn_pending_ = false;
    bool death_pending_ = false;
    bool death_notified_ = false;
    uint8_t death_reason_ = 255;
    uint16_t death_killer_ = 0xFFFF;
    std::atomic<bool> spawn_applied_{false};
    uint64_t spawn_applied_at_ms_ = 0;
    std::map<uint16_t, RemotePlayer> remote_players_;
    std::map<uint16_t, RemoteVehicle> remote_vehicles_;
    std::map<uint16_t, RemoteObject> remote_objects_;
};

}  // namespace samp
