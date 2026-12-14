#include "quest_x_admin_controller.h"
#include "quest_x_json.h"
#include <boost/locale/utf.hpp>
#include <charconv>
#include <map>

namespace quest_x {
namespace {
using Params = std::map<std::string, std::string>;

bool decode(std::string_view raw, std::string& value)
{
    while (!raw.empty()) {
        char c = raw.front();
        raw.remove_prefix(1);
        if (c == '%') {
            if (raw.size() < 2) return false;
            unsigned byte;
            auto end = raw.data() + 2;
            if (std::from_chars(raw.data(), end, byte, 16).ptr != end) return false;
            c = static_cast<char>(byte);
            raw.remove_prefix(2);
        } else if (c == '+') {
            c = ' ';
        }
        if (c == '\0') return false;
        value += c;
    }
    return true;
}

bool validText(const std::string& value, unsigned limit)
{
    namespace utf = boost::locale::utf;
    auto it = value.begin();
    while (it != value.end()) {
        auto cp = utf::utf_traits<char>::decode(it, value.end());
        if (cp == utf::illegal || cp == utf::incomplete || limit-- == 0) return false;
    }
    return true;
}

bool parse(std::string_view query, Params& params)
{
    while (!query.empty()) {
        auto part = query.substr(0, query.find('&'));
        auto pos = part.find('=');
        std::string name, value;
        if (pos == part.npos || !decode(part.substr(0, pos), name) ||
            !decode(part.substr(pos + 1), value) ||
            !validText(value, name == "category" ? 64 : 255) ||
            !params.emplace(name, value).second) return false;
        if (part.size() == query.size()) break;
        query.remove_prefix(part.size() + 1);
    }
    return true;
}

bool positive(const std::string& text, int& number)
{
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end && number > 0;
}
} // namespace

Route route(std::string_view target, bool get)
{
    auto path = target.substr(0, target.find('?'));
    if (path != "/api/QuestXAdmin/GetQuest" && path != "/api/QuestXAdmin/GetQuests" &&
        path != "/api/QuestXAdmin/GetReferenceData") return std::monostate{};
    if (!get) return error(405, "METHOD_NOT_ALLOWED", "Use GET for this endpoint.");

    Params params;
    auto invalid = [] { return error(400, "INVALID_QUERY_PARAMETERS", "Invalid query parameters."); };
    if (path.size() < target.size() && !parse(target.substr(path.size() + 1), params)) return invalid();
    if (path == "/api/QuestXAdmin/GetReferenceData") {
        if (!params.empty()) return invalid();
        return Query{GetReferenceData{}};
    }
    if (path == "/api/QuestXAdmin/GetQuest") {
        auto id = params.find("questId");
        if (id == params.end() || id->second.find_first_not_of(" \t\r\n") == std::string::npos)
            return error(400, "QUEST_ID_REQUIRED", "A quest ID is required.");
        if (params.size() != 1) return invalid();
        return Query{GetQuest{id->second}};
    }

    QuestXAdminListRequest list;
    for (const auto& [key, value] : params) {
        if (key == "search") list.search = value;
        else if (key == "zoneId") list.zoneId = value;
        else if (key == "questGiver") list.questGiver = value;
        else if (key == "category") list.category = value;
        else if (key == "enabled" && (value == "true" || value == "false")) list.enabled = value == "true";
        else if (key == "page" || key == "pageSize") {
            if (!positive(value, key == "page" ? list.page : list.pageSize) || list.pageSize > 200)
                return error(400, "INVALID_LIST_PARAMETERS", "Use page >= 1 and pageSize from 1 to 200.");
        } else return invalid();
    }
    return Query{list};
}
} // namespace quest_x
