#include "samp_client.h"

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
#include <cstring>
#include <vector>

namespace samp {
namespace {

const char kJoinKey[] = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA934";
const char kJoinVersion[] = "0.3.7-R4";

void append_u16(std::vector<uint8_t>& out, uint16_t value) {
    out.push_back(static_cast<uint8_t>(value & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
}

void append_u32(std::vector<uint8_t>& out, uint32_t value) {
    append_u16(out, static_cast<uint16_t>(value & 0xFFFF));
    append_u16(out, static_cast<uint16_t>((value >> 16) & 0xFFFF));
}

uint16_t read_u16(const uint8_t* data) {
    return static_cast<uint16_t>(data[0] | (data[1] << 8));
}

uint32_t read_u32(const uint8_t* data) {
    return static_cast<uint32_t>(read_u16(data) | (read_u16(data + 2) << 16));
}

bool send_packet(int socket, const std::vector<uint8_t>& packet, uint16_t port) {
    const std::vector<uint8_t> encoded = encrypt_datagram(packet, port);
    const ssize_t sent = send(socket, encoded.data(), encoded.size(), 0);
    return sent == static_cast<ssize_t>(encoded.size());
}

std::vector<uint8_t> build_join_rpc(const std::string& name, uint32_t token) {
    std::vector<uint8_t> rpc;
    append_u32(rpc, 4057);
    rpc.push_back(1);
    rpc.push_back(static_cast<uint8_t>(name.size()));
    rpc.insert(rpc.end(), name.begin(), name.end());
    append_u32(rpc, token ^ 4057);
    rpc.push_back(static_cast<uint8_t>(sizeof(kJoinKey) - 1));
    rpc.insert(rpc.end(), kJoinKey, kJoinKey + sizeof(kJoinKey) - 1);
    rpc.push_back(static_cast<uint8_t>(sizeof(kJoinVersion) - 1));
    rpc.insert(rpc.end(), kJoinVersion, kJoinVersion + sizeof(kJoinVersion) - 1);
    return rpc;
}

}  // namespace

Client::~Client() {
    if (socket_ >= 0)
        close(socket_);
}

bool Client::join(const std::string& host, uint16_t port, const std::string& name,
                  int timeout_ms, JoinResult& result) {
    const auto started = std::chrono::steady_clock::now();
    result = JoinResult();
    PortLogInfo("samptest", "join begin host=%s port=%u name=%s timeout=%d ms", host.c_str(),
                (unsigned)port, name.c_str(), timeout_ms);
    if (name.empty() || name.size() > 255) {
        PortLogError("samptest", "invalid player name");
        result.error = "invalid player name";
        return false;
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    addrinfo* addresses = nullptr;
    const std::string port_text = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_text.c_str(), &hints, &addresses) != 0 || !addresses) {
        PortLogError("samptest", "cannot resolve %s:%s", host.c_str(), port_text.c_str());
        result.error = "cannot resolve server";
        return false;
    }

    sockaddr_in server{};
    for (addrinfo* address = addresses; address; address = address->ai_next) {
        const int socket = ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (socket < 0)
            continue;
        if (connect(socket, address->ai_addr, address->ai_addrlen) == 0) {
            socket_ = socket;
            server = *reinterpret_cast<sockaddr_in*>(address->ai_addr);
            break;
        }
        PortLogWarn("samptest", "connect failed: %s", strerror(errno));
        close(socket);
    }
    freeaddrinfo(addresses);
    if (socket_ < 0) {
        PortLogError("samptest", "cannot connect socket");
        result.error = "cannot connect socket";
        return false;
    }
    port_ = port;
    PortLogInfo("samptest", "socket connected");

    const auto finish = [&](const std::string& error) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - started)
                                 .count();
        PortLogError("samptest", "finish: %s after %lld ms (joined=%d player=%u token=0x%08x)",
                     error.c_str(), (long long)elapsed, result.joined ? 1 : 0,
                     (unsigned)result.player_id, (unsigned)result.token);
        result.error = error;
        close(socket_);
        socket_ = -1;
        return false;
    };

