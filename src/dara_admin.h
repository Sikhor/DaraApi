#pragma once

#include "quest_x_admin.h"
#include <atomic>
#include <string_view>
#include <string>

namespace sql { class Statement; class SQLException; }

namespace dara_admin {
inline constexpr auto inventory_path = "/api/DaraAdmin/GetInventoryClass";
std::string inventory(sql::Statement& statement, const std::atomic_bool& cancelled);

inline constexpr auto acquisition_path = "/api/DaraAdmin/GetItemAcquisition";
inline constexpr auto update_path = "/api/DaraAdmin/UpdateItemAcquisition";
inline constexpr auto reset_path = "/api/DaraAdmin/ResetItemAcquisition";

struct AcquisitionChange {
    std::string expectedType, target, actor, reason;
    bool expectedLocked, reset;
};
struct Acquisition {
    std::string item;
    std::optional<AcquisitionChange> change;
};
using Parsed = std::variant<Acquisition, quest_x::Response>;
Parsed parseGet(std::string_view target);
Parsed parseChange(const std::string& body, const std::string& actor, bool reset);
quest_x::Response acquisition(sql::Statement&, const Acquisition&);
quest_x::Response acquisitionError(const sql::SQLException&);
}
