#include "samp_client.h"
#include "samp_protocol.h"
#include "samp_tables.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int failures = 0;

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL " << message << '\n';
        ++failures;
    }
}

int run_unit_tests() {
    for (uint16_t value : {static_cast<uint16_t>(0), static_cast<uint16_t>(7),
                           static_cast<uint16_t>(0x1234), static_cast<uint16_t>(0xFFFF)}) {
        samp::BitWriter writer;
        writer.compressed_u16(value);
        samp::BitReader reader(writer.data());
        uint16_t decoded = 0;
        expect(reader.read_compressed_u16(decoded), "compressed u16 read");
        expect(decoded == value, "compressed u16 roundtrip");
    }

    for (uint32_t value : {0u, 7u, 568u, 0x1234u, 0x123456u, 0x12345678u, 0xFFFFFFFFu}) {
        samp::BitWriter writer;
        writer.compressed_u32(value);
        samp::BitReader reader(writer.data());
        uint32_t decoded = 0;
        expect(reader.read_compressed_u32(decoded), "compressed u32 read");
        expect(decoded == value, "compressed u32 roundtrip");
    }

    const std::vector<uint8_t> plain{24, 0, 0};
    const std::vector<uint8_t> encoded = samp::encrypt_datagram(plain, 7777);
    expect(samp::decrypt_datagram(encoded.data(), encoded.size(), 7777) == plain,
           "datagram roundtrip");

    const std::vector<uint8_t> payload{1, 2, 3, 4, 5};
    const std::vector<uint8_t> reliable = samp::build_reliable(payload, 7);
    samp::Datagram datagram;
    expect(samp::parse_datagram(reliable, datagram), "reliable parse");
    expect(datagram.packets.size() == 1, "reliable packet count");
    if (datagram.packets.size() == 1) {
        expect(datagram.packets[0].message == 7, "reliable message number");
        expect(datagram.packets[0].payload == payload, "reliable payload");
    }

    const std::vector<uint8_t> ack = samp::build_ack({2, 3, 7});
    expect(samp::parse_datagram(ack, datagram), "ack parse");
    expect(datagram.acks == std::vector<uint16_t>({2, 3, 7}), "ack numbers");

    expect(samp::auth_response("188F705B5F8B5CB3") ==
               "375D20FBD0A05DECCAB08367E15E5FA5A77A3729",
           "auth table");
    expect(samp::auth_response("11E3AC26896D79") ==
               "2EEEAF8257D9782DE751427F061C04BA9B7BEF40",
           "computed auth challenge");

    if (failures == 0)
        std::cout << "UNIT_OK\n";
    return failures == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3)
        return run_unit_tests();

    const std::string host = argv[1];
    const std::string port_text = argv[2];
    const std::string name = argc > 3 ? argv[3] : "AndroidTest";
    uint16_t port = 0;
    try {
        const int value = std::stoi(port_text);
        if (value <= 0 || value > 65535)
            throw std::out_of_range("port");
        port = static_cast<uint16_t>(value);
    } catch (...) {
        std::cerr << "JOIN_FAILED invalid port\n";
        return 1;
    }

    samp::Client client;
    samp::JoinResult result;
    if (!client.join(host, port, name, 30000, result)) {
        std::cerr << "JOIN_FAILED " << result.error << '\n';
        return 1;
    }

    std::cout << "JOIN_OK " << result.player_id << " 0x" << std::hex << result.token << '\n';
    return 0;
}