    const auto send_reliable = [&](const std::vector<uint8_t>& payload) {
        const uint16_t sequence = message_number_++;
        PortLogInfo("samptest", "tx reliable seq=%u payload=%zu id=0x%02x", (unsigned)sequence,
                    payload.size(), payload.empty() ? 0u : (unsigned)payload[0]);
        const std::vector<uint8_t> packet = build_reliable(payload, sequence);
        const bool sent = send_packet(socket_, packet, port_);
        if (!sent)
            PortLogError("samptest", "send failed: %s", strerror(errno));
        return sent;
    };

    bool open_reply = false;
    bool request_sent = false;
    bool auth_sent = false;
    bool accepted = false;
    bool incoming_sent = false;
    bool join_sent = false;
    bool joined = false;
    uint16_t player_id = 0xFFFF;
    uint32_t token = 0;
    const auto deadline = started + std::chrono::milliseconds(timeout_ms);

    PortLogInfo("samptest", "sending initial open connection request");
    if (!send_packet(socket_, {kOpenConnectionRequest, 0, 0}, port_))
        return finish("cannot send open request");

    while (std::chrono::steady_clock::now() < deadline) {
        pollfd descriptor{};
        descriptor.fd = socket_;
        descriptor.events = POLLIN;
        const int ready = poll(&descriptor, 1, 100);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            return finish("poll failed");
        }
        if (ready == 0)
            continue;

        uint8_t buffer[4096];
        const ssize_t received = recv(socket_, buffer, sizeof(buffer), 0);
        if (received < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            return finish("recv failed");
        }
        if (received == 0)
            continue;
        const std::vector<uint8_t> data(buffer, buffer + received);
        PortLogInfo("samptest", "rx %zd bytes first=0x%02x", received, (unsigned)data[0]);

        if (received == 2 && data[0] == kOpenConnectionReply) {
            PortLogInfo("samptest", "open connection reply");
            open_reply = true;
            if (!request_sent) {
                if (!send_reliable({kConnectionRequest}))
                    return finish("cannot send connection request");
                request_sent = true;
            }
            continue;
        }
        if (received == 3 && data[0] == kOpenConnectionCookie) {
            const uint16_t cookie = read_u16(data.data() + 1);
            const uint16_t retry = static_cast<uint16_t>(cookie ^ 0x6969);
            PortLogInfo("samptest", "open connection cookie=0x%04x retry=0x%04x", (unsigned)cookie,
                        (unsigned)retry);
            if (!send_packet(socket_,
                             {kOpenConnectionRequest, static_cast<uint8_t>(retry & 0xFF),
                              static_cast<uint8_t>((retry >> 8) & 0xFF)},
                             port_))
                return finish("cannot send open retry");
            continue;
        }

        Datagram datagram;
        if (!parse_datagram(data, datagram)) {
            PortLogWarn("samptest", "datagram parse failed (%zd bytes)", received);
            continue;
        }

