import hashlib
import os
import re
import socket
import struct
import sys
import time
import urllib.request
from pathlib import Path

AUTH_URL = os.environ.get(
    "SAMPRakNet_URL",
    "https://raw.githubusercontent.com/openmultiplayer/RakNet/master/SAMPRakNet.cpp",
)


def load_samp_raknet():
    src = os.environ.get("SAMPRakNet")
    paths = [
        Path(src) if src else None,
        Path("/tmp/openmp-src/lib/RakNet/SAMPRakNet.cpp"),
        Path("/tmp/opencode/openmp-src/lib/RakNet/SAMPRakNet.cpp"),
    ]
    text = None
    for path in paths:
        if path and path.exists():
            text = path.read_text()
            break
    if text is None:
        with urllib.request.urlopen(AUTH_URL, timeout=30) as response:
            text = response.read().decode()
    return text


def load_auth():
    text = load_samp_raknet()
    pairs = re.findall(r'\{\s*"([0-9A-F]+)"\s*,\s*"([0-9A-F]+)"\s*\}', text)
    if len(pairs) != 256:
        raise SystemExit("expected 256 auth pairs, got %d" % len(pairs))
    return dict(pairs)


def load_encryption_table():
    text = load_samp_raknet()
    match = re.search(r"key\[256\]\s*=\s*\{(.*?)\};", text, re.S)
    if not match:
        raise SystemExit("expected 256-byte SAMPRakNet key table")
    key = [int(value, 16) for value in re.findall(r"0x([0-9A-Fa-f]{2})", match.group(1))]
    if len(key) != 256 or len(set(key)) != 256:
        raise SystemExit("invalid SAMPRakNet key table")
    encryption = [0] * 256
    for encrypted, plain in enumerate(key):
        encryption[plain] = encrypted
    return bytes(encryption)


AUTH = load_auth()
SAMP_ENCRYPTION = load_encryption_table()

AUTH_TRANSFORM = bytes.fromhex(
    "89504e470d0a1a0a0000000d4948445200000100000000800806000000e4b5b70a"
    "000000097048597300000b1300000b1301009a9c180000000467414d410000b1"
    "8e7cfb5193000000206348524d00007a25000080830000f9ff000080e9000075"
    "300000"
)
AUTH_SALT = bytes.fromhex("ff2534394d00909090905657508b4424148d0c80")
AUTH_XOR = (0x2F, 0x45, 0x6F, 0xDB)


