#pragma once

#include <cstdint>
#include <string>

namespace samp {

struct JoinResult {
    bool joined = false;
    std::string error;
    uint16_t player_id = 0xFFFF;
    uint32_t token = 0;
};

class Client {
public:
    Client() = default;
    ~Client();

    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    bool join(const std::string& host, uint16_t port, const std::string& name,
              int timeout_ms, JoinResult& result);

private:
    int socket_ = -1;
    uint16_t port_ = 0;
    uint16_t message_number_ = 0;
};

}  // namespace samp
