#include "samp_session.h"

#include "samp_protocol.h"
#include "samp_tables.h"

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

const char kJoinKey[] = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA934";
const char kJoinVersion[] = "0.3.7-R2";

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

float percent_from_nibble(uint8_t value) {
    if (value == 0x0F)
        return 100.0f;
    if (value == 0)
        return 0.0f;
    return static_cast<float>(value) * 7.0f;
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

}  // namespace

Session::~Session() {
    stop();
}

bool Session::start(const std::string& host, uint16_t port, const std::string& name) {
    stop();
    if (host.empty() || name.empty() || name.size() > 255) {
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
        spawn_pending_ = false;
        spawn_applied_ = false;
        remote_players_.clear();
    }

    push_event("system:Joining " + host + ":" + std::to_string(port) + " as " + name + ".");
    running_ = true;
    active_ = true;
    try {
        thread_ = std::thread(&Session::run, this, host, port, name);
    } catch (...) {
        running_ = false;
        active_ = false;
        set_status("error:cannot start network thread");
        return false;
    }
    return true;
}

void Session::stop() {
    running_ = false;
    if (thread_.joinable())
        thread_.join();
    active_ = false;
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
    std::lock_guard<std::mutex> lock(mutex_);
    if (chat_queue_.size() >= 16)
        chat_queue_.pop_front();
    chat_queue_.push_back(std::move(text));
}

void Session::set_player_state(const PlayerState& state) {
    std::lock_guard<std::mutex> lock(mutex_);
    player_ = state;
}

bool Session::pending_spawn_info(SpawnInfo& spawn) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!spawn_pending_)
        return false;
    spawn = spawn_info_;
    return true;
}

void Session::mark_spawn_applied() {
    std::lock_guard<std::mutex> lock(mutex_);
    spawn_pending_ = false;
    spawn_applied_ = true;
}

std::vector<RemotePlayer> Session::remote_players() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<RemotePlayer> players;
    players.reserve(remote_players_.size());
    for (const auto& entry : remote_players_)
        players.push_back(entry.second);
    return players;
}

void Session::set_status(const std::string& status) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_ = status;
}

void Session::push_event(const std::string& event) {
    std::lock_guard<std::mutex> lock(mutex_);
    events_.push_back(event);
}

