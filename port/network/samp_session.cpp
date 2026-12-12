#include "samp_session.h"

#include "debug_log.h"
#include "samp_protocol.h"
#include "samp_tables.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace samp {
namespace {

const char kJoinKey[] = "1349F09613DAA4FE9B1BC18ADD415656440AAF809CE";
const char kJoinVersion[] = "0.3.7-R4";

uint16_t read_u16(const uint8_t* data) {
    return static_cast<uint16_t>(data[0] | (data[1] << 8));
}

uint32_t read_u32(const uint8_t* data) {
    return static_cast<uint32_t>(read_u16(data) | (read_u16(data + 2) << 16));
}

uint64_t steady_ms() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

bool SpawnMatches(const SpawnInfo& left, const SpawnInfo& right) {
    if (left.skin != right.skin || std::fabs(left.rotation - right.rotation) > 0.01f)
        return false;
    for (int index = 0; index < 3; ++index) {
        if (std::fabs(left.position[index] - right.position[index]) > 0.01f)
            return false;
    }
    return true;
}

bool SkipObjectMaterial(BitReader& reader, uint8_t type) {
    uint8_t material_index = 0;
    if (!reader.read_u8(material_index))
        return false;
    if (type == 1) {
        uint16_t model = 0;
        uint32_t colour = 0;
        std::string txd;
        std::string texture;
        return reader.read_u16(model) && reader.read_dynstr8(txd) &&
               reader.read_dynstr8(texture) && reader.read_u32(colour);
    }
    if (type == 2) {
        uint8_t material_size = 0;
        uint8_t font_size = 0;
        uint8_t bold = 0;
        uint8_t alignment = 0;
        uint32_t font_colour = 0;
        uint32_t background_colour = 0;
        std::string font;
        std::string text;
        return reader.read_u8(material_size) && reader.read_dynstr8(font) &&
               reader.read_u8(font_size) && reader.read_u8(bold) &&
               reader.read_u32(font_colour) && reader.read_u32(background_colour) &&
               reader.read_u8(alignment) && reader.read_compressed_str(text, 2048);
    }
    return false;
}

float percent_from_nibble(uint8_t value) {
    if (value == 0x0F)
        return 100.0f;
    if (value == 0)
        return 0.0f;
    return static_cast<float>(value) * 7.0f;
}

void heading_degrees_to_quat(float heading, float* rotation) {
    const float half = heading * 0.017453292519943295f * 0.5f;
    rotation[0] = 0.0f;
    rotation[1] = 0.0f;
    rotation[2] = std::sin(half);
    rotation[3] = std::cos(half);
}

bool parse_remote_player(const std::vector<uint8_t>& payload, uint16_t local_id,
                         RemotePlayer& player) {
    BitReader reader(payload);
    uint8_t packet_id = 0;
    uint16_t player_id = 0xFFFF;
    uint16_t value = 0;
    bool has = false;

    if (!reader.read_u8(packet_id) || packet_id != 207 || !reader.read_u16(player_id))
        return false;
    if (player_id == local_id || player_id == 0xFFFF)
        return false;

    player = RemotePlayer();
    player.id = player_id;

    if (!reader.read_bit(has))
        return false;
    if (has && !reader.read_u16(value))
        return false;
    if (!reader.read_bit(has))
        return false;
    if (has && !reader.read_u16(value))
        return false;
    if (!reader.read_u16(value))
        return false;

    float w = 0.0f;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    if (!reader.read_float(player.position[0]) || !reader.read_float(player.position[1]) ||
        !reader.read_float(player.position[2]) || !reader.read_norm_quat(w, x, y, z))
        return false;
    player.rotation[0] = x;
    player.rotation[1] = y;
    player.rotation[2] = z;
    player.rotation[3] = w;

    uint8_t health_armour = 0;
    uint8_t weapon = 0;
    uint8_t special = 0;
    if (!reader.read_u8(health_armour) || !reader.read_u8(weapon) ||
        !reader.read_u8(special))
        return false;
    (void)special;
    player.armour = percent_from_nibble(health_armour & 0x0F);
    player.health = percent_from_nibble(health_armour >> 4);
    player.weapon = static_cast<uint16_t>(weapon & 0x3F);

    if (!reader.read_vector(player.velocity[0], player.velocity[1], player.velocity[2]))
        return false;

    bool has_surf = false;
    if (!reader.read_bit(has_surf))
        return false;
    if (has_surf) {
        uint16_t surf_id = 0;
        float offset[3] = {};
        if (!reader.read_u16(surf_id) || !reader.read_float(offset[0]) ||
            !reader.read_float(offset[1]) || !reader.read_float(offset[2]))
            return false;
    }

    bool has_animation = false;
    if (!reader.read_bit(has_animation))
        return false;
    if (has_animation) {
        uint32_t animation = 0;
        if (!reader.read_u32(animation))
            return false;
        player.animation = static_cast<uint16_t>(animation & 0xFFFF);
    }

    player.last_seen_ms = steady_ms();
    return true;
}

std::string sanitize(const std::vector<uint8_t>& text) {
    std::string result;
    result.reserve(text.size());
    for (uint8_t value : text) {
        if (value == '\n' || value == '\r' || value == '\t')
            result.push_back(' ');
        else if (value != 0)
            result.push_back(static_cast<char>(value));
    }
    if (result.size() > 200)
        result.resize(200);
    return result;
}

std::string sanitize_dialog(const std::string& text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t index = 0; index < text.size(); ++index) {
        const char value = text[index];
        if (value == '\r')
            continue;
        if (value == 0)
            continue;
        result.push_back(value);
    }
    if (result.size() > 4096)
        result.resize(4096);
    return result;
}

}  // namespace

Session::~Session() {
    stop();
}

bool Session::start(const std::string& host, uint16_t port, const std::string& name) {
    PortLogInfo("samp", "start requested host=%s port=%u name=%s", host.c_str(), (unsigned)port,
                name.c_str());
    stop();
    if (host.empty() || name.empty() || name.size() > 255) {
        PortLogError("samp", "invalid server or player name");
        set_status("error:invalid server or player name");
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_ = "connecting";
        events_.clear();
        chat_queue_.clear();
        player_ = PlayerState();
        spawn_info_ = SpawnInfo();
        dialog_ = Dialog();
        dialog_active_ = false;
        dialog_generation_ = 0;
        dialog_responses_.clear();
        world_ = WorldUpdate();
        world_dirty_ = false;
        local_skin_ = 0;
        money_ = 0;
        wanted_ = 0;
        spawn_pending_ = false;
        spawn_applied_ = false;
        death_pending_ = false;
        death_notified_ = false;
        death_reason_ = 255;
        death_killer_ = 0xFFFF;
        remote_players_.clear();
        remote_vehicles_.clear();
        remote_objects_.clear();
    }

    push_event("system:Joining " + host + ":" + std::to_string(port) + " as " + name + ".");
    running_ = true;
    active_ = true;
    try {
        thread_ = std::thread(&Session::run, this, host, port, name);
    } catch (...) {
        PortLogError("samp", "cannot start network thread");
        running_ = false;
        active_ = false;
        set_status("error:cannot start network thread");
        return false;
    }
    PortLogInfo("samp", "network thread started");
    return true;
}

void Session::stop() {
    PortLogInfo("samp", "stop requested (running=%d active=%d thread=%d)", running_.load(),
                active_.load(), thread_.joinable() ? 1 : 0);
    running_ = false;
    if (thread_.joinable())
        thread_.join();
    active_ = false;
    PortLogInfo("samp", "network thread stopped");
}

bool Session::active() const {
    return active_.load();
}

std::string Session::status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

std::string Session::poll_events() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string result;
    for (const std::string& event : events_) {
        if (!result.empty())
            result.push_back('\n');
        result += event;
    }
    events_.clear();
    return result;
}

void Session::send_chat(const std::string& message) {
    if (message.empty())
        return;
    std::string text = message.substr(0, 128);
    PortLogInfo("samp", "chat queued length=%zu", text.size());
    std::lock_guard<std::mutex> lock(mutex_);
    if (chat_queue_.size() >= 16)
        chat_queue_.pop_front();
    chat_queue_.push_back(std::move(text));
}

void Session::set_player_state(const PlayerState& state) {
    std::lock_guard<std::mutex> lock(mutex_);
    player_ = state;
    if (state.valid && state.health > 0.0f) {
        death_pending_ = false;
        death_notified_ = false;
    }
}

void Session::notify_death(uint8_t reason, uint16_t killer) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (death_notified_ || death_pending_)
        return;
    death_pending_ = true;
    death_reason_ = reason;
    death_killer_ = killer;
    PortLogInfo("samp", "death notification queued reason=%u killer=%u", (unsigned)reason,
                (unsigned)killer);
}

bool Session::pending_spawn_info(SpawnInfo& spawn) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!spawn_pending_)
        return false;
    spawn = spawn_info_;
    return true;
}

bool Session::pending_dialog(Dialog& dialog, uint32_t& generation) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!dialog_active_)
        return false;
    dialog = dialog_;
    generation = dialog_generation_;
    return true;
}

void Session::submit_dialog_response(int id, int response, int list_item,
                                     const std::string& text) {
    PortLogInfo("samp", "dialog response queued id=%d response=%d listitem=%d text=%zu", id,
                response, list_item, text.size());
    std::lock_guard<std::mutex> lock(mutex_);
    if (dialog_responses_.size() >= 8)
        dialog_responses_.pop_front();
    DialogResponse reply;
    reply.id = id;
    reply.response = response;
    reply.list_item = list_item;
    reply.text = text.substr(0, 255);
    dialog_responses_.push_back(reply);
}

