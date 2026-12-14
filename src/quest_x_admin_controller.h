#pragma once
#include "quest_x_admin.h"
#include <string_view>

namespace quest_x {
using Route = std::variant<std::monostate, Query, Response>;
Route route(std::string_view target, bool get);
}