        std::vector<uint16_t> ack_messages;
        for (const ReliablePacket& packet : datagram.packets) {
            if (packet.reliability == kReliable || packet.reliability == kReliableOrdered ||
                packet.reliability == kReliableSequenced)
                ack_messages.push_back(packet.message);
            if (packet.payload.empty())
                continue;

            const uint8_t packet_id = packet.payload[0];
            PortLogInfo("samptest", "rx packet id=0x%02x size=%zu reliability=%u seq=%u",
                        (unsigned)packet_id, packet.payload.size(), (unsigned)packet.reliability,
                        (unsigned)packet.message);
            if (packet_id == kAuthKey && !auth_sent) {
                if (packet.payload.size() < 2)
                    return finish("short auth challenge");
                const uint8_t length = packet.payload[1];
                if (packet.payload.size() < static_cast<std::size_t>(2 + length))
                    return finish("short auth challenge");
                std::string challenge(reinterpret_cast<const char*>(packet.payload.data() + 2),
                                      length);
                const std::string::size_type nul = challenge.find('\0');
                if (nul != std::string::npos)
                    challenge.resize(nul);
                PortLogInfo("samptest", "auth challenge length=%zu", challenge.size());
                const std::string response = auth_response(challenge);
                if (response.empty())
                    return finish("unknown auth challenge");
                PortLogInfo("samptest", "auth response length=%zu", response.size());
                std::vector<uint8_t> auth{static_cast<uint8_t>(kAuthKey),
                                          static_cast<uint8_t>(response.size())};
                auth.insert(auth.end(), response.begin(), response.end());
                if (!send_reliable(auth))
                    return finish("cannot send auth response");
                auth_sent = true;
            } else if (packet_id == kConnectionRequestAccepted && !accepted) {
                if (packet.payload.size() < 13)
                    return finish("short connection accepted");
                player_id = read_u16(packet.payload.data() + 7);
                token = read_u32(packet.payload.data() + 9);
                PortLogInfo("samptest", "connection accepted player_id=%u token=0x%08x",
                            (unsigned)player_id, (unsigned)token);
                if (!incoming_sent) {
                    std::vector<uint8_t> incoming{kNewIncomingConnection};
                    const uint8_t* address =
                        reinterpret_cast<const uint8_t*>(&server.sin_addr.s_addr);
                    incoming.insert(incoming.end(), address, address + 4);
                    append_u16(incoming, port_);
                    if (!send_reliable(incoming))
                        return finish("cannot send incoming connection");
                    incoming_sent = true;
                }
                if (!join_sent) {
                    const std::vector<uint8_t> rpc = build_join_rpc(name, token);
                    BitWriter writer;
                    writer.write_u8(kRpc);
                    writer.write_u8(25);
                    writer.compressed_u32(static_cast<uint32_t>(rpc.size() * 8));
                    writer.write_bytes(rpc);
                    if (!send_reliable(writer.data()))
                        return finish("cannot send client join");
                    join_sent = true;
                    PortLogInfo("samptest",
                                "client join sent protocol=4057 token=0x%08x challenge=0x%08x "
                                "rpc_bytes=%zu",
                                (unsigned)token, (unsigned)(token ^ 4057), rpc.size());
                }
                accepted = true;
            } else if (packet_id == kRpc) {
                BitReader reader(packet.payload);
                uint8_t id = 0;
                uint8_t rpc_id = 0;
                uint32_t bit_length = 0;
                if (reader.read_u8(id) && reader.read_u8(rpc_id) &&
                    reader.read_compressed_u32(bit_length)) {
                    PortLogInfo("samptest", "rx rpc id=%u bits=%u", (unsigned)rpc_id,
                                (unsigned)bit_length);
                    if (rpc_id == 130) {
                        uint8_t reason = 0xFF;
                        const bool read = reader.read_u8(reason);
                        static const char* const reason_names[] = {
                            "ignore", "version mismatch", "bad name", "bad mod",
                            "no player slot", "success",
                        };
                        const char* reason_name =
                            read && reason < sizeof(reason_names) / sizeof(reason_names[0])
                                ? reason_names[reason]
                                : "unknown";
                        PortLogError("samptest",
                                     "server denied connection: reason=%u (%s) read=%d",
                                     (unsigned)reason, reason_name, read ? 1 : 0);
                        return finish(std::string("server denied connection: ") + reason_name);
                    }
                    if (rpc_id == 128 || rpc_id == 139) {
                        PortLogInfo("samptest", "join confirmed by RPC %u", (unsigned)rpc_id);
                        joined = true;
                        break;
                    }
                } else {
                    PortLogWarn("samptest", "rpc parse failed in packet");
                }
            }
        }

        if (!ack_messages.empty()) {
            PortLogInfo("samptest", "acking %zu reliable packets", ack_messages.size());
            send_packet(socket_, build_ack(ack_messages), port_);
        }
        if (joined)
            break;
    }

    result.joined = joined;
    result.error = joined ? "" : (open_reply ? "join timed out" : "no open reply");
    result.player_id = player_id;
    result.token = token;
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - started)
                             .count();
    PortLogInfo("samptest", "join result joined=%d error=%s player=%u token=0x%08x elapsed=%lld ms",
                joined ? 1 : 0, result.error.c_str(), (unsigned)result.player_id,
                (unsigned)result.token, (long long)elapsed);
    close(socket_);
    socket_ = -1;
    return joined;
}

}  // namespace samp
