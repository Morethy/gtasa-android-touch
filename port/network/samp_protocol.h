#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace samp {

enum PacketId : uint8_t {
    kConnectionRequest = 11,
    kAuthKey = 12,
    kRpc = 20,
    kOpenConnectionRequest = 24,
    kOpenConnectionReply = 25,
    kOpenConnectionCookie = 26,
    kNewIncomingConnection = 30,
    kConnectionRequestAccepted = 34,
};

enum Reliability : uint8_t {
    kUnreliable = 6,
    kUnreliableSequenced = 7,
    kReliable = 8,
    kReliableOrdered = 9,
    kReliableSequenced = 10,
};

struct Encryption {
    explicit Encryption(const char* key_hex);
    std::array<uint8_t, 256> key;
    std::array<uint8_t, 256> encrypt;
};

const Encryption& encryption();

std::vector<uint8_t> encrypt_datagram(const uint8_t* data, std::size_t size, uint16_t port);
std::vector<uint8_t> encrypt_datagram(const std::vector<uint8_t>& data, uint16_t port);
std::vector<uint8_t> decrypt_datagram(const uint8_t* data, std::size_t size, uint16_t port);

class BitWriter {
public:
    void write_bit(bool value);
    void write_bits(uint32_t value, int count);
    void write_u8(uint8_t value);
    void write_u16(uint16_t value);
    void write_u32(uint32_t value);
    void write_float(float value);
    void write_bytes(const uint8_t* data, std::size_t size);
    void write_bytes(const std::vector<uint8_t>& data);
    void write_dynstr8(const std::string& value);
    void write_compressed_str(const std::string& value);
    void compressed_u16(uint16_t value);
    void compressed_u32(uint32_t value);
    void align();
    std::size_t bit_size() const { return bit_size_; }
    const std::vector<uint8_t>& data() const { return data_; }

private:
    void ensure_byte();
    std::vector<uint8_t> data_;
    std::size_t bit_size_ = 0;
};

class BitReader {
public:
    BitReader(const uint8_t* data, std::size_t size);
    explicit BitReader(const std::vector<uint8_t>& data);

    bool read_bit(bool& value);
    bool read_bits(int count, uint32_t& value);
    bool read_u8(uint8_t& value);
    bool read_u16(uint16_t& value);
    bool read_u32(uint32_t& value);
    bool read_float(float& value);
    bool read_norm_quat(float& w, float& x, float& y, float& z);
    bool read_vector(float& x, float& y, float& z);
    bool read_bytes(std::size_t size, std::vector<uint8_t>& value);
    bool read_dynstr8(std::string& value);
    bool read_compressed_str(std::string& value, std::size_t max_length = 255);
    bool read_body_bits(uint32_t count, std::vector<uint8_t>& value);
    bool read_compressed_u16(uint16_t& value);
    bool read_compressed_u32(uint32_t& value);
    std::size_t position() const { return bit_position_; }
    std::size_t bits_left() const;

private:
    const uint8_t* data_;
    std::size_t size_;
    std::size_t bit_position_ = 0;
};

struct ReliablePacket {
    uint16_t message = 0;
    uint8_t reliability = 0;
    uint8_t channel = 0;
    uint16_t ordering = 0;
    std::vector<uint8_t> payload;
    std::size_t bit_length = 0;
};

struct Datagram {
    std::vector<uint16_t> acks;
    std::vector<ReliablePacket> packets;
};

bool parse_datagram(const uint8_t* data, std::size_t size, Datagram& out);
bool parse_datagram(const std::vector<uint8_t>& data, Datagram& out);
std::vector<uint8_t> build_reliable(const std::vector<uint8_t>& payload, uint16_t message,
                                    bool ordered = false, uint8_t channel = 0,
                                    uint16_t ordering = 0);
std::vector<uint8_t> build_unreliable_sequenced(const std::vector<uint8_t>& payload,
                                                uint16_t message, uint8_t channel,
                                                uint16_t ordering);
std::vector<uint8_t> build_ack(const std::vector<uint16_t>& numbers);

}  // namespace samp
