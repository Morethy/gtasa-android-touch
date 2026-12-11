#include "samp_protocol.h"

#include "samp_tables.h"

#include <cmath>
#include <cstring>

namespace samp {
namespace {

uint8_t hex_nibble(char value) {
    if (value >= '0' && value <= '9')
        return static_cast<uint8_t>(value - '0');
    if (value >= 'A' && value <= 'F')
        return static_cast<uint8_t>(value - 'A' + 10);
    if (value >= 'a' && value <= 'f')
        return static_cast<uint8_t>(value - 'a' + 10);
    return 0xFF;
}

// RakNet's StringCompressor frequency table, as used by SA-MP's dialogs.
const uint32_t kEnglishCharacterFrequencies[256] = {
0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 722, 0, 0, 2, 0, 0,
0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
11084, 58, 63, 1, 0, 31, 0, 317, 64, 64, 44, 0, 695, 62, 980, 266,
69, 67, 56, 7, 73, 3, 14, 2, 69, 1, 167, 9, 1, 2, 25, 94,
0, 195, 139, 34, 96, 48, 103, 56, 125, 653, 21, 5, 23, 64, 85, 44,
34, 7, 92, 76, 147, 12, 14, 57, 15, 39, 15, 1, 1, 1, 2, 3,
0, 3611, 845, 1077, 1884, 5870, 841, 1057, 2501, 3212, 164, 531, 2019, 1330, 3056, 4037,
848, 47, 2586, 2919, 4771, 1707, 535, 1106, 152, 1243, 100, 0, 2, 0, 10, 0,
0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

struct HuffmanNode {
    int left = -1;
    int right = -1;
    uint8_t value = 0;
    uint32_t weight = 0;
};

struct HuffmanTree {
    std::vector<HuffmanNode> nodes;
    std::vector<std::vector<bool> > codes;
    int root = -1;

    HuffmanTree() {
        nodes.reserve(511);
        codes.resize(256);
        std::vector<int> order;
        for (int value = 0; value < 256; ++value) {
            HuffmanNode node;
            node.value = static_cast<uint8_t>(value);
            node.weight = kEnglishCharacterFrequencies[value];
            if (node.weight == 0)
                node.weight = 1;
            nodes.push_back(node);
            insert_sorted(order, static_cast<int>(nodes.size()) - 1);
        }
        while (order.size() > 1) {
            const int lesser = order[0];
            const int greater = order[1];
            order.erase(order.begin());
            order.erase(order.begin());
            HuffmanNode parent;
            parent.left = lesser;
            parent.right = greater;
            parent.weight = nodes[lesser].weight + nodes[greater].weight;
            const int index = static_cast<int>(nodes.size());
            nodes.push_back(parent);
            insert_sorted(order, index);
        }
        root = order.empty() ? -1 : order[0];
        build_codes(root, std::vector<bool>());
    }

    void insert_sorted(std::vector<int>& order, int node) {
        std::vector<int>::iterator it = order.begin();
        while (it != order.end() && nodes[*it].weight < nodes[node].weight)
            ++it;
        order.insert(it, node);
    }

    void build_codes(int node, std::vector<bool> path) {
        if (node < 0)
            return;
        const HuffmanNode& current = nodes[node];
        if (current.left < 0 && current.right < 0) {
            codes[current.value] = path;
            return;
        }
        path.push_back(false);
        build_codes(current.left, path);
        path.back() = true;
        build_codes(current.right, path);
    }
};

const HuffmanTree& huffman_tree() {
    static const HuffmanTree tree;
    return tree;
}

}  // namespace

Encryption::Encryption(const char* key_hex) {
    key.fill(0);
    encrypt.fill(0);
    if (!key_hex)
        return;
    for (std::size_t index = 0; index < 256 && key_hex[index * 2] && key_hex[index * 2 + 1]; ++index) {
        const uint8_t high = hex_nibble(key_hex[index * 2]);
        const uint8_t low = hex_nibble(key_hex[index * 2 + 1]);
        key[index] = static_cast<uint8_t>((high << 4) | low);
    }
    for (std::size_t plain = 0; plain < 256; ++plain)
        encrypt[key[plain]] = static_cast<uint8_t>(plain);
}

const Encryption& encryption() {
    static const Encryption table(kSampKeyHex);
    return table;
}

std::vector<uint8_t> encrypt_datagram(const uint8_t* data, std::size_t size, uint16_t port) {
    std::vector<uint8_t> out(size + 1);
    uint8_t checksum = 0;
    const uint8_t mask = static_cast<uint8_t>((port ^ 0xCC) & 0xFF);
    for (std::size_t index = 0; index < size; ++index) {
        const uint8_t plain = data[index];
        checksum ^= static_cast<uint8_t>(plain & 0xAA);
        uint8_t value = encryption().encrypt[plain];
        if (index & 1)
            value ^= mask;
        out[index + 1] = value;
    }
    out[0] = checksum;
    return out;
}

std::vector<uint8_t> encrypt_datagram(const std::vector<uint8_t>& data, uint16_t port) {
    return encrypt_datagram(data.data(), data.size(), port);
}

std::vector<uint8_t> decrypt_datagram(const uint8_t* data, std::size_t size, uint16_t port) {
    if (size < 1)
        return {};
    std::vector<uint8_t> out(size - 1);
    uint8_t checksum = 0;
    const uint8_t mask = static_cast<uint8_t>((port ^ 0xCC) & 0xFF);
    for (std::size_t index = 0; index + 1 < size; ++index) {
        uint8_t value = data[index + 1];
        if (index & 1)
            value ^= mask;
        const uint8_t plain = encryption().key[value];
        checksum ^= static_cast<uint8_t>(plain & 0xAA);
        out[index] = plain;
    }
    return checksum == data[0] ? out : std::vector<uint8_t>();
}

void BitWriter::ensure_byte() {
    if ((bit_size_ & 7) == 0)
        data_.push_back(0);
}

void BitWriter::write_bit(bool value) {
    ensure_byte();
    if (value)
        data_.back() = static_cast<uint8_t>(data_.back() | (1u << (7 - (bit_size_ & 7))));
    ++bit_size_;
}

void BitWriter::write_bits(uint32_t value, int count) {
    for (int shift = count - 1; shift >= 0; --shift)
        write_bit(((value >> shift) & 1) != 0);
}

void BitWriter::write_u8(uint8_t value) {
    write_bits(value, 8);
}

void BitWriter::write_u16(uint16_t value) {
    write_u8(static_cast<uint8_t>(value & 0xFF));
    write_u8(static_cast<uint8_t>((value >> 8) & 0xFF));
}

void BitWriter::write_u32(uint32_t value) {
    write_u16(static_cast<uint16_t>(value & 0xFFFF));
    write_u16(static_cast<uint16_t>((value >> 16) & 0xFFFF));
}

void BitWriter::write_float(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    write_u32(bits);
}

void BitWriter::write_bytes(const uint8_t* data, std::size_t size) {
    for (std::size_t index = 0; index < size; ++index)
        write_u8(data[index]);
}

void BitWriter::write_bytes(const std::vector<uint8_t>& data) {
    write_bytes(data.data(), data.size());
}

void BitWriter::write_dynstr8(const std::string& value) {
    const std::size_t length = value.size() > 255 ? 255 : value.size();
    write_u8(static_cast<uint8_t>(length));
    write_bytes(reinterpret_cast<const uint8_t*>(value.data()), length);
}

void BitWriter::write_compressed_str(const std::string& value) {
    const HuffmanTree& tree = huffman_tree();
    std::vector<bool> bits;
    bits.reserve(value.size() * 8);
    for (std::string::const_iterator it = value.begin(); it != value.end(); ++it) {
        const std::vector<bool>& code = tree.codes[static_cast<uint8_t>(*it)];
        bits.insert(bits.end(), code.begin(), code.end());
        if (bits.size() > 60000)
            break;
    }
    compressed_u16(static_cast<uint16_t>(bits.size()));
    for (std::size_t index = 0; index < bits.size(); ++index)
        write_bit(bits[index]);
}

void BitWriter::compressed_u16(uint16_t value) {
    const uint8_t low = static_cast<uint8_t>(value & 0xFF);
    const uint8_t high = static_cast<uint8_t>((value >> 8) & 0xFF);
    if (high == 0) {
        write_bit(true);
        if ((low & 0xF0) == 0) {
            write_bit(true);
            write_bits(static_cast<uint32_t>(low & 0x0F), 4);
        } else {
            write_bit(false);
            write_u8(low);
        }
        return;
    }
    write_bit(false);
    const uint8_t bytes[2] = {low, high};
    write_bytes(bytes, 2);
}

void BitWriter::compressed_u32(uint32_t value) {
    const uint8_t bytes[4] = {
        static_cast<uint8_t>(value & 0xFF),
        static_cast<uint8_t>((value >> 8) & 0xFF),
        static_cast<uint8_t>((value >> 16) & 0xFF),
        static_cast<uint8_t>((value >> 24) & 0xFF),
    };
    for (int index = 3; index > 0; --index) {
        if (bytes[index] != 0) {
            write_bit(false);
            write_bytes(bytes, static_cast<std::size_t>(index + 1));
            return;
        }
        write_bit(true);
    }
    if ((bytes[0] & 0xF0) == 0) {
        write_bit(true);
        write_bits(static_cast<uint32_t>(bytes[0] & 0x0F), 4);
    } else {
        write_bit(false);
        write_u8(bytes[0]);
    }
}

void BitWriter::align() {
    while ((bit_size_ & 7) != 0)
        write_bit(false);
}

BitReader::BitReader(const uint8_t* data, std::size_t size) : data_(data), size_(size) {}

BitReader::BitReader(const std::vector<uint8_t>& data)
    : data_(data.data()), size_(data.size()) {}

bool BitReader::read_bit(bool& value) {
    if (bit_position_ >= size_ * 8)
        return false;
    value = ((data_[bit_position_ / 8] >> (7 - (bit_position_ & 7))) & 1) != 0;
    ++bit_position_;
    return true;
}

bool BitReader::read_bits(int count, uint32_t& value) {
    value = 0;
    for (int index = 0; index < count; ++index) {
        bool bit = false;
        if (!read_bit(bit))
            return false;
        value = (value << 1) | (bit ? 1u : 0u);
    }
    return true;
}

bool BitReader::read_u8(uint8_t& value) {
    uint32_t bits = 0;
    if (!read_bits(8, bits))
        return false;
    value = static_cast<uint8_t>(bits);
    return true;
}

bool BitReader::read_u16(uint16_t& value) {
    uint8_t low = 0;
    uint8_t high = 0;
    if (!read_u8(low) || !read_u8(high))
        return false;
    value = static_cast<uint16_t>(low | (high << 8));
    return true;
}

bool BitReader::read_u32(uint32_t& value) {
    uint16_t low = 0;
    uint16_t high = 0;
    if (!read_u16(low) || !read_u16(high))
        return false;
    value = static_cast<uint32_t>(low | (high << 16));
    return true;
}

bool BitReader::read_float(float& value) {
    uint32_t bits = 0;
    if (!read_u32(bits))
        return false;
    std::memcpy(&value, &bits, sizeof(value));
    return true;
}

bool BitReader::read_norm_quat(float& w, float& x, float& y, float& z) {
    bool w_negative = false;
    bool x_negative = false;
    bool y_negative = false;
    bool z_negative = false;
    uint16_t x_bits = 0;
    uint16_t y_bits = 0;
    uint16_t z_bits = 0;
    if (!read_bit(w_negative) || !read_bit(x_negative) || !read_bit(y_negative) ||
        !read_bit(z_negative) || !read_u16(x_bits) || !read_u16(y_bits) ||
        !read_u16(z_bits))
        return false;

    x = static_cast<float>(x_bits) / 65535.0f;
    y = static_cast<float>(y_bits) / 65535.0f;
    z = static_cast<float>(z_bits) / 65535.0f;
    if (x_negative)
        x = -x;
    if (y_negative)
        y = -y;
    if (z_negative)
        z = -z;

    float difference = 1.0f - x * x - y * y - z * z;
    if (difference < 0.0f)
        difference = 0.0f;
    w = std::sqrt(difference);
    if (w_negative)
        w = -w;
    return true;
}

bool BitReader::read_vector(float& x, float& y, float& z) {
    float magnitude = 0.0f;
    if (!read_float(magnitude))
        return false;
    if (magnitude <= 0.00001f) {
        x = y = z = 0.0f;
        return true;
    }

    uint16_t x_bits = 0;
    uint16_t y_bits = 0;
    uint16_t z_bits = 0;
    if (!read_u16(x_bits) || !read_u16(y_bits) || !read_u16(z_bits))
        return false;
    x = (static_cast<float>(x_bits) / 32767.5f - 1.0f) * magnitude;
    y = (static_cast<float>(y_bits) / 32767.5f - 1.0f) * magnitude;
    z = (static_cast<float>(z_bits) / 32767.5f - 1.0f) * magnitude;
    return true;
}

bool BitReader::read_bytes(std::size_t size, std::vector<uint8_t>& value) {
    value.clear();
    value.reserve(size);
    for (std::size_t index = 0; index < size; ++index) {
        uint8_t byte = 0;
        if (!read_u8(byte))
            return false;
        value.push_back(byte);
    }
    return true;
}

bool BitReader::read_dynstr8(std::string& value) {
    uint8_t length = 0;
    if (!read_u8(length))
        return false;
    std::vector<uint8_t> bytes;
    if (!read_bytes(length, bytes))
        return false;
    value.assign(bytes.begin(), bytes.end());
    return true;
}

bool BitReader::read_compressed_str(std::string& value, std::size_t max_length) {
    uint16_t bit_length = 0;
    if (!read_compressed_u16(bit_length))
        return false;
    if (bit_length > bits_left())
        return false;
    const HuffmanTree& tree = huffman_tree();
    value.clear();
    value.reserve(max_length < bit_length ? max_length : bit_length);
    int node = tree.root;
    for (uint16_t index = 0; index < bit_length; ++index) {
        bool bit = false;
        if (!read_bit(bit))
            return false;
        node = bit ? tree.nodes[node].right : tree.nodes[node].left;
        if (node < 0)
            return false;
        if (tree.nodes[node].left < 0 && tree.nodes[node].right < 0) {
            if (value.size() < max_length)
                value.push_back(static_cast<char>(tree.nodes[node].value));
            node = tree.root;
        }
    }
    return true;
}

bool BitReader::read_body_bits(uint32_t count, std::vector<uint8_t>& value) {
    value.assign((count + 7) / 8, 0);
    for (uint32_t index = 0; index < count; ++index) {
        bool bit = false;
        if (!read_bit(bit))
            return false;
        if (bit)
            value[index / 8] = static_cast<uint8_t>(value[index / 8] | (1u << (7 - (index & 7))));
    }
    return true;
}

bool BitReader::read_compressed_u16(uint16_t& value) {
    uint8_t bytes[2] = {0, 0};
    for (int current = 1; current > 0; --current) {
        bool compressed = false;
        if (!read_bit(compressed))
            return false;
        if (!compressed) {
            std::vector<uint8_t> raw;
            if (!read_bytes(static_cast<std::size_t>(current + 1), raw))
                return false;
            value = static_cast<uint16_t>(raw[0] | (raw[1] << 8));
            return true;
        }
    }
    bool small = false;
    if (!read_bit(small))
        return false;
    if (small) {
        uint32_t nibble = 0;
        if (!read_bits(4, nibble))
            return false;
        bytes[0] = static_cast<uint8_t>(nibble);
    } else if (!read_u8(bytes[0])) {
        return false;
    }
    value = static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
    return true;
}

bool BitReader::read_compressed_u32(uint32_t& value) {
    for (int current = 3; current > 0; --current) {
        bool compressed = false;
        if (!read_bit(compressed))
            return false;
        if (!compressed) {
            std::vector<uint8_t> raw;
            if (!read_bytes(static_cast<std::size_t>(current + 1), raw))
                return false;
            value = 0;
            for (int index = current; index >= 0; --index)
                value |= static_cast<uint32_t>(raw[index]) << (8 * index);
            return true;
        }
    }
    bool small = false;
    if (!read_bit(small))
        return false;
    uint32_t low = 0;
    if (small) {
        if (!read_bits(4, low))
            return false;
    } else {
        uint8_t byte = 0;
        if (!read_u8(byte))
            return false;
        low = byte;
    }
    value = low;
    return true;
}

std::size_t BitReader::bits_left() const {
    return size_ * 8 - bit_position_;
}

bool parse_datagram(const uint8_t* data, std::size_t size, Datagram& out) {
    out = Datagram();
    BitReader reader(data, size);
    bool has_acks = false;
    if (!reader.read_bit(has_acks))
        return false;
    if (has_acks) {
        uint16_t count = 0;
        if (!reader.read_compressed_u16(count))
            return false;
        if (count > 4096)
            return false;
        for (uint16_t index = 0; index < count; ++index) {
            bool same = false;
            uint16_t low = 0;
            if (!reader.read_bit(same) || !reader.read_u16(low))
                return false;
            uint16_t high = low;
            if (!same && !reader.read_u16(high))
                return false;
            if (high < low)
                return false;
            for (uint32_t number = low; number <= high; ++number)
                out.acks.push_back(static_cast<uint16_t>(number));
        }
    }
    while (reader.bits_left() >= 16) {
        ReliablePacket packet;
        uint32_t reliability = 0;
        if (!reader.read_u16(packet.message) || !reader.read_bits(4, reliability))
            return false;
        packet.reliability = static_cast<uint8_t>(reliability);
        if (packet.reliability == kReliableSequenced || packet.reliability == kReliableOrdered ||
            packet.reliability == kUnreliableSequenced) {
            uint32_t channel = 0;
            if (!reader.read_bits(5, channel) || !reader.read_u16(packet.ordering))
                return false;
            packet.channel = static_cast<uint8_t>(channel);
        }
        bool split = false;
        if (!reader.read_bit(split))
            return false;
        if (split) {
            uint16_t split_index = 0;
            uint16_t split_count = 0;
            uint16_t split_id = 0;
            if (!reader.read_u16(split_index) || !reader.read_compressed_u16(split_count) ||
                !reader.read_compressed_u16(split_id))
                return false;
        }
        uint16_t bit_length = 0;
        if (!reader.read_compressed_u16(bit_length))
            return false;
        while ((reader.position() & 7) != 0) {
            bool padding = false;
            if (!reader.read_bit(padding))
                return false;
        }
        if (!reader.read_bytes(static_cast<std::size_t>((bit_length + 7) / 8), packet.payload))
            return false;
        packet.bit_length = bit_length;
        out.packets.push_back(std::move(packet));
    }
    return true;
}

bool parse_datagram(const std::vector<uint8_t>& data, Datagram& out) {
    return parse_datagram(data.data(), data.size(), out);
}

std::vector<uint8_t> build_reliable(const std::vector<uint8_t>& payload, uint16_t message,
                                    bool ordered, uint8_t channel, uint16_t ordering) {
    BitWriter writer;
    writer.write_bit(false);
    writer.write_u16(message);
    writer.write_bits(ordered ? kReliableOrdered : kReliable, 4);
    if (ordered) {
        writer.write_bits(channel, 5);
        writer.write_u16(ordering);
    }
    writer.write_bit(false);
    writer.compressed_u16(static_cast<uint16_t>(payload.size() * 8));
    writer.align();
    writer.write_bytes(payload);
    writer.align();
    return writer.data();
}

std::vector<uint8_t> build_unreliable_sequenced(const std::vector<uint8_t>& payload,
                                                uint16_t message, uint8_t channel,
                                                uint16_t ordering) {
    BitWriter writer;
    writer.write_bit(false);
    writer.write_u16(message);
    writer.write_bits(kUnreliableSequenced, 4);
    writer.write_bits(channel, 5);
    writer.write_u16(ordering);
    writer.write_bit(false);
    writer.compressed_u16(static_cast<uint16_t>(payload.size() * 8));
    writer.align();
    writer.write_bytes(payload);
    writer.align();
    return writer.data();
}

std::vector<uint8_t> build_ack(const std::vector<uint16_t>& numbers) {
    if (numbers.empty())
        return {};
    std::vector<std::pair<uint16_t, uint16_t>> runs;
    for (uint16_t number : numbers) {
        if (!runs.empty() && number == runs.back().second + 1)
            runs.back().second = number;
        else
            runs.emplace_back(number, number);
    }
    BitWriter writer;
    writer.write_bit(true);
    writer.compressed_u16(static_cast<uint16_t>(runs.size()));
    for (const auto& run : runs) {
        writer.write_bit(run.first == run.second);
        writer.write_u16(run.first);
        if (run.first != run.second)
            writer.write_u16(run.second);
    }
    writer.align();
    return writer.data();
}

}  // namespace samp
