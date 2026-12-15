#pragma once

#include <functional>
#include <optional>
#include <string>

namespace auth {
struct Identity {
    std::string character;
    bool quest_admin = false;
};

using Verifier = std::function<std::optional<Identity>(const std::string&)>;
Verifier make_verifier(const std::string& secret);
}