bool Session::take_world_update(WorldUpdate& update) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!world_dirty_)
        return false;
    update = world_;
    world_.fields = 0;
    world_dirty_ = false;
    return true;
}

bool Session::queue_spawn_locked(const SpawnInfo& spawn) {
    const uint64_t now = steady_ms();
    if (spawn_applied_ && spawn_applied_at_ms_ != 0 && now - spawn_applied_at_ms_ < 3000 &&
        SpawnMatches(spawn_info_, spawn)) {
        PortLogInfo("samp", "duplicate spawn ignored (applied %llu ms ago)",
                    static_cast<unsigned long long>(now - spawn_applied_at_ms_));
        return false;
    }
    spawn_info_ = spawn;
    spawn_pending_ = true;
    spawn_applied_ = false;
    death_pending_ = false;
    death_notified_ = false;
    return true;
}

void Session::mark_spawn_applied() {
    std::lock_guard<std::mutex> lock(mutex_);
    PortLogInfo("samp", "spawn marked applied");
    spawn_pending_ = false;
    spawn_applied_ = true;
    spawn_applied_at_ms_ = steady_ms();
}

std::vector<RemotePlayer> Session::remote_players() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<RemotePlayer> players;
    players.reserve(remote_players_.size());
    for (const auto& entry : remote_players_)
        players.push_back(entry.second);
    return players;
}

std::vector<RemoteVehicle> Session::remote_vehicles() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<RemoteVehicle> vehicles;
    vehicles.reserve(remote_vehicles_.size());
    for (const auto& entry : remote_vehicles_)
        vehicles.push_back(entry.second);
    return vehicles;
}

std::vector<RemoteObject> Session::remote_objects() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<RemoteObject> objects;
    objects.reserve(remote_objects_.size());
    for (const auto& entry : remote_objects_)
        objects.push_back(entry.second);
    return objects;
}

void Session::set_status(const std::string& status) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_ != status)
        PortLogInfo("samp", "status -> %s", status.c_str());
    status_ = status;
}

void Session::push_event(const std::string& event) {
    std::lock_guard<std::mutex> lock(mutex_);
    PortLogInfo("samp", "event: %s", event.c_str());
    events_.push_back(event);
}

