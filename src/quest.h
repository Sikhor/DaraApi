#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sql {
class Statement;
}

namespace quest {
std::optional<std::string> parse_character_name(std::string_view body);
std::string get_open(sql::Statement& statement, const std::string& character_name);
}
