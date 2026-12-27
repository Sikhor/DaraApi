#pragma once

#include <functional>
#include <optional>
#include <string>

namespace auth {
struct Identity {
    std::string character;
    bool quest_admin = false;
    bool dara_admin = false;
};

struct Verification {
    std::optional<Identity> identity;
    const char* rejection; // Fixed diagnostic code only. Never include request data.
};
using Verifier = std::function<Verification(const std::string&)>;
enum class Policy { quest_open, quest_admin, dara_admin };
Verifier make_verifier(const std::string& secret, Policy policy);

using ServerVerifier = std::function<std::optional<std::string>(const std::string&)>;
ServerVerifier make_server_verifier(const std::string& secret);
}
