#pragma once

#include "quest_x_admin.h"
#include <cstdint>
#include <string>
#include <stdexcept>

namespace sql { class Statement; class SQLException; }

namespace mob {
class CatalogError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Result {
    quest_x::Response response{};
    std::size_t count = 0;
    std::uint64_t batch = 0;
};

void synchronize(sql::Statement&, const std::string& body, unsigned maxRows, Result&);
quest_x::Response databaseError(const sql::SQLException&);
}
