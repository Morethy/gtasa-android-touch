#pragma once

#include <string>

namespace samp {

extern const char* const kSampKeyHex;
extern const char* const kSampAuthData;

std::string auth_response(const std::string& challenge);

}  // namespace samp
