#include "samp_client.h"
#include "samp_protocol.h"
#include "samp_session.h"
#include "samp_tables.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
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

    {
        const std::string text = "Welcome to SA-MP!\nPlease login to continue.";
        samp::BitWriter writer;
        writer.write_dynstr8("Login");
        writer.write_compressed_str(text);
        samp::BitReader reader(writer.data());
        std::string title;
        std::string body;
        expect(reader.read_dynstr8(title), "dynstr8 read");
        expect(title == "Login", "dynstr8 value");
        expect(reader.read_compressed_str(body), "compressed string read");
        expect(body == text, "compressed string value");
    }

    {
        samp::BitWriter writer;
        writer.write_u8(20);
        writer.write_u8(61);
        samp::BitWriter body;
        body.write_u16(42);
        body.write_u8(1);
        body.write_dynstr8("Login");
        body.write_dynstr8("OK");
        body.write_dynstr8("");
        body.write_compressed_str("Enter your password.");
        writer.compressed_u32(static_cast<uint32_t>(body.bit_size()));
        writer.write_bytes(body.data());
        samp::BitReader reader(writer.data());
        uint8_t packet = 0;
        uint8_t rpc = 0;
        uint32_t bits = 0;
        uint16_t id = 0;
        uint8_t style = 0;
        std::string title;
        std::string button1;
        std::string button2;
        std::string text;
        expect(reader.read_u8(packet) && packet == 20, "dialog packet id");
        expect(reader.read_u8(rpc) && rpc == 61, "dialog rpc id");
        expect(reader.read_compressed_u32(bits), "dialog bit length");
        expect(bits == body.bit_size(), "dialog bit length value");
        expect(reader.read_u16(id) && id == 42, "dialog id");
        expect(reader.read_u8(style) && style == 1, "dialog style");
        expect(reader.read_dynstr8(title) && title == "Login", "dialog title");
        expect(reader.read_dynstr8(button1) && button1 == "OK", "dialog button1");
        expect(reader.read_dynstr8(button2) && button2.empty(), "dialog button2");
        expect(reader.read_compressed_str(text) && text == "Enter your password.",
               "dialog body");
    }

    {
        samp::BitWriter writer;
        writer.write_bit(false);
        writer.write_bit(false);
        writer.write_bit(false);
        writer.write_bit(false);
        writer.write_u16(65535);
        writer.write_u16(0);
        writer.write_u16(0);
        samp::BitReader reader(writer.data());
        float w = 0.0f;
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        expect(reader.read_norm_quat(w, x, y, z), "norm quat read");
        expect(x > 0.999f && y < 0.001f && z < 0.001f && w < 0.001f,
               "norm quat values");
    }

    {
        samp::BitWriter writer;
        writer.write_float(10.0f);
        writer.write_u16(65535);
        writer.write_u16(32767);
        writer.write_u16(32768);
        samp::BitReader reader(writer.data());
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        expect(reader.read_vector(x, y, z), "compressed vector read");
        expect(x > 9.9f && x < 10.1f, "compressed vector x");
        expect(y > -0.1f && y < 0.1f, "compressed vector y");
        expect(z > -0.1f && z < 0.1f, "compressed vector z");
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

int run_session_test(const std::string& host, uint16_t port, const std::string& name) {
    samp::Session session;
    if (!session.start(host, port, name)) {
        std::cerr << "SESSION_FAILED " << session.status() << '\n';
        return 1;
    }

    bool spawned = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (std::chrono::steady_clock::now() < deadline) {
        const std::string status = session.status();
        if (status.rfind("spawned:", 0) == 0) {
            spawned = true;
            break;
        }
        if (status.rfind("error:", 0) == 0)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (!spawned) {
        std::cerr << "SESSION_FAILED " << session.status() << '\n';
        session.stop();
        return 1;
    }

    samp::SpawnInfo spawn;
    if (session.pending_spawn_info(spawn)) {
        std::cout << "SESSION_SPAWN " << spawn.skin << ' ' << spawn.position[0] << ' '
                  << spawn.position[1] << ' ' << spawn.position[2] << ' '
                  << spawn.rotation << '\n';
    } else {
        std::cout << "SESSION_SPAWN none\n";
    }
    session.mark_spawn_applied();

    samp::PlayerState state;
    state.position[0] = 0.0f;
    state.position[1] = 0.0f;
    state.position[2] = 3.0f;
    state.velocity[0] = 0.0f;
    state.velocity[1] = 0.0f;
    state.velocity[2] = 0.0f;
    state.rotation[3] = 1.0f;
    state.health = 100.0f;
    state.armour = 0.0f;
    state.valid = true;
    session.set_player_state(state);
    session.send_chat("session probe");

    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    const std::string status = session.status();
    if (!session.active() || status.rfind("error:", 0) == 0) {
        std::cerr << "SESSION_FAILED " << status << '\n';
        session.stop();
        return 1;
    }

    std::cout << "SESSION_OK " << status << '\n';
    session.stop();
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) == "--session") {
        if (argc < 4) {
            std::cerr << "SESSION_FAILED usage\n";
            return 1;
        }
        uint16_t port = 0;
        try {
            const int value = std::stoi(argv[3]);
            if (value <= 0 || value > 65535)
                throw std::out_of_range("port");
            port = static_cast<uint16_t>(value);
        } catch (...) {
            std::cerr << "SESSION_FAILED invalid port\n";
            return 1;
        }
        return run_session_test(argv[2], port, argc > 4 ? argv[4] : "SessionTest");
    }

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