void Session::run(std::string host, uint16_t port, std::string name) {
    using Clock = std::chrono::steady_clock;

    int socket = -1;
    sockaddr_in server{};

    auto finish = [&](const std::string& error) {
        if (socket >= 0) {
            close(socket);
            socket = -1;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            spawn_pending_ = false;
            spawn_applied_ = false;
            remote_players_.clear();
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
    if (getaddrinfo(host.c_str(), port_text.c_str(), &hints, &addresses) != 0 || !addresses) {
        finish("cannot resolve server");
        return;
    }

    for (addrinfo* address = addresses; address; address = address->ai_next) {
        const int candidate =
            ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (candidate < 0)
            continue;
        if (connect(candidate, address->ai_addr, address->ai_addrlen) == 0) {
            socket = candidate;
            server = *reinterpret_cast<sockaddr_in*>(address->ai_addr);
            break;
        }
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
    bool spawn_requested = false;
    bool spawned = false;
    uint16_t player_id = 0xFFFF;
    uint32_t token = 0;
    Clock::time_point last_open = Clock::now();
    Clock::time_point accept_time;
    Clock::time_point join_time;
    Clock::time_point last_sync;
    uint64_t last_remote_purge = 0;

    auto send_raw = [&](const std::vector<uint8_t>& packet) {
        const std::vector<uint8_t> encoded = encrypt_datagram(packet, port);
        const ssize_t sent = send(socket, encoded.data(), encoded.size(), 0);
        return sent == static_cast<ssize_t>(encoded.size());
    };

    auto send_reliable = [&](const std::vector<uint8_t>& payload) {
        return send_raw(build_reliable(payload, message++));
    };

    auto send_rpc = [&](uint8_t id, const std::vector<uint8_t>& body, uint32_t body_bits) {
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
        return send_raw(build_unreliable_sequenced(writer.data(), message++, 1, sync_order++));
    };

    auto handle_rpc = [&](const std::vector<uint8_t>& payload) -> bool {
        BitReader reader(payload);
        uint8_t id = 0;
        uint8_t rpc_id = 0;
        uint32_t bit_length = 0;
        if (!reader.read_u8(id) || !reader.read_u8(rpc_id) ||
            !reader.read_compressed_u32(bit_length))
            return true;
        if (bit_length > reader.bits_left())
            return true;

        if (rpc_id == 139) {
            if (!init_received) {
                init_received = true;
                set_status("joined:" + std::to_string(player_id));
                push_event("system:Joined server as player " +
                           std::to_string(player_id) + ".");
                if (!class_sent) {
                    const std::vector<uint8_t> body{0, 0};
                    if (!send_rpc(128, body, 16))
                        return false;
                    class_sent = true;
                }
            }
        } else if (rpc_id == 128) {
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

            if (parsed && outcome != 0) {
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
                    spawn_info_ = spawn;
                    spawn_pending_ = true;
                    spawn_applied_ = false;
                }
            }

            if (class_sent && !spawn_requested) {
                if (!send_rpc(129, {}, 0))
                    return false;
                spawn_requested = true;
            }
        } else if (rpc_id == 129) {
            uint32_t allow = 0;
            if (reader.read_u32(allow) && allow != 0 && !spawned) {
                if (!send_rpc(52, {}, 0))
                    return false;
                spawned = true;
                set_status("spawned:" + std::to_string(player_id));
                push_event("system:Spawned as player " + std::to_string(player_id) + ".");
            }
        } else if (rpc_id == 101) {
            uint16_t sender = 0xFFFF;
            uint8_t length = 0;
            std::vector<uint8_t> text;
            if (reader.read_u16(sender) && reader.read_u8(length) &&
                reader.read_bytes(length, text)) {
                push_event("chat:" + std::to_string(sender) + '\t' + sanitize(text));
            }
        } else if (rpc_id == 93) {
            uint32_t colour = 0;
            uint32_t length = 0;
            std::vector<uint8_t> text;
            if (reader.read_u32(colour) && reader.read_u32(length) && length <= 255 &&
                reader.read_bytes(length, text)) {
                push_event("system:" + sanitize(text));
            }
        } else if (rpc_id == 138) {
            uint16_t leaving = 0xFFFF;
            if (reader.read_u16(leaving)) {
                std::lock_guard<std::mutex> lock(mutex_);
                remote_players_.erase(leaving);
            }
        }
        return true;
    };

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
            finish("poll failed");
            return;
        }

        const Clock::time_point now = Clock::now();
        const uint64_t current_ms = steady_ms();

        if (current_ms - last_remote_purge >= 1000) {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto entry = remote_players_.begin(); entry != remote_players_.end();) {
                if (current_ms - entry->second.last_seen_ms > 10000)
                    entry = remote_players_.erase(entry);
                else
                    ++entry;
            }
            last_remote_purge = current_ms;
        }

        if (ready > 0) {
            uint8_t buffer[8192];
            const ssize_t received = recv(socket, buffer, sizeof(buffer), 0);
            if (received < 0) {
                if (errno == EINTR || errno == EAGAIN)
                    continue;
                finish("recv failed");
                return;
            }
            if (received > 0) {
                const std::vector<uint8_t> data(buffer, buffer + received);

                if (received == 2 && data[0] == kOpenConnectionReply) {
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
                                const std::string response = auth_response(challenge);
                                if (response.empty()) {
                                    finish("unknown auth challenge");
                                    return;
                                }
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
                                }
                            } else if (packet_id == kRpc) {
                                if (!handle_rpc(packet.payload)) {
                                    finish("cannot send RPC");
                                    return;
                                }
                            } else if (packet_id == 207) {
                                RemotePlayer remote;
                                if (parse_remote_player(packet.payload, player_id, remote)) {
                                    std::lock_guard<std::mutex> lock(mutex_);
                                    remote_players_[remote.id] = remote;
                                }
                            } else if (packet_id == 32 || packet_id == 33) {
                                finish("server closed the connection");
                                return;
                            }
                        }

                        if (!ack_messages.empty()) {
                            if (!send_raw(build_ack(ack_messages))) {
                                finish("cannot send ack");
                                return;
                            }
                        }
                    }
                }
            }
        }

        if (!request_sent && now - last_open > std::chrono::seconds(1)) {
            if (!send_raw({kOpenConnectionRequest, 0, 0})) {
                finish("cannot resend open request");
                return;
            }
            last_open = now;
        }

        if (join_sent && !init_received && now - join_time > std::chrono::seconds(20)) {
            finish("no init game");
            return;
        }

        if (accepted && !join_sent && now - accept_time > std::chrono::seconds(5)) {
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
                if (!send_rpc(101, body, static_cast<uint32_t>(body.size() * 8))) {
                    finish("cannot send chat");
                    return;
                }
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

    if (socket >= 0)
        close(socket);
    active_ = false;
    if (running_) {
        running_ = false;
        set_status("offline");
    }
}

}  // namespace samp