def compute_auth_response(challenge):
    digest = hashlib.sha1(challenge.encode()).digest()
    output = []
    for index in range(20):
        value = digest[(index & ~3) + 3 - (index & 3)]
        for entry in AUTH_TRANSFORM:
            value ^= entry ^ AUTH_XOR[index // 5]
        value ^= AUTH_SALT[index]
        output.append("%02X" % value)
    return "".join(output)


def encrypt_datagram(data, port):
    checksum = 0
    for byte in data:
        checksum ^= byte & 0xAA
    mask = (port ^ 0xCC) & 0xFF
    output = bytearray(len(data) + 1)
    output[0] = checksum
    for index, byte in enumerate(data):
        value = SAMP_ENCRYPTION[byte]
        if index & 1:
            value ^= mask
        output[index + 1] = value
    return bytes(output)


class BitWriter:
    def __init__(self):
        self.bits = []

    def bit(self, value):
        self.bits.append(1 if value else 0)

    def bitsv(self, value, count):
        for shift in range(count - 1, -1, -1):
            self.bit((value >> shift) & 1)

    def u8(self, value):
        self.bitsv(value & 0xFF, 8)

    def u16(self, value):
        self.u8(value & 0xFF)
        self.u8((value >> 8) & 0xFF)

    def u32(self, value):
        self.u16(value & 0xFFFF)
        self.u16((value >> 16) & 0xFFFF)

    def bytes(self, data):
        for byte in data:
            self.u8(byte)

    def compressed_u16(self, value):
        low = value & 0xFF
        high = (value >> 8) & 0xFF
        if high == 0:
            self.bit(1)
        else:
            self.bit(0)
            self.bytes(bytes([low, high]))
            return
        if (low & 0xF0) == 0:
            self.bit(1)
            self.bitsv(low & 0x0F, 4)
        else:
            self.bit(0)
            self.u8(low)

    def compressed_u32(self, value):
        raw = struct.pack("<I", value)
        for index in (3, 2, 1):
            if raw[index]:
                self.bit(0)
                self.bytes(raw[: index + 1])
                return
            self.bit(1)
        if (raw[0] & 0xF0) == 0:
            self.bit(1)
            self.bitsv(raw[0] & 0x0F, 4)
        else:
            self.bit(0)
            self.u8(raw[0])

    def align(self):
        while len(self.bits) % 8:
            self.bit(0)

    def data(self):
        self.align()
        out = bytearray(len(self.bits) // 8)
        for index, bit in enumerate(self.bits):
            if bit:
                out[index // 8] |= 0x80 >> (index % 8)
        return bytes(out)


class BitReader:
    def __init__(self, data):
        self.data = data
        self.pos = 0

    def bit(self):
        if self.pos >= len(self.data) * 8:
            raise EOFError
        value = (self.data[self.pos // 8] >> (7 - (self.pos % 8))) & 1
        self.pos += 1
        return value

    def bitsv(self, count):
        value = 0
        for _ in range(count):
            value = (value << 1) | self.bit()
        return value

    def u8(self):
        return self.bitsv(8)

    def u16(self):
        return self.u8() | (self.u8() << 8)

    def u32(self):
        return self.u16() | (self.u16() << 16)

    def bytes(self, count):
        return bytes(self.u8() for _ in range(count))


def compressed_u16(reader):
    value = bytearray(2)
    current = 1
    while current > 0:
        if not reader.bit():
            raw = reader.bytes(current + 1)
            return raw[0] | (raw[1] << 8)
        current -= 1
    if reader.bit():
        value[0] = reader.bitsv(4)
    else:
        value[0] = reader.u8()
    return value[0] | (value[1] << 8)


def compressed_u32(reader):
    for current in (3, 2, 1):
        if not reader.bit():
            return int.from_bytes(reader.bytes(current + 1), "little")
    if reader.bit():
        return reader.bitsv(4)
    return reader.u8()


def build_reliable(payload, message_number, ordered=False, channel=0, ordering=0):
    writer = BitWriter()
    writer.bit(0)
    writer.u16(message_number)
    writer.bitsv(9 if ordered else 8, 4)
    if ordered:
        writer.bitsv(channel, 5)
        writer.u16(ordering)
    writer.bit(0)
    writer.compressed_u16(len(payload) * 8)
    writer.align()
    writer.bytes(payload)
    return writer.data()


def build_ack(numbers):
    if not numbers:
        return None
    writer = BitWriter()
    writer.bit(1)
    runs = []
    for number in numbers:
        if runs and number == runs[-1][1] + 1:
            runs[-1][1] = number
        else:
            runs.append([number, number])
    writer.compressed_u16(len(runs))
    for low, high in runs:
        writer.bit(low == high)
        writer.u16(low)
        if low != high:
            writer.u16(high)
    return writer.data()


def parse_datagram(data, ack_out):
    reader = BitReader(data)
    acks = []
    if reader.bit():
        count = compressed_u16(reader)
        for _ in range(count):
            same = reader.bit()
            low = reader.u16()
            high = low
            if not same:
                high = reader.u16()
            acks.extend(range(low, high + 1))
    packets = []
    while reader.pos + 16 <= len(data) * 8:
        try:
            message = reader.u16()
            reliability = reader.bitsv(4)
            if reliability in (7, 9, 10):
                channel = reader.bitsv(5)
                ordering = reader.u16()
            else:
                channel = 0
                ordering = 0
            split = reader.bit()
            if split:
                reader.u16()
                compressed_u16(reader)
                compressed_u16(reader)
            bit_length = compressed_u16(reader)
            if reader.pos % 8:
                reader.pos += 8 - (reader.pos % 8)
            payload = reader.bytes((bit_length + 7) // 8)
            packets.append((message, reliability, channel, ordering, payload, bit_length))
            if reliability in (8, 9, 10):
                ack_out.add(message)
        except EOFError:
            break
    return acks, packets


def raw_open(host, port):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(2)
    for packet in (bytes([24, 0, 0]), bytes([24, 0x69, 0x69])):
        encoded = encrypt_datagram(packet, port)
        sock.sendto(encoded, (host, port))
        try:
            data, _ = sock.recvfrom(4096)
            print(packet.hex(), encoded.hex(), data.hex())
        except socket.timeout:
            print(packet.hex(), encoded.hex(), "timed out")
    return 0


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--raw-open":
        return raw_open(
            sys.argv[2] if len(sys.argv) > 2 else "127.0.0.1",
            int(sys.argv[3]) if len(sys.argv) > 3 else 7777,
        )
    host = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"
    port = int(sys.argv[2]) if len(sys.argv) > 2 else 7777
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.connect((host, port))
    sock.settimeout(0.5)
    server_ip = socket.inet_aton(host)
    message_number = 0
    pending_acks = set()
    open_reply = False
    request_sent = False
    auth_sent = False
    accepted = False
    incoming_sent = False
    join_sent = False
    seen_rpc = False
    join_time = None
    deadline = time.time() + 30

    def send(data):
        sock.send(encrypt_datagram(data, port))

    def send_reliable(payload):
        nonlocal message_number
        send(build_reliable(payload, message_number))
        message_number += 1

    send(bytes([24, 0, 0]))
    while time.time() < deadline:
        try:
            data, _ = sock.recvfrom(4096)
        except socket.timeout:
            if join_sent and join_time and time.time() - join_time > 5:
                break
            continue
        print("raw", len(data), data[:64].hex())
        if len(data) == 2 and data[0] == 25:
            print("open_reply")
            open_reply = True
            if not request_sent:
                send_reliable(bytes([11]))
                request_sent = True
            continue
        if len(data) == 3 and data[0] == 26:
            cookie = data[1] | (data[2] << 8)
            xored = cookie ^ 0x6969
            print("cookie", hex(cookie), "retry", hex(xored))
            send(bytes([24, xored & 0xFF, (xored >> 8) & 0xFF]))
            continue
        acks, packets = parse_datagram(data, pending_acks)
        if acks:
            print("server_acks", acks)
        for message, reliability, channel, ordering, payload, bit_length in packets:
            print(
                "packet",
                message,
                reliability,
                channel,
                ordering,
                bit_length,
                payload[:80].hex(),
            )
            if payload and payload[0] == 12 and not auth_sent:
                length = payload[1]
                challenge = payload[2 : 2 + length].split(b"\0")[0].decode()
                response = AUTH.get(challenge)
                if response is None:
                    response = compute_auth_response(challenge)
                    print("computed_auth_challenge", challenge)
                else:
                    print("auth_challenge", challenge)
                send_reliable(bytes([12, len(response)]) + response.encode())
                auth_sent = True
            elif payload and payload[0] == 34 and not accepted:
                address = struct.unpack_from("<I", payload, 1)[0]
                server_port = struct.unpack_from("<H", payload, 5)[0]
                index = struct.unpack_from("<H", payload, 7)[0]
                token = struct.unpack_from("<I", payload, 9)[0]
                print("accepted", address, server_port, index, hex(token))
                if not incoming_sent:
                    send_reliable(
                        bytes([30]) + server_ip + struct.pack("<H", port)
                    )
                    incoming_sent = True
                if not join_sent:
                    key = format((int("A" * 40, 16) // 1001) * 1001, "X")
                    name = b"AndroidTest"
                    version = b"0.3.7-R2"
                    rpc = bytearray()
                    rpc += struct.pack("<I", 4057)
                    rpc += bytes([1, len(name)]) + name
                    rpc += struct.pack("<I", token ^ 4057)
                    rpc += bytes([len(key)]) + key.encode()
                    rpc += bytes([len(version)]) + version
                    writer = BitWriter()
                    writer.u8(20)
                    writer.u8(25)
                    writer.compressed_u32(len(rpc) * 8)
                    writer.bytes(rpc)
                    send_reliable(writer.data())
                    accepted = True
                    join_sent = True
                    join_time = time.time()
            elif payload and payload[0] == 20:
                reader = BitReader(payload)
                reader.u8()
                rpc_id = reader.u8()
                body_bits = compressed_u32(reader)
                seen_rpc = True
                body = bytearray((body_bits + 7) // 8)
                try:
                    for index in range(body_bits):
                        if reader.bit():
                            body[index // 8] |= 1 << (7 - (index % 8))
                except EOFError:
                    pass
                print("rpc", rpc_id, body_bits, bytes(body[:80]).hex())
                if rpc_id in (128, 139):
                    print("JOIN_OK", rpc_id)
                    return 0
        if pending_acks:
            send(build_ack(sorted(pending_acks)))
            pending_acks.clear()
    print("no_join", "open_reply", open_reply, "join_sent", join_sent, "rpc", seen_rpc)
    return 1


if __name__ == "__main__":
    sys.exit(main())