void Session::run(std::string host, uint16_t port, std::string name) {
    using Clock = std::chrono::steady_clock;

    const auto session_start = Clock::now();
    int socket = -1;
    sockaddr_in server{};
    PortLogInfo("samp", "run begin host=%s port=%u name=%s", host.c_str(), (unsigned)port,
                name.c_str());

    auto finish = [&](const std::string& error) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 Clock::now() - session_start)
                                 .count();
        PortLogError("samp", "finish: %s (after %lld ms)", error.c_str(), (long long)elapsed);
        if (socket >= 0) {
            close(socket);
            socket = -1;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            spawn_pending_ = false;
            spawn_applied_ = false;
            death_pending_ = false;
            remote_players_.clear();
            remote_vehicles_.clear();
            remote_objects_.clear();
        }
        set_status("error:" + error);
        push_event("system:" + error);
        running_ = false;
        active_ = false;
    };

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    addrinfo* addresses = nullptr;
    const std::string port_text = std::to_string(port);
    PortLogInfo("samp", "resolving %s:%s", host.c_str(), port_text.c_str());
    if (getaddrinfo(host.c_str(), port_text.c_str(), &hints, &addresses) != 0 || !addresses) {
        PortLogError("samp", "getaddrinfo failed for %s:%s", host.c_str(), port_text.c_str());
        finish("cannot resolve server");
        return;
    }

    for (addrinfo* address = addresses; address; address = address->ai_next) {
        const int candidate =
            ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (candidate < 0) {
            PortLogWarn("samp", "socket() failed: %s", strerror(errno));
            continue;
        }
        if (connect(candidate, address->ai_addr, address->ai_addrlen) == 0) {
            socket = candidate;
            server = *reinterpret_cast<sockaddr_in*>(address->ai_addr);
            PortLogInfo("samp", "UDP connected to %s:%u", inet_ntoa(server.sin_addr),
                        (unsigned)ntohs(server.sin_port));
            break;
        }
        PortLogWarn("samp", "connect() failed: %s", strerror(errno));
        close(candidate);
    }
    freeaddrinfo(addresses);
    if (socket < 0) {
        finish("cannot connect socket");
        return;
    }

    uint16_t message = 0;
    uint16_t sync_order = 0;
    bool request_sent = false;
    bool auth_sent = false;
    bool accepted = false;
    bool incoming_sent = false;
    bool join_sent = false;
    bool init_received = false;
    bool class_sent = false;
    bool class_allowed = false;
    bool spawn_requested = false;
    bool spawned = false;
    bool dialog_open = false;
    bool login_noted = false;
    Clock::time_point login_note_time;
    int class_retries = 0;
    uint16_t player_id = 0xFFFF;
    uint32_t token = 0;
    Clock::time_point last_open = Clock::now();
    Clock::time_point accept_time;
    Clock::time_point join_time;
    Clock::time_point last_sync;
    Clock::time_point class_time;
    Clock::time_point next_class_retry = Clock::now() + std::chrono::seconds(2);
    uint64_t last_remote_purge = 0;
    uint64_t tx_raw_count = 0;
    uint64_t rx_raw_count = 0;
    uint64_t sync_sent = 0;
    uint64_t rpc_count = 0;
    uint8_t check_replies = 0;
    bool unknown_rpc[256] = {};

    auto send_raw = [&](const std::vector<uint8_t>& packet) {
        const uint8_t first = packet.empty() ? 0 : packet[0];
        PortLogInfo("samp", "tx raw #%llu %zu bytes id=0x%02x", (unsigned long long)++tx_raw_count,
                    packet.size(), (unsigned)first);
        const std::vector<uint8_t> encoded = encrypt_datagram(packet, port);
        const ssize_t sent = send(socket, encoded.data(), encoded.size(), 0);
        if (sent != static_cast<ssize_t>(encoded.size()))
            PortLogError("samp", "send failed: sent=%zd/%zu errno=%d (%s)", sent, encoded.size(), errno,
                         strerror(errno));
        return sent == static_cast<ssize_t>(encoded.size());
    };

    auto send_reliable = [&](const std::vector<uint8_t>& payload) {
        const uint16_t sequence = message++;
        PortLogInfo("samp", "tx reliable seq=%u payload=%zu bytes id=0x%02x", (unsigned)sequence,
                    payload.size(), payload.empty() ? 0u : (unsigned)payload[0]);
        return send_raw(build_reliable(payload, sequence));
    };

    auto send_rpc = [&](uint8_t id, const std::vector<uint8_t>& body, uint32_t body_bits) {
        PortLogInfo("samp", "tx rpc id=%u body_bits=%u body_bytes=%zu", (unsigned)id,
                    (unsigned)body_bits, body.size());
        BitWriter writer;
        writer.write_u8(kRpc);
        writer.write_u8(id);
        writer.compressed_u32(body_bits);
        writer.write_bytes(body.data(), (body_bits + 7) / 8);
        return send_reliable(writer.data());
    };

    auto send_sync = [&](const PlayerState& state) {
        float rotation[4] = {
            state.rotation[0],
            state.rotation[1],
            state.rotation[2],
            state.rotation[3],
        };
        const float length = std::sqrt(rotation[0] * rotation[0] +
                                       rotation[1] * rotation[1] +
                                       rotation[2] * rotation[2] +
                                       rotation[3] * rotation[3]);
        if (length < 0.0001f) {
            rotation[0] = rotation[1] = rotation[2] = 0.0f;
            rotation[3] = 1.0f;
        } else {
            for (float& value : rotation)
                value /= length;
        }

        auto percent = [](float value) {
            if (value < 0.0f)
                value = 0.0f;
            if (value > 255.0f)
                value = 255.0f;
            return static_cast<uint8_t>(value);
        };

        BitWriter writer;
        writer.write_u8(207);
        writer.write_u16(0);
        writer.write_u16(0);
        writer.write_u16(0);
        writer.write_float(state.position[0]);
        writer.write_float(state.position[1]);
        writer.write_float(state.position[2]);
        for (float value : rotation)
            writer.write_float(value);
        writer.write_u8(percent(state.health));
        writer.write_u8(percent(state.armour));
        writer.write_u8(0);
        writer.write_u8(0);
        writer.write_float(state.velocity[0]);
        writer.write_float(state.velocity[1]);
        writer.write_float(state.velocity[2]);
        writer.write_float(0.0f);
        writer.write_float(0.0f);
        writer.write_float(0.0f);
        writer.write_u16(0);
        writer.write_u16(0);
        writer.write_u16(0);
        sync_sent++;
        if (sync_sent == 1 || sync_sent % 100 == 0) {
            PortLogInfo("samp",
                        "sync #%llu pos=%.2f %.2f %.2f health=%.0f armour=%.0f state_valid=%d",
                        (unsigned long long)sync_sent, state.position[0], state.position[1],
                        state.position[2], state.health, state.armour, state.valid ? 1 : 0);
        }
        return send_raw(build_unreliable_sequenced(writer.data(), message++, 1, sync_order++));
    };

    auto handle_rpc = [&](const std::vector<uint8_t>& payload) -> bool {
        BitReader reader(payload);
        uint8_t id = 0;
        uint8_t rpc_id = 0;
        uint32_t bit_length = 0;
        if (!reader.read_u8(id) || !reader.read_u8(rpc_id) ||
            !reader.read_compressed_u32(bit_length)) {
            PortLogWarn("samp", "rpc parse failed: payload=%zu bytes", payload.size());
            return true;
        }
        if (bit_length > reader.bits_left()) {
            PortLogWarn("samp", "rpc %u declares %u bits, only %zu left", (unsigned)rpc_id,
                        (unsigned)bit_length, reader.bits_left());
            return true;
        }
        rpc_count++;
        PortLogInfo("samp", "rx rpc #%llu id=%u bits=%u bytes=%zu", (unsigned long long)rpc_count,
                    (unsigned)rpc_id, (unsigned)bit_length, payload.size());

        if (rpc_id == 139) {
            if (!init_received) {
                PortLogInfo("samp", "RPC 139 InitGame received; player_id=%u", (unsigned)player_id);
                init_received = true;
                set_status("joined:" + std::to_string(player_id));
                push_event("system:Joined server as player " +
                           std::to_string(player_id) + ".");
                if (!class_sent && check_replies >= 2) {
                    const std::vector<uint8_t> body{0, 0, 0, 0};
                    if (!send_rpc(128, body, 32))
                        return false;
                    PortLogInfo("samp", "RPC 128 RequestClass sent after client checks (32-bit class 0)");
                    class_sent = true;
                }
                next_class_retry = Clock::now() + std::chrono::seconds(2);
            } else {
                PortLogInfo("samp", "RPC 139 duplicate ignored");
            }
        } else if (rpc_id == 128) {
            if (bit_length <= 32) {
                PortLogInfo("samp", "RPC 128 class list/selection ignored (bits=%u)",
                            (unsigned)bit_length);
                return true;
            }
            uint8_t outcome = 0;
            uint8_t team = 0;
            uint32_t skin = 0;
            uint8_t unknown = 0;
            float position[3] = {};
            float rotation = 0.0f;
            uint32_t weapons[3] = {};
            uint32_t ammo[3] = {};
            const bool parsed =
                reader.read_u8(outcome) && reader.read_u8(team) && reader.read_u32(skin) &&
                reader.read_u8(unknown) && reader.read_float(position[0]) &&
                reader.read_float(position[1]) && reader.read_float(position[2]) &&
                reader.read_float(rotation) && reader.read_u32(weapons[0]) &&
                reader.read_u32(weapons[1]) && reader.read_u32(weapons[2]) &&
                reader.read_u32(ammo[0]) && reader.read_u32(ammo[1]) &&
                reader.read_u32(ammo[2]);
            (void)team;
            (void)unknown;
            PortLogInfo("samp",
                        "RPC 128 class response parsed=%d selectable=%u team=%u skin=%u "
                        "pos=%.2f %.2f %.2f rot=%.2f weapons=%u,%u,%u ammo=%u,%u,%u",
                        parsed ? 1 : 0, (unsigned)outcome, (unsigned)team, (unsigned)skin,
                        parsed ? position[0] : 0.0f, parsed ? position[1] : 0.0f,
                        parsed ? position[2] : 0.0f, parsed ? rotation : 0.0f,
                        parsed ? weapons[0] : 0u, parsed ? weapons[1] : 0u,
                        parsed ? weapons[2] : 0u, parsed ? ammo[0] : 0u, parsed ? ammo[1] : 0u,
                        parsed ? ammo[2] : 0u);
            const bool sane = parsed && skin <= 311 &&
                              position[0] > -100000.0f && position[0] < 100000.0f &&
                              position[1] > -100000.0f && position[1] < 100000.0f &&
                              position[2] > -100000.0f && position[2] < 100000.0f;
            if (!parsed) {
                PortLogWarn("samp", "RPC 128 class response could not be parsed");
            } else if (outcome == 0) {
                PortLogWarn("samp", "RPC 128 class not selectable yet (login dialog pending?)");
                class_allowed = false;
            } else if (!sane) {
                PortLogWarn("samp", "RPC 128 class response ignored (invalid skin/position)");
            } else {
                class_allowed = true;
                class_retries = 0;
                class_time = Clock::now();
                SpawnInfo spawn;
                spawn.skin = static_cast<int>(skin);
                for (int index = 0; index < 3; ++index) {
                    spawn.position[index] = position[index];
                    spawn.weapons[index] = static_cast<int>(weapons[index]);
                    spawn.ammo[index] = static_cast<int>(ammo[index]);
                }
                spawn.rotation = rotation;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (queue_spawn_locked(spawn)) {
                        world_.skin = spawn.skin;
                        world_.fields |= kWorldSkin;
                        world_dirty_ = true;
                    }
                }
                local_skin_ = spawn.skin;
                PortLogInfo("samp", "spawn pending: skin=%d pos=%.2f %.2f %.2f rot=%.2f",
                            spawn.skin, spawn.position[0], spawn.position[1], spawn.position[2],
                            spawn.rotation);
            }
            next_class_retry = Clock::now() + std::chrono::seconds(1);
        } else if (rpc_id == 129) {
            uint32_t allow = 0;
            const bool read = reader.read_u32(allow);
            PortLogInfo("samp", "RPC 129 spawn response read=%d allow=%u spawned=%d", read ? 1 : 0,
                        (unsigned)allow, spawned ? 1 : 0);
            if (read && allow != 0 && !spawned) {
                if (!send_rpc(52, {}, 0))
                    return false;
                PortLogInfo("samp", "RPC 52 Spawn notification sent");
                spawned = true;
                set_status("spawned:" + std::to_string(player_id));
                push_event("system:Spawned as player " + std::to_string(player_id) + ".");
            } else if (read && allow == 0 && !spawned) {
                PortLogInfo("samp", "RPC 129 spawn not allowed yet; re-requesting class");
                spawn_requested = false;
                class_allowed = false;
                class_sent = false;
                class_retries = 0;
                next_class_retry = Clock::now() + std::chrono::seconds(1);
            }
        } else if (rpc_id == 61) {
            uint16_t dialog_id = 0;
            uint8_t style = 0;
            std::string title;
            std::string button1;
            std::string button2;
            std::string body;
            const bool parsed = reader.read_u16(dialog_id) && reader.read_u8(style) &&
                                reader.read_dynstr8(title) &&
                                reader.read_dynstr8(button1) &&
                                reader.read_dynstr8(button2) &&
                                reader.read_compressed_str(body, 4096);
            if (!parsed) {
                PortLogWarn("samp", "RPC 61 dialog could not be parsed");
            } else {
                Dialog dialog;
                dialog.id = static_cast<int>(dialog_id);
                dialog.style = static_cast<int>(style);
                dialog.title = sanitize_dialog(title);
                dialog.button1 = sanitize_dialog(button1);
                dialog.button2 = sanitize_dialog(button2);
                dialog.body = sanitize_dialog(body);
                const bool empty_check = dialog.id == 65535 && dialog.title.size() <= 1 &&
                                         dialog.body.size() <= 1;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (empty_check) {
                        dialog_ = Dialog();
                        dialog_active_ = false;
                    } else {
                        dialog_ = dialog;
                        dialog_active_ = true;
                        ++dialog_generation_;
                    }
                }
                dialog_open = !empty_check;
                PortLogInfo("samp",
                            "RPC 61 dialog id=%d style=%u title=%zu body=%zu buttons=%zu/%zu",
                            dialog.id, (unsigned)dialog.style, dialog.title.size(),
                            dialog.body.size(), dialog.button1.size(), dialog.button2.size());
                if (empty_check)
                    PortLogInfo("samp",
                                "RPC 61 empty client-check dialog ignored (matches official)");
            }
        } else if (rpc_id == 68) {
            uint8_t team = 0;
            uint32_t skin = 0;
            uint8_t unknown = 0;
            float position[3] = {};
            float rotation = 0.0f;
            uint32_t weapons[3] = {};
            uint32_t ammo[3] = {};
            const bool parsed =
                reader.read_u8(team) && reader.read_u32(skin) && reader.read_u8(unknown) &&
                reader.read_float(position[0]) && reader.read_float(position[1]) &&
                reader.read_float(position[2]) && reader.read_float(rotation) &&
                reader.read_u32(weapons[0]) && reader.read_u32(weapons[1]) &&
                reader.read_u32(weapons[2]) && reader.read_u32(ammo[0]) &&
                reader.read_u32(ammo[1]) && reader.read_u32(ammo[2]);
            (void)team;
            (void)unknown;
            PortLogInfo("samp",
                        "RPC 68 spawn info parsed=%d skin=%u pos=%.2f %.2f %.2f rot=%.2f",
                        parsed ? 1 : 0, (unsigned)skin, parsed ? position[0] : 0.0f,
                        parsed ? position[1] : 0.0f, parsed ? position[2] : 0.0f,
                        parsed ? rotation : 0.0f);
            if (parsed) {
                SpawnInfo spawn;
                spawn.skin = static_cast<int>(skin);
                for (int index = 0; index < 3; ++index) {
                    spawn.position[index] = position[index];
                    spawn.weapons[index] = static_cast<int>(weapons[index]);
                    spawn.ammo[index] = static_cast<int>(ammo[index]);
                }
                spawn.rotation = rotation;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (queue_spawn_locked(spawn)) {
                        world_.skin = spawn.skin;
                        world_.fields |= kWorldSkin;
                        world_dirty_ = true;
                    }
                }
                local_skin_ = spawn.skin;
            }
        } else if (rpc_id == 12) {
            float x = 0.0f;
            float y = 0.0f;
            float z = 0.0f;
            if (reader.read_float(x) && reader.read_float(y) && reader.read_float(z)) {
                std::lock_guard<std::mutex> lock(mutex_);
                world_.position[0] = x;
                world_.position[1] = y;
                world_.position[2] = z;
                world_.fields |= kWorldPosition;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 12 position %.2f %.2f %.2f", x, y, z);
            }
        } else if (rpc_id == 19) {
            float heading = 0.0f;
            if (reader.read_float(heading)) {
                std::lock_guard<std::mutex> lock(mutex_);
                world_.heading = heading * 0.017453292519943295f;
                world_.fields |= kWorldHeading;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 19 heading %.2f", heading);
            }
        } else if (rpc_id == 14) {
            float health = 0.0f;
            if (reader.read_float(health)) {
                std::lock_guard<std::mutex> lock(mutex_);
                world_.health = health;
                world_.fields |= kWorldHealth;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 14 health %.1f", health);
            }
        } else if (rpc_id == 66) {
            float armour = 0.0f;
            if (reader.read_float(armour)) {
                std::lock_guard<std::mutex> lock(mutex_);
                world_.armour = armour;
                world_.fields |= kWorldArmour;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 66 armour %.1f", armour);
            }
        } else if (rpc_id == 32) {
            uint16_t joined = 0xFFFF;
            uint8_t team = 0;
            uint32_t raw_skin = 0;
            float position[3] = {};
            float heading = 0.0f;
            uint32_t colour = 0;
            uint8_t fighting_style = 0;
            bool valid = reader.read_u16(joined) && reader.read_u8(team) &&
                         reader.read_u32(raw_skin) && reader.read_float(position[0]) &&
                         reader.read_float(position[1]) && reader.read_float(position[2]) &&
                         reader.read_float(heading) && reader.read_u32(colour) &&
                         reader.read_u8(fighting_style);
            uint16_t unknown = 0;
            for (int index = 0; valid && index < 11; ++index)
                valid = reader.read_u16(unknown);
            if (!valid) {
                PortLogWarn("samp", "RPC 32 player add could not be parsed");
            } else if (joined == player_id || joined == 0xFFFF) {
                PortLogInfo("samp", "RPC 32 player add for local/invalid id=%u ignored",
                            (unsigned)joined);
            } else {
                std::lock_guard<std::mutex> lock(mutex_);
                RemotePlayer& remote = remote_players_[joined];
                remote.id = joined;
                remote.team = team;
                remote.skin = raw_skin <= 311 ? static_cast<uint16_t>(raw_skin) : 0;
                remote.has_skin = true;
                remote.fighting_style = fighting_style;
                for (int index = 0; index < 3; ++index)
                    remote.position[index] = position[index];
                heading_degrees_to_quat(heading, remote.rotation);
                remote.colour = colour;
                remote.health = 100.0f;
                remote.armour = 0.0f;
                remote.has_sync = true;
                remote.last_seen_ms = steady_ms();
                PortLogInfo("samp",
                            "RPC 32 player add id=%u team=%u skin=%u pos=%.2f %.2f %.2f "
                            "rot=%.2f colour=0x%08x fighting=%u npc=%d",
                            (unsigned)joined, (unsigned)team, (unsigned)remote.skin,
                            position[0], position[1], position[2], heading, (unsigned)colour,
                            (unsigned)fighting_style, remote.is_npc ? 1 : 0);
            }
        } else if (rpc_id == 44) {
            uint16_t object_id = 0xFFFF;
            uint32_t raw_model = 0;
            RemoteObject object;
            bool valid = reader.read_u16(object_id) && reader.read_u32(raw_model) &&
                         reader.read_float(object.position[0]) &&
                         reader.read_float(object.position[1]) &&
                         reader.read_float(object.position[2]) &&
                         reader.read_float(object.rotation[0]) &&
                         reader.read_float(object.rotation[1]) &&
                         reader.read_float(object.rotation[2]) &&
                         reader.read_float(object.draw_distance) &&
                         reader.read_u8(object.no_camera_collision) &&
                         reader.read_u16(object.attached_vehicle) &&
                         reader.read_u16(object.attached_object);
            if (!valid) {
                PortLogWarn("samp", "RPC 44 object header could not be parsed");
            } else if (object.attached_vehicle != 0xFFFF || object.attached_object != 0xFFFF) {
                valid = reader.read_float(object.attach_offset[0]) &&
                        reader.read_float(object.attach_offset[1]) &&
                        reader.read_float(object.attach_offset[2]) &&
                        reader.read_float(object.attach_rotation[0]) &&
                        reader.read_float(object.attach_rotation[1]) &&
                        reader.read_float(object.attach_rotation[2]) &&
                        reader.read_u8(object.sync_rotation);
                if (!valid)
                    PortLogWarn("samp", "RPC 44 object attachment could not be parsed");
            }
            if (valid && object_id != 0xFFFF) {
                valid = reader.read_u8(object.material_count);
                for (uint8_t index = 0; valid && index < object.material_count; ++index) {
                    uint8_t material_type = 0;
                    valid = reader.read_u8(material_type) &&
                            SkipObjectMaterial(reader, material_type);
                }
                object.id = object_id;
                object.model = static_cast<int32_t>(raw_model);
                if (!valid) {
                    PortLogWarn("samp", "RPC 44 object %u materials could not be parsed",
                                (unsigned)object_id);
                } else if (object.model < 0 || object.model >= 20000) {
                    PortLogWarn("samp", "RPC 44 object %u has invalid model %d",
                                (unsigned)object_id, (int)object.model);
                } else {
                    std::lock_guard<std::mutex> lock(mutex_);
                    remote_objects_[object_id] = object;
                    PortLogInfo("samp",
                                "RPC 44 object id=%u model=%d pos=%.2f %.2f %.2f rot=%.2f %.2f %.2f "
                                "dist=%.1f nocam=%u attached=%u/%u materials=%u",
                                (unsigned)object_id, (int)object.model, object.position[0],
                                object.position[1], object.position[2], object.rotation[0],
                                object.rotation[1], object.rotation[2], object.draw_distance,
                                (unsigned)object.no_camera_collision,
                                (unsigned)object.attached_vehicle, (unsigned)object.attached_object,
                                (unsigned)object.material_count);
                }
            }
        } else if (rpc_id == 45) {
            uint16_t object_id = 0xFFFF;
            float position[3] = {};
            if (reader.read_u16(object_id) && reader.read_float(position[0]) &&
                reader.read_float(position[1]) && reader.read_float(position[2])) {
                std::lock_guard<std::mutex> lock(mutex_);
                auto entry = remote_objects_.find(object_id);
                if (entry != remote_objects_.end()) {
                    for (int index = 0; index < 3; ++index)
                        entry->second.position[index] = position[index];
                }
            }
        } else if (rpc_id == 46) {
            uint16_t object_id = 0xFFFF;
            float rotation[3] = {};
            if (reader.read_u16(object_id) && reader.read_float(rotation[0]) &&
                reader.read_float(rotation[1]) && reader.read_float(rotation[2])) {
                std::lock_guard<std::mutex> lock(mutex_);
                auto entry = remote_objects_.find(object_id);
                if (entry != remote_objects_.end()) {
                    for (int index = 0; index < 3; ++index)
                        entry->second.rotation[index] = rotation[index];
                }
            }
        } else if (rpc_id == 47) {
            uint16_t object_id = 0xFFFF;
            if (reader.read_u16(object_id)) {
                std::lock_guard<std::mutex> lock(mutex_);
                remote_objects_.erase(object_id);
            }
        } else if (rpc_id == 84) {
            uint16_t object_id = 0xFFFF;
            uint8_t material_type = 0;
            if (reader.read_u16(object_id) && reader.read_u8(material_type) &&
                SkipObjectMaterial(reader, material_type)) {
                static unsigned material_packets = 0;
                ++material_packets;
                if (material_packets == 1 || material_packets % 100 == 0) {
                    PortLogInfo("samp", "RPC 84 object material packets=%u last_object=%u",
                                material_packets, (unsigned)object_id);
                }
            }
        } else if (rpc_id == 164) {
            uint16_t vehicle_id = 0xFFFF;
            uint32_t raw_model = 0;
            RemoteVehicle vehicle;
            float heading = 0.0f;
            uint32_t door_damage = 0;
            uint32_t panel_damage = 0;
            uint8_t light_damage = 0;
            uint8_t tire_damage = 0;
            uint8_t mod = 0;
            uint32_t body_colour1 = 0;
            uint32_t body_colour2 = 0;
            bool valid = reader.read_u16(vehicle_id) && reader.read_u32(raw_model) &&
                         reader.read_float(vehicle.position[0]) &&
                         reader.read_float(vehicle.position[1]) &&
                         reader.read_float(vehicle.position[2]) && reader.read_float(heading) &&
                         reader.read_u8(vehicle.colour1) && reader.read_u8(vehicle.colour2) &&
                         reader.read_float(vehicle.health) && reader.read_u8(vehicle.interior) &&
                         reader.read_u32(door_damage) && reader.read_u32(panel_damage) &&
                         reader.read_u8(light_damage) && reader.read_u8(tire_damage) &&
                         reader.read_u8(vehicle.siren);
            for (int index = 0; valid && index < 14; ++index)
                valid = reader.read_u8(mod);
            valid = valid && reader.read_u8(vehicle.paint_job) &&
                    reader.read_u32(body_colour1) && reader.read_u32(body_colour2);
            (void)door_damage;
            (void)panel_damage;
            (void)light_damage;
            (void)tire_damage;
            (void)body_colour1;
            (void)body_colour2;
            if (!valid) {
                PortLogWarn("samp", "RPC 164 vehicle add could not be parsed");
            } else if (raw_model < 400 || raw_model > 611 || vehicle_id == 0xFFFF) {
                PortLogWarn("samp", "RPC 164 vehicle %u invalid model=%u",
                            (unsigned)vehicle_id, (unsigned)raw_model);
            } else {
                vehicle.id = vehicle_id;
                vehicle.model = static_cast<int32_t>(raw_model);
                heading_degrees_to_quat(heading, vehicle.rotation);
                vehicle.last_seen_ms = steady_ms();
                std::lock_guard<std::mutex> lock(mutex_);
                remote_vehicles_[vehicle_id] = vehicle;
                PortLogInfo("samp",
                            "RPC 164 vehicle add id=%u model=%d pos=%.2f %.2f %.2f rot=%.2f "
                            "colours=%u/%u health=%.1f interior=%u siren=%u",
                            (unsigned)vehicle_id, (int)vehicle.model, vehicle.position[0],
                            vehicle.position[1], vehicle.position[2], heading,
                            (unsigned)vehicle.colour1, (unsigned)vehicle.colour2, vehicle.health,
                            (unsigned)vehicle.interior, (unsigned)vehicle.siren);
            }
        } else if (rpc_id == 165) {
            uint16_t vehicle_id = 0xFFFF;
            if (reader.read_u16(vehicle_id)) {
                std::lock_guard<std::mutex> lock(mutex_);
                remote_vehicles_.erase(vehicle_id);
                PortLogInfo("samp", "RPC 165 vehicle remove id=%u", (unsigned)vehicle_id);
            }
        } else if (rpc_id == 159) {
            uint16_t vehicle_id = 0xFFFF;
            float position[3] = {};
            if (reader.read_u16(vehicle_id) && reader.read_float(position[0]) &&
                reader.read_float(position[1]) && reader.read_float(position[2])) {
                std::lock_guard<std::mutex> lock(mutex_);
                auto entry = remote_vehicles_.find(vehicle_id);
                if (entry != remote_vehicles_.end()) {
                    for (int index = 0; index < 3; ++index)
                        entry->second.position[index] = position[index];
                }
            }
        } else if (rpc_id == 160) {
            uint16_t vehicle_id = 0xFFFF;
            float heading = 0.0f;
            if (reader.read_u16(vehicle_id) && reader.read_float(heading)) {
                std::lock_guard<std::mutex> lock(mutex_);
                auto entry = remote_vehicles_.find(vehicle_id);
                if (entry != remote_vehicles_.end())
                    heading_degrees_to_quat(heading, entry->second.rotation);
            }
        } else if (rpc_id == 147) {
            uint16_t vehicle_id = 0xFFFF;
            float health = 0.0f;
            if (reader.read_u16(vehicle_id) && reader.read_float(health)) {
                std::lock_guard<std::mutex> lock(mutex_);
                auto entry = remote_vehicles_.find(vehicle_id);
                if (entry != remote_vehicles_.end())
                    entry->second.health = health;
            }
        } else if (rpc_id == 148) {
            uint16_t trailer_id = 0xFFFF;
            uint16_t vehicle_id = 0xFFFF;
            if (reader.read_u16(trailer_id) && reader.read_u16(vehicle_id)) {
                std::lock_guard<std::mutex> lock(mutex_);
                auto entry = remote_vehicles_.find(vehicle_id);
                if (entry != remote_vehicles_.end())
                    entry->second.trailer = trailer_id;
            }
        } else if (rpc_id == 149) {
            uint16_t vehicle_id = 0xFFFF;
            if (reader.read_u16(vehicle_id)) {
                std::lock_guard<std::mutex> lock(mutex_);
                auto entry = remote_vehicles_.find(vehicle_id);
                if (entry != remote_vehicles_.end())
                    entry->second.trailer = 0xFFFF;
            }
        } else if (rpc_id == 153) {
            uint32_t target = 0;
            uint32_t skin = 0;
            if (reader.read_u32(target) && reader.read_u32(skin)) {
                if (target == player_id) {
                    local_skin_ = static_cast<int>(skin);
                    std::lock_guard<std::mutex> lock(mutex_);
                    world_.skin = static_cast<int>(skin);
                    world_.fields |= kWorldSkin;
                    world_dirty_ = true;
                    PortLogInfo("samp", "RPC 153 local skin %u", (unsigned)skin);
                } else {
                    std::lock_guard<std::mutex> lock(mutex_);
                    RemotePlayer& remote = remote_players_[static_cast<uint16_t>(target)];
                    remote.id = static_cast<uint16_t>(target);
                    remote.skin = static_cast<uint16_t>(skin);
                    remote.has_skin = true;
                    PortLogInfo("samp", "RPC 153 remote %u skin %u", (unsigned)target,
                                (unsigned)skin);
                }
            }
        } else if (rpc_id == 156) {
            uint8_t interior = 0;
            if (reader.read_u8(interior)) {
                std::lock_guard<std::mutex> lock(mutex_);
                world_.interior = interior;
                world_.fields |= kWorldInterior;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 156 interior %u", (unsigned)interior);
            }
        } else if (rpc_id == 29) {
            uint8_t hour = 0;
            uint8_t minute = 0;
            if (reader.read_u8(hour) && reader.read_u8(minute)) {
                std::lock_guard<std::mutex> lock(mutex_);
                world_.hour = hour;
                world_.minute = minute;
                world_.fields |= kWorldTime;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 29 time %02u:%02u", (unsigned)hour, (unsigned)minute);
            }
        } else if (rpc_id == 94) {
            uint8_t hour = 0;
            if (reader.read_u8(hour)) {
                std::lock_guard<std::mutex> lock(mutex_);
                world_.hour = hour;
                world_.minute = 0;
                world_.fields |= kWorldTime;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 94 world time %02u:00", (unsigned)hour);
            }
        } else if (rpc_id == 152) {
            uint8_t weather = 0;
            if (reader.read_u8(weather)) {
                std::lock_guard<std::mutex> lock(mutex_);
                world_.weather = weather;
                world_.fields |= kWorldWeather;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 152 weather %u", (unsigned)weather);
            }
        } else if (rpc_id == 15) {
            uint8_t controllable = 0;
            if (reader.read_u8(controllable)) {
                std::lock_guard<std::mutex> lock(mutex_);
                world_.controllable = controllable != 0 ? 1 : 0;
                world_.fields |= kWorldControllable;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 15 controllable %u", (unsigned)controllable);
            }
        } else if (rpc_id == 18) {
            uint32_t raw_amount = 0;
            if (reader.read_u32(raw_amount)) {
                const int32_t amount = static_cast<int32_t>(raw_amount);
                std::lock_guard<std::mutex> lock(mutex_);
                money_ += amount;
                world_.money = money_;
                world_.fields |= kWorldMoney;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 18 money %+d -> %d", (int)amount, money_);
            }
        } else if (rpc_id == 20) {
            std::lock_guard<std::mutex> lock(mutex_);
            money_ = 0;
            world_.money = 0;
            world_.fields |= kWorldMoney;
            world_dirty_ = true;
            PortLogInfo("samp", "RPC 20 reset money");
        } else if (rpc_id == 133) {
            uint8_t wanted = 0;
            if (reader.read_u8(wanted)) {
                std::lock_guard<std::mutex> lock(mutex_);
                wanted_ = wanted;
                world_.wanted = wanted;
                world_.fields |= kWorldWanted;
                world_dirty_ = true;
                PortLogInfo("samp", "RPC 133 wanted %u", (unsigned)wanted);
            }
        } else if (rpc_id == 137) {
            uint16_t joined = 0xFFFF;
            uint32_t colour = 0;
            uint8_t is_npc = 0;
            std::string name;
            if (reader.read_u16(joined) && reader.read_u32(colour) &&
                reader.read_u8(is_npc) && reader.read_dynstr8(name)) {
                std::lock_guard<std::mutex> lock(mutex_);
                RemotePlayer& remote = remote_players_[joined];
                remote.id = joined;
                remote.colour = colour;
                remote.is_npc = is_npc != 0;
                remote.name = sanitize_dialog(name);
                PortLogInfo("samp", "RPC 137 player join id=%u name=%s npc=%d", (unsigned)joined,
                            remote.name.c_str(), remote.is_npc ? 1 : 0);
            }
        } else if (rpc_id == 72) {
            uint16_t target = 0xFFFF;
            uint32_t colour = 0;
            if (reader.read_u16(target) && reader.read_u32(colour)) {
                std::lock_guard<std::mutex> lock(mutex_);
                RemotePlayer& remote = remote_players_[target];
                remote.id = target;
                remote.colour = colour;
            }
        } else if (rpc_id == 103) {
            uint8_t type = 0;
            uint32_t address = 0;
            uint16_t offset = 0;
            uint16_t count = 0;
            if (reader.read_u8(type) && reader.read_u32(address) &&
                reader.read_u16(offset) && reader.read_u16(count)) {
                const uint32_t reply_index = check_replies++;
                const uint32_t check_address =
                    reply_index == 0 ? 0x3824f064u : 0x382504b2u;
                PortLogInfo("samp",
                            "RPC 103 client check type=%u address=0x%08x offset=%u count=%u "
                            "reply=%u (0x%08x)",
                            (unsigned)type, (unsigned)address, (unsigned)offset, (unsigned)count,
                            (unsigned)(reply_index + 1), (unsigned)check_address);
                BitWriter reply;
                reply.write_u8(type);
                reply.write_u32(check_address);
                reply.write_u8(0);
                if (!send_rpc(103, reply.data(), static_cast<uint32_t>(reply.bit_size())))
                    return false;
                if (check_replies >= 2 && init_received && !class_sent) {
                    const std::vector<uint8_t> body{0, 0, 0, 0};
                    if (!send_rpc(128, body, 32))
                        return false;
                    PortLogInfo("samp",
                                "RPC 128 RequestClass sent after second client check "
                                "(32-bit class 0)");
                    class_sent = true;
                    next_class_retry = Clock::now() + std::chrono::seconds(2);
                }
            }
        } else if (rpc_id == 83) {
            if (bit_length >= 33) {
                PortLogInfo("samp", "RPC 83 select-textdraw toggle; replying clickedid=4095");
                BitWriter reply;
                reply.write_u16(0x0FFFu);
                if (!send_rpc(83, reply.data(), 16))
                    return false;
            }
        } else if (rpc_id == 138 || rpc_id == 163) {
            uint16_t leaving = 0xFFFF;
            if (reader.read_u16(leaving)) {
                PortLogInfo("samp", "RPC %u player left id=%u", (unsigned)rpc_id,
                            (unsigned)leaving);
                std::lock_guard<std::mutex> lock(mutex_);
                remote_players_.erase(leaving);
            }
        } else if (rpc_id == 166) {
            uint16_t dead = 0xFFFF;
            if (reader.read_u16(dead)) {
                std::lock_guard<std::mutex> lock(mutex_);
                auto entry = remote_players_.find(dead);
                if (entry != remote_players_.end()) {
                    entry->second.health = 0.0f;
                    entry->second.last_seen_ms = steady_ms();
                }
                PortLogInfo("samp", "RPC 166 player death id=%u", (unsigned)dead);
            }
        } else if (rpc_id == 130) {
            uint8_t reason = 0xFF;
            const bool read = reader.read_u8(reason);
            static const char* const reason_names[] = {
                "ignore", "version mismatch", "bad name", "bad mod", "no player slot", "success",
            };
            const char* reason_name =
                read && reason < sizeof(reason_names) / sizeof(reason_names[0])
                    ? reason_names[reason]
                    : "unknown";
            PortLogError("samp", "server denied connection: reason=%u (%s) read=%d",
                         (unsigned)reason, reason_name, read ? 1 : 0);
            finish(std::string("server denied connection: ") + reason_name);
        } else if (rpc_id == 101) {
            uint16_t sender = 0xFFFF;
            uint8_t length = 0;
            std::vector<uint8_t> text;
            if (reader.read_u16(sender) && reader.read_u8(length) &&
                reader.read_bytes(length, text)) {
                push_event("chat:" + std::to_string(sender) + '\t' + sanitize(text));
            } else {
                PortLogWarn("samp", "RPC 101 chat could not be parsed");
            }
        } else if (rpc_id == 93) {
            uint32_t colour = 0;
            uint32_t length = 0;
            std::vector<uint8_t> text;
            if (reader.read_u32(colour) && reader.read_u32(length) && length <= 255 &&
                reader.read_bytes(length, text)) {
                const std::string message = sanitize(text);
                if (!login_noted && message.find("automatically logged in") != std::string::npos) {
                    login_noted = true;
                    login_note_time = Clock::now();
                    PortLogInfo("samp",
                                "auto-login note received; spawn notification waits for local spawn");
                }
                push_event("system:" + message);
            } else {
                PortLogWarn("samp", "RPC 93 client message could not be parsed");
            }
        } else if (!unknown_rpc[rpc_id]) {
            unknown_rpc[rpc_id] = true;
            PortLogInfo("samp", "unhandled RPC id=%u bits=%u (logged once)", (unsigned)rpc_id,
                        (unsigned)bit_length);
        }
        return true;
    };

    PortLogInfo("samp", "sending initial open connection request");
    if (!send_raw({kOpenConnectionRequest, 0, 0})) {
        finish("cannot send open request");
        return;
    }

    while (running_) {
        pollfd descriptor{};
        descriptor.fd = socket;
        descriptor.events = POLLIN;
        const int ready = poll(&descriptor, 1, 50);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            PortLogError("samp", "poll failed: %s", strerror(errno));
            finish("poll failed");
            return;
        }

        const Clock::time_point now = Clock::now();
        const uint64_t current_ms = steady_ms();

        if (current_ms - last_remote_purge >= 1000) {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto entry = remote_players_.begin(); entry != remote_players_.end();) {
                if (entry->second.last_seen_ms != 0 &&
                    current_ms - entry->second.last_seen_ms > 10000) {
                    PortLogInfo("samp", "remote player %u timed out", (unsigned)entry->first);
                    entry = remote_players_.erase(entry);
                } else {
                    ++entry;
                }
            }
            last_remote_purge = current_ms;
        }

        if (ready > 0) {
            uint8_t buffer[8192];
            const ssize_t received = recv(socket, buffer, sizeof(buffer), 0);
            if (received < 0) {
                if (errno == EINTR || errno == EAGAIN)
                    continue;
                PortLogError("samp", "recv failed: %s", strerror(errno));
                finish("recv failed");
                return;
            }
            if (received > 0) {
                const std::vector<uint8_t> data(buffer, buffer + received);
                PortLogInfo("samp", "rx raw #%llu %zd bytes first=0x%02x",
                            (unsigned long long)++rx_raw_count, received, (unsigned)data[0]);

                if (received == 2 && data[0] == kOpenConnectionReply) {
                    PortLogInfo("samp", "open connection reply received");
                    if (!request_sent) {
                        if (!send_reliable({kConnectionRequest})) {
                            finish("cannot send connection request");
                            return;
                        }
                        request_sent = true;
                    }
                } else if (received == 3 && data[0] == kOpenConnectionCookie) {
                    const uint16_t cookie = read_u16(data.data() + 1);
                    const uint16_t retry = static_cast<uint16_t>(cookie ^ 0x6969);
                    PortLogInfo("samp", "open connection cookie=0x%04x retry=0x%04x", (unsigned)cookie,
                                (unsigned)retry);
                    if (!send_raw({kOpenConnectionRequest, static_cast<uint8_t>(retry & 0xFF),
                                   static_cast<uint8_t>((retry >> 8) & 0xFF)})) {
                        finish("cannot send open retry");
                        return;
                    }
                    last_open = now;
                } else {
                    Datagram datagram;
                    if (parse_datagram(data, datagram)) {
                        std::vector<uint16_t> ack_messages;
                        for (const ReliablePacket& packet : datagram.packets) {
                            PortLogInfo("samp", "rx packet id=0x%02x size=%zu reliability=%u seq=%u",
                                        packet.payload.empty() ? 0u : (unsigned)packet.payload[0],
                                        packet.payload.size(), (unsigned)packet.reliability,
                                        (unsigned)packet.message);
                            if (packet.reliability == kReliable ||
                                packet.reliability == kReliableOrdered ||
                                packet.reliability == kReliableSequenced)
                                ack_messages.push_back(packet.message);
                            if (packet.payload.empty())
                                continue;

                            const uint8_t packet_id = packet.payload[0];
                            if (packet_id == kAuthKey && !auth_sent) {
                                if (packet.payload.size() < 2) {
                                    finish("short auth challenge");
                                    return;
                                }
                                const uint8_t length = packet.payload[1];
                                if (packet.payload.size() < static_cast<std::size_t>(2 + length)) {
                                    finish("short auth challenge");
                                    return;
                                }
                                std::string challenge(
                                    reinterpret_cast<const char*>(packet.payload.data() + 2),
                                    length);
                                const std::string::size_type nul = challenge.find('\0');
                                if (nul != std::string::npos)
                                    challenge.resize(nul);
                                PortLogInfo("samp", "auth challenge length=%zu text=%s",
                                            challenge.size(),
                                            challenge.size() <= 32 ? challenge.c_str() : "(long)");
                                const std::string response = auth_response(challenge);
                                if (response.empty()) {
                                    PortLogError("samp", "unknown auth challenge");
                                    finish("unknown auth challenge");
                                    return;
                                }
                                PortLogInfo("samp", "auth response length=%zu", response.size());
                                std::vector<uint8_t> auth{
                                    static_cast<uint8_t>(kAuthKey),
                                    static_cast<uint8_t>(response.size()),
                                };
                                auth.insert(auth.end(), response.begin(), response.end());
                                if (!send_reliable(auth)) {
                                    finish("cannot send auth response");
                                    return;
                                }
                                auth_sent = true;
                            } else if (packet_id == kConnectionRequestAccepted && !accepted) {
                                if (packet.payload.size() < 13) {
                                    finish("short connection accepted");
                                    return;
                                }
                                player_id = read_u16(packet.payload.data() + 7);
                                token = read_u32(packet.payload.data() + 9);
                                accepted = true;
                                accept_time = now;
                                PortLogInfo("samp",
                                            "connection accepted: player_id=%u token=0x%08x",
                                            (unsigned)player_id, (unsigned)token);
                                push_event("system:Connected. Authenticating...");

                                if (!incoming_sent) {
                                    std::vector<uint8_t> incoming{kNewIncomingConnection};
                                    const uint8_t* address = reinterpret_cast<const uint8_t*>(
                                        &server.sin_addr.s_addr);
                                    incoming.insert(incoming.end(), address, address + 4);
                                    incoming.push_back(static_cast<uint8_t>(port & 0xFF));
                                    incoming.push_back(
                                        static_cast<uint8_t>((port >> 8) & 0xFF));
                                    if (!send_reliable(incoming)) {
                                        finish("cannot send incoming connection");
                                        return;
                                    }
                                    incoming_sent = true;
                                }

                                if (!join_sent) {
                                    std::vector<uint8_t> rpc;
                                    const uint8_t version[4] = {
                                        static_cast<uint8_t>(4057 & 0xFF),
                                        static_cast<uint8_t>((4057 >> 8) & 0xFF),
                                        static_cast<uint8_t>((4057 >> 16) & 0xFF),
                                        static_cast<uint8_t>((4057 >> 24) & 0xFF),
                                    };
                                    rpc.insert(rpc.end(), version, version + 4);
                                    rpc.push_back(1);
                                    rpc.push_back(static_cast<uint8_t>(name.size()));
                                    rpc.insert(rpc.end(), name.begin(), name.end());
                                    const uint32_t join_token = token ^ 4057;
                                    rpc.push_back(static_cast<uint8_t>(join_token & 0xFF));
                                    rpc.push_back(
                                        static_cast<uint8_t>((join_token >> 8) & 0xFF));
                                    rpc.push_back(
                                        static_cast<uint8_t>((join_token >> 16) & 0xFF));
                                    rpc.push_back(
                                        static_cast<uint8_t>((join_token >> 24) & 0xFF));
                                    rpc.push_back(static_cast<uint8_t>(sizeof(kJoinKey) - 1));
                                    rpc.insert(rpc.end(), kJoinKey,
                                               kJoinKey + sizeof(kJoinKey) - 1);
                                    rpc.push_back(
                                        static_cast<uint8_t>(sizeof(kJoinVersion) - 1));
                                    rpc.insert(rpc.end(), kJoinVersion,
                                               kJoinVersion + sizeof(kJoinVersion) - 1);
                                    rpc.push_back(
                                        static_cast<uint8_t>(join_token & 0xFF));
                                    rpc.push_back(
                                        static_cast<uint8_t>((join_token >> 8) & 0xFF));
                                    rpc.push_back(
                                        static_cast<uint8_t>((join_token >> 16) & 0xFF));
                                    rpc.push_back(
                                        static_cast<uint8_t>((join_token >> 24) & 0xFF));

                                    BitWriter writer;
                                    writer.write_u8(kRpc);
                                    writer.write_u8(25);
                                    writer.compressed_u32(
                                        static_cast<uint32_t>(rpc.size() * 8));
                                    writer.write_bytes(rpc);
                                    if (!send_reliable(writer.data())) {
                                        finish("cannot send client join");
                                        return;
                                    }
                                    join_sent = true;
                                    join_time = now;
                                    PortLogInfo("samp",
                                                "client join sent: name=%s version=%s protocol=4057 "
                                                "token=0x%08x challenge=0x%08x key_len=%zu "
                                                "rpc_bytes=%zu",
                                                name.c_str(), kJoinVersion, (unsigned)token,
                                                (unsigned)join_token, sizeof(kJoinKey) - 1,
                                                rpc.size());
                                }
                            } else if (packet_id == kRpc) {
                                if (!handle_rpc(packet.payload)) {
                                    finish("cannot send RPC");
                                    return;
                                }
                                if (!running_)
                                    return;
                            } else if (packet_id == 207) {
                                RemotePlayer remote;
                                if (parse_remote_player(packet.payload, player_id, remote)) {
                                    std::lock_guard<std::mutex> lock(mutex_);
                                    RemotePlayer& entry = remote_players_[remote.id];
                                    remote.skin = entry.skin;
                                    remote.has_skin = entry.has_skin;
                                    remote.is_npc = entry.is_npc;
                                    remote.team = entry.team;
                                    remote.fighting_style = entry.fighting_style;
                                    remote.name = entry.name;
                                    remote.colour = entry.colour;
                                    remote.has_sync = true;
                                    entry = remote;
                                } else {
                                    PortLogWarn("samp", "remote player packet 207 parse failed (%zu bytes)",
                                                packet.payload.size());
                                }
                            } else if (packet_id == 200) {
                                BitReader reader(packet.payload);
                                uint8_t ignored = 0;
                                uint16_t sync_player = 0xFFFF;
                                uint16_t vehicle_id = 0xFFFF;
                                uint16_t analog = 0;
                                uint16_t keys = 0;
                                uint16_t car_health = 0;
                                float w = 1.0f;
                                float x = 0.0f;
                                float y = 0.0f;
                                float z = 0.0f;
                                float position[3] = {};
                                float velocity[3] = {};
                                uint8_t health_armour = 0;
                                uint8_t weapon = 0;
                                bool has_siren = false;
                                bool has_gear = false;
                                bool has_train = false;
                                bool has_trailer = false;
                                uint16_t trailer_id = 0xFFFF;
                                bool valid =
                                    reader.read_u8(ignored) && reader.read_u16(sync_player) &&
                                    reader.read_u16(vehicle_id) && reader.read_u16(analog) &&
                                    reader.read_u16(analog) && reader.read_u16(keys) &&
                                    reader.read_norm_quat(w, x, y, z) &&
                                    reader.read_float(position[0]) &&
                                    reader.read_float(position[1]) &&
                                    reader.read_float(position[2]) &&
                                    reader.read_vector(velocity[0], velocity[1], velocity[2]) &&
                                    reader.read_u16(car_health) &&
                                    reader.read_u8(health_armour) && reader.read_u8(weapon);
                                if (valid) {
                                    valid = reader.read_bit(has_siren) && reader.read_bit(has_gear) &&
                                            reader.read_bit(has_train);
                                    if (valid && has_train) {
                                        float train_speed = 0.0f;
                                        valid = reader.read_float(train_speed);
                                    }
                                    if (valid) {
                                        valid = reader.read_bit(has_trailer);
                                        if (valid && has_trailer)
                                            valid = reader.read_u16(trailer_id);
                                    }
                                }
                                if (!valid) {
                                    PortLogWarn("samp", "vehicle sync 200 parse failed (%zu bytes)",
                                                packet.payload.size());
                                } else {
                                    std::lock_guard<std::mutex> lock(mutex_);
                                    auto remote = remote_players_.find(sync_player);
                                    if (remote != remote_players_.end()) {
                                        remote->second.has_sync = false;
                                        remote->second.last_seen_ms = steady_ms();
                                    }
                                    auto entry = remote_vehicles_.find(vehicle_id);
                                    if (entry == remote_vehicles_.end()) {
                                        static bool logged_missing_vehicle = false;
                                        if (!logged_missing_vehicle) {
                                            logged_missing_vehicle = true;
                                            PortLogWarn("samp",
                                                        "vehicle sync 200 for unknown id=%u player=%u",
                                                        (unsigned)vehicle_id,
                                                        (unsigned)sync_player);
                                        }
                                    } else {
                                        RemoteVehicle& vehicle = entry->second;
                                        for (int index = 0; index < 3; ++index) {
                                            vehicle.position[index] = position[index];
                                            vehicle.velocity[index] = velocity[index];
                                        }
                                        vehicle.rotation[0] = x;
                                        vehicle.rotation[1] = y;
                                        vehicle.rotation[2] = z;
                                        vehicle.rotation[3] = w;
                                        vehicle.health = static_cast<float>(car_health);
                                        vehicle.siren = has_siren ? 1 : 0;
                                        if (has_trailer)
                                            vehicle.trailer = trailer_id;
                                        vehicle.last_seen_ms = steady_ms();
                                    }
                                }
                            } else if (packet_id == 209) {
                                BitReader reader(packet.payload);
                                uint8_t ignored = 0;
                                uint16_t sync_player = 0xFFFF;
                                uint16_t vehicle_id = 0xFFFF;
                                uint8_t seat = 0;
                                float roll[3] = {};
                                float direction[3] = {};
                                float position[3] = {};
                                float velocity[3] = {};
                                float turn[3] = {};
                                float health = 0.0f;
                                const bool valid =
                                    reader.read_u8(ignored) && reader.read_u16(sync_player) &&
                                    reader.read_u16(vehicle_id) && reader.read_u8(seat) &&
                                    reader.read_float(roll[0]) && reader.read_float(roll[1]) &&
                                    reader.read_float(roll[2]) &&
                                    reader.read_float(direction[0]) &&
                                    reader.read_float(direction[1]) &&
                                    reader.read_float(direction[2]) &&
                                    reader.read_float(position[0]) &&
                                    reader.read_float(position[1]) &&
                                    reader.read_float(position[2]) &&
                                    reader.read_float(velocity[0]) &&
                                    reader.read_float(velocity[1]) &&
                                    reader.read_float(velocity[2]) &&
                                    reader.read_float(turn[0]) && reader.read_float(turn[1]) &&
                                    reader.read_float(turn[2]) && reader.read_float(health);
                                (void)seat;
                                (void)roll;
                                (void)direction;
                                (void)turn;
                                if (!valid) {
                                    PortLogWarn("samp", "unoccupied sync 209 parse failed (%zu bytes)",
                                                packet.payload.size());
                                } else {
                                    std::lock_guard<std::mutex> lock(mutex_);
                                    auto entry = remote_vehicles_.find(vehicle_id);
                                    if (entry != remote_vehicles_.end()) {
                                        RemoteVehicle& vehicle = entry->second;
                                        for (int index = 0; index < 3; ++index) {
                                            vehicle.position[index] = position[index];
                                            vehicle.velocity[index] = velocity[index];
                                        }
                                        vehicle.health = health;
                                        vehicle.last_seen_ms = steady_ms();
                                    }
                                }
                            } else if (packet_id == 210) {
                                BitReader reader(packet.payload);
                                uint8_t ignored = 0;
                                uint16_t sync_player = 0xFFFF;
                                uint16_t trailer_id = 0xFFFF;
                                float position[3] = {};
                                float w = 1.0f;
                                float x = 0.0f;
                                float y = 0.0f;
                                float z = 0.0f;
                                float velocity[3] = {};
                                float turn[3] = {};
                                const bool valid =
                                    reader.read_u8(ignored) && reader.read_u16(sync_player) &&
                                    reader.read_u16(trailer_id) &&
                                    reader.read_float(position[0]) &&
                                    reader.read_float(position[1]) &&
                                    reader.read_float(position[2]) &&
                                    reader.read_norm_quat(w, x, y, z) &&
                                    reader.read_float(velocity[0]) &&
                                    reader.read_float(velocity[1]) &&
                                    reader.read_float(velocity[2]) &&
                                    reader.read_float(turn[0]) && reader.read_float(turn[1]) &&
                                    reader.read_float(turn[2]);
                                (void)turn;
                                if (!valid) {
                                    PortLogWarn("samp", "trailer sync 210 parse failed (%zu bytes)",
                                                packet.payload.size());
                                } else {
                                    std::lock_guard<std::mutex> lock(mutex_);
                                    auto entry = remote_vehicles_.find(trailer_id);
                                    if (entry != remote_vehicles_.end()) {
                                        RemoteVehicle& vehicle = entry->second;
                                        for (int index = 0; index < 3; ++index) {
                                            vehicle.position[index] = position[index];
                                            vehicle.velocity[index] = velocity[index];
                                        }
                                        vehicle.rotation[0] = x;
                                        vehicle.rotation[1] = y;
                                        vehicle.rotation[2] = z;
                                        vehicle.rotation[3] = w;
                                        vehicle.last_seen_ms = steady_ms();
                                    }
                                }
                            } else if (packet_id == 211) {
                                BitReader reader(packet.payload);
                                uint8_t ignored = 0;
                                uint16_t sync_player = 0xFFFF;
                                uint16_t vehicle_id = 0xFFFF;
                                uint8_t seat_flags = 0;
                                uint8_t weapon = 0;
                                uint8_t health = 0;
                                uint8_t armour = 0;
                                uint16_t analog = 0;
                                float position[3] = {};
                                const bool valid =
                                    reader.read_u8(ignored) && reader.read_u16(sync_player) &&
                                    reader.read_u16(vehicle_id) && reader.read_u8(seat_flags) &&
                                    reader.read_u8(weapon) && reader.read_u8(health) &&
                                    reader.read_u8(armour) && reader.read_u16(analog) &&
                                    reader.read_u16(analog) && reader.read_u16(analog) &&
                                    reader.read_float(position[0]) &&
                                    reader.read_float(position[1]) &&
                                    reader.read_float(position[2]);
                                (void)seat_flags;
                                (void)weapon;
                                (void)health;
                                (void)armour;
                                if (!valid) {
                                    PortLogWarn("samp", "passenger sync 211 parse failed (%zu bytes)",
                                                packet.payload.size());
                                } else {
                                    std::lock_guard<std::mutex> lock(mutex_);
                                    auto remote = remote_players_.find(sync_player);
                                    if (remote != remote_players_.end()) {
                                        remote->second.has_sync = false;
                                        remote->second.last_seen_ms = steady_ms();
                                    }
                                    auto entry = remote_vehicles_.find(vehicle_id);
                                    if (entry != remote_vehicles_.end()) {
                                        RemoteVehicle& vehicle = entry->second;
                                        for (int index = 0; index < 3; ++index)
                                            vehicle.position[index] = position[index];
                                        vehicle.last_seen_ms = steady_ms();
                                    }
                                }
                            } else if (packet_id == 32 || packet_id == 33) {
                                PortLogError("samp", "server closed the connection (packet id=%u)",
                                             (unsigned)packet_id);
                                finish("server closed the connection");
                                return;
                            }
                        }

                        if (!ack_messages.empty()) {
                            PortLogInfo("samp", "acking %zu reliable packets", ack_messages.size());
                            if (!send_raw(build_ack(ack_messages))) {
                                finish("cannot send ack");
                                return;
                            }
                        }
                    } else {
                        PortLogWarn("samp", "datagram parse failed (%zd bytes)", received);
                    }
                }
            }
        }

        if (!request_sent && now - last_open > std::chrono::seconds(1)) {
            PortLogInfo("samp", "no open reply yet, retrying open request");
            if (!send_raw({kOpenConnectionRequest, 0, 0})) {
                finish("cannot resend open request");
                return;
            }
            last_open = now;
        }

        if (join_sent && !init_received && now - join_time > std::chrono::seconds(20)) {
            const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    now - join_time)
                                    .count();
            PortLogError("samp", "no InitGame after %lld ms; giving up", (long long)waited);
            finish("no init game");
            return;
        }

        if (accepted && !join_sent && now - accept_time > std::chrono::seconds(5)) {
            PortLogError("samp", "join was not sent within 5 s of accept");
            finish("join not sent");
            return;
        }

        if (init_received) {
            while (true) {
                std::string chat;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (chat_queue_.empty())
                        break;
                    chat = std::move(chat_queue_.front());
                    chat_queue_.pop_front();
                }
                std::vector<uint8_t> body;
                body.push_back(static_cast<uint8_t>(chat.size()));
                body.insert(body.end(), chat.begin(), chat.end());
                PortLogInfo("samp", "sending chat length=%zu", chat.size());
                if (!send_rpc(101, body, static_cast<uint32_t>(body.size() * 8))) {
                    finish("cannot send chat");
                    return;
                }
            }
        }

        if (init_received) {
            while (true) {
                DialogResponse response;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (dialog_responses_.empty())
                        break;
                    response = dialog_responses_.front();
                    dialog_responses_.pop_front();
                }
                BitWriter body;
                body.write_u16(static_cast<uint16_t>(response.id));
                body.write_u8(static_cast<uint8_t>(response.response));
                body.write_u16(static_cast<uint16_t>(response.list_item));
                body.write_dynstr8(response.text);
                PortLogInfo("samp", "RPC 62 dialog response id=%d response=%d listitem=%d text=%zu",
                            response.id, response.response, response.list_item,
                            response.text.size());
                if (!send_rpc(62, body.data(), static_cast<uint32_t>(body.bit_size())))
                    return;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (dialog_active_ && dialog_.id == response.id) {
                        dialog_active_ = false;
                        dialog_ = Dialog();
                    }
                }
                dialog_open = false;
                class_retries = 0;
                spawn_requested = false;
                next_class_retry = now + std::chrono::milliseconds(500);
            }
        }

        const bool class_gate =
            check_replies >= 2 || now - join_time >= std::chrono::seconds(8);
        if (init_received && !spawned && !class_allowed && !dialog_open && class_retries < 8 &&
            now >= next_class_retry && class_gate) {
            const std::vector<uint8_t> body{0, 0, 0, 0};
            if (!send_rpc(128, body, 32))
                return;
            if (!class_sent) {
                class_sent = true;
                PortLogInfo("samp", "RPC 128 RequestClass sent (client-check fallback)");
            } else {
                PortLogInfo("samp", "RPC 128 RequestClass retry %d/8", class_retries + 1);
            }
            ++class_retries;
            next_class_retry = now + std::chrono::seconds(2);
        }

        if (init_received && class_allowed && !spawned && !dialog_open) {
            const bool class_settled = now - class_time >= std::chrono::milliseconds(190);
            const bool spawn_settled = spawn_applied_.load();
            const bool login_settled = login_noted &&
                now - login_note_time >= std::chrono::milliseconds(186);
            if (!spawn_requested && class_settled && login_settled && spawn_settled) {
                if (!send_rpc(52, {}, 0)) {
                    finish("cannot request spawn");
                    return;
                }
                spawn_requested = true;
                PortLogInfo("samp",
                            "RPC 52 spawn notification sent (after login + local spawn, "
                            "%.0f ms after class, %.0f ms after note)",
                            std::chrono::duration<double, std::milli>(now - class_time).count(),
                            std::chrono::duration<double, std::milli>(now - login_note_time).count());
            } else if (!spawn_requested && login_noted && !spawn_settled) {
                static bool logged_wait = false;
                if (!logged_wait) {
                    logged_wait = true;
                    PortLogInfo("samp", "RPC 52 waiting for local spawn apply");
                }
            }
        }

        if (spawned) {
            bool send_death = false;
            uint8_t death_reason = 255;
            uint16_t death_killer = 0xFFFF;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (death_pending_) {
                    send_death = true;
                    death_reason = death_reason_;
                    death_killer = death_killer_;
                }
            }
            if (send_death) {
                const std::vector<uint8_t> body{
                    death_reason,
                    static_cast<uint8_t>(death_killer & 0xFF),
                    static_cast<uint8_t>(death_killer >> 8),
                };
                if (!send_rpc(53, body, 24)) {
                    finish("cannot send player death");
                    return;
                }
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    death_pending_ = false;
                    death_notified_ = true;
                }
                PortLogInfo("samp", "death notification sent reason=%u killer=%u",
                            (unsigned)death_reason, (unsigned)death_killer);
            }
        }

        if (spawned && spawn_applied_.load() &&
            now - last_sync >= std::chrono::milliseconds(100)) {
            PlayerState state;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                state = player_;
            }
            if (state.valid) {
                if (!send_sync(state)) {
                    finish("cannot send player sync");
                    return;
                }
                last_sync = now;
            }
        }
    }

    PortLogInfo("samp", "run loop ended (tx_raw=%llu rx_raw=%llu rpcs=%llu syncs=%llu)",
                (unsigned long long)tx_raw_count, (unsigned long long)rx_raw_count,
                (unsigned long long)rpc_count, (unsigned long long)sync_sent);
    if (socket >= 0)
        close(socket);
    active_ = false;
    if (running_) {
        running_ = false;
        set_status("offline");
    }
}

}  // namespace samp
