import re
import sys
from pathlib import Path

DEFAULT_SOURCE = Path("/tmp/openmp-src/lib/RakNet/SAMPRakNet.cpp")
OUTPUT = Path(__file__).resolve().parent.parent / "port/network/samp_tables.cpp"


def main():
    source = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_SOURCE
    text = source.read_text()

    key_match = re.search(r"key\[256\]\s*=\s*\{(.*?)\};", text, re.S)
    if not key_match:
        raise SystemExit("key[256] not found in " + str(source))
    key = [int(value, 16) for value in re.findall(r"0x([0-9A-Fa-f]{2})", key_match.group(1))]
    if len(key) != 256 or len(set(key)) != 256:
        raise SystemExit("invalid key table")

    pairs = re.findall(r'\{\s*"([0-9A-F]+)"\s*,\s*"([0-9A-F]+)"\s*\}', text)
    if len(pairs) != 256:
        raise SystemExit("expected 256 auth pairs, got %d" % len(pairs))

    lines = []
    for challenge, response in pairs:
        lines.append('    "%s %s\\n"' % (challenge, response))

    output = """// AuthTable and key data from open.mp's SAMPRakNet.cpp (MPL-2.0).
#include "samp_tables.h"

#include "samp_auth.h"

#include <string>
#include <unordered_map>

namespace samp {
namespace {

std::unordered_map<std::string, std::string> make_auth_table() {
    std::unordered_map<std::string, std::string> table;
    const char* cursor = kSampAuthData;
    while (*cursor) {
        const char* end = cursor;
        while (*end && *end != '\\n')
            ++end;
        std::string line(cursor, end);
        const std::string::size_type split = line.find(' ');
        if (split != std::string::npos)
            table.emplace(line.substr(0, split), line.substr(split + 1));
        cursor = *end ? end + 1 : end;
    }
    return table;
}

}  // namespace

const char* const kSampKeyHex =
%s;

const char* const kSampAuthData =
%s;

std::string auth_response(const std::string& challenge) {
    static const std::unordered_map<std::string, std::string> table = make_auth_table();
    const auto it = table.find(challenge);
    if (it != table.end())
        return it->second;
    return compute_auth_response(challenge);
}

}  // namespace samp
""" % (
        '"' + "".join("%02X" % value for value in key) + '"',
        "\n".join(lines),
    )
    OUTPUT.write_text(output)
    print("wrote", OUTPUT, len(pairs), "auth pairs")


if __name__ == "__main__":
    main()
