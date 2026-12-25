#include "quest_x_admin_controller.h"
#include <json-c/json.h>
#include <memory>
#include <cstring>
#include "quest_x_json.h"
#include <boost/locale/utf.hpp>
#include <boost/spirit/home/support/char_encoding/unicode/query.hpp>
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
    if (path == statusPath) {
        if (!get) return error(405, "METHOD_NOT_ALLOWED", "Use GET for this endpoint.");
        if (target != path) return error(400, "INVALID_QUERY_PARAMETERS", "No parameters expected.");
        return LootOperation::status;
    }
    const bool loot = path == "/api/QuestXAdmin/GetMobLootOverview";
    const bool tree = path == "/api/QuestXAdmin/GetQuestTree";
    const bool version = path == "/api/QuestXAdmin/GetVersion";
    const bool history = path == "/api/QuestXAdmin/GetVersions";
    if (!loot && !tree && !version && !history && path != "/api/QuestXAdmin/GetQuest" &&
        path != "/api/QuestXAdmin/GetQuests" && path != "/api/QuestXAdmin/GetReferenceData") return std::monostate{};
    if (!get) return error(405, "METHOD_NOT_ALLOWED", "Use GET for this endpoint.");

    Params params;
    auto invalid = [] { return error(400, "INVALID_QUERY_PARAMETERS", "Invalid query parameters."); };
    if (path.size() < target.size() && !parse(target.substr(path.size() + 1), params)) return invalid();
    if (loot) {
        auto id = params.find("mobId");
        if (id == params.end() || params.size() != 1) return invalid();
        const auto& text = id->second;
        // parse() already validated UTF-8 and the 255-character limit.
        for (auto it = text.begin(); it != text.end();) {
            auto cp = boost::locale::utf::utf_traits<char>::decode(it, text.end());
            if (!boost::spirit::ucd::is_white_space(cp)) return Query{GetMobLootOverview{text}};
        }
        return invalid();
    }
    if (tree) {
        if (!params.empty()) return invalid();
        return Query{GetQuestTree{}};
    }
    if (path == "/api/QuestXAdmin/GetReferenceData") {
        if (!params.empty()) return invalid();
        return Query{GetReferenceData{}};
    }
    if (version || history || path == "/api/QuestXAdmin/GetQuest") {
        auto id = params.find("questId");
        if (id == params.end() || id->second.find_first_not_of(" \t\r\n") == std::string::npos)
            return error(400, "QUEST_ID_REQUIRED", "A quest ID is required.");
        if (version) {
            auto number = params.find("version");
            int requested;
            if (number == params.end() || !positive(number->second, requested))
                return error(400, "INVALID_QUEST_VERSION", "Provide a positive 32-bit version number.");
            if (params.size() != 2) return invalid();
            return Query{GetVersion{id->second, requested}};
        }
        if (params.size() != 1) return invalid();
        if (history) return Query{GetVersions{id->second}};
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

bool writePath(std::string_view path)
{
    return path == resetPreviewPath || path == resetPath || path == previewPath || path == migrationPath || path == refreshPath ||
           path == "/api/QuestXAdmin/SaveQuest" || path == "/api/QuestXAdmin/ValidateQuest" ||
           path == "/api/QuestXAdmin/SetEnabled";
}

namespace {
// json-c keeps only the last occurrence of a key. Reject ambiguous publications
// before removing audit fields or applying the default progress policy.
size_t memberCount(std::string_view json)
{
    bool quoted = false;
    size_t count = 0;
    for (size_t i = 0; i < json.size(); ++i) {
        if (quoted && json[i] == '\\') ++i;
        else if (json[i] == '"') quoted = !quoted;
        else if (!quoted && json[i] == ':') ++count;
    }
    return count;
}

bool textField(json_object* value, unsigned limit)
{
    return json_object_is_type(value, json_type_string) &&
           std::strlen(json_object_get_string(value)) == size_t(json_object_get_string_len(value)) &&
           validText(json_object_get_string(value), limit);
}

bool requestUuid(std::string_view id)
{
    if (id.size() != 36 || id == "00000000-0000-0000-0000-000000000000") return false;
    for (size_t i = 0; i < id.size(); ++i) {
        const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? id[i] != '-' : std::string_view("0123456789abcdef").find(id[i]) == id.npos)
            return false;
    }
    return true;
}

// After syntax validation, reject strings json-c can change silently:
// truncated NUL keys, unpaired UTF-16 surrogates and unescaped controls.
bool validResetStrings(std::string_view body)
{
    bool quoted = false, highSurrogate = false;
    for (size_t i = 0; i < body.size(); ++i) {
        if (highSurrogate && body.substr(i, 2) != "\\u") return false;
        if (body[i] == '"') quoted = !quoted;
        if (quoted && static_cast<unsigned char>(body[i]) < 0x20) return false;
        if (body[i] != '\\') continue;
        if (++i == body.size()) return false;
        if (body[i] != 'u') continue;
        unsigned cp;
        const auto digits = body.substr(i + 1, 4);
        if (digits.size() != 4 || std::from_chars(digits.begin(), digits.end(), cp, 16).ptr != digits.end() ||
            cp == 0 || highSurrogate != (cp >= 0xdc00 && cp <= 0xdfff)) return false;
        highSurrogate = cp >= 0xd800 && cp <= 0xdbff;
        i += 4;
    }
    return !highSurrogate;
}

Route parseReset(json_object* root, bool execute, const std::string& moderator)
{
    if (moderator.empty() || moderator.find('\0') != std::string::npos)
        return error(403, "MODERATOR_REQUIRED", "Moderator identity required.");
    auto invalid = [] { return error(400, "INVALID_REQUEST", "Invalid quest reset request."); };
    if (json_object_object_length(root) != (execute ? 5 : 2)) return invalid();
    auto field = [&](const char* name) { return json_object_object_get(root, name); };
    if (!textField(field("questId"), 255) || !textField(field("scope"), 255)) return invalid();
    QuestReset request{json_object_get_string(field("questId")), json_object_get_string(field("scope")),
                       moderator, std::nullopt};
    const auto& id = request.questId;
    if (id.empty()) return invalid();
    auto it = id.begin();
    while (it != id.end()) {
        const bool first = it == id.begin();
        auto cp = boost::locale::utf::utf_traits<char>::decode(it, id.end());
        if ((first || it == id.end()) && boost::spirit::ucd::is_white_space(cp)) return invalid();
    }
    if (request.scope != "Self" && request.scope != "AllCompleted")
        return error(400, "RESET_SCOPE_INVALID", "Use Self or AllCompleted.");
    if (execute) {
        if (!textField(field("requestId"), 36) || !requestUuid(json_object_get_string(field("requestId"))))
            return invalid();
        if (!textField(field("impactToken"), 64) || !resetTokenValid(json_object_get_string(field("impactToken"))))
            return error(400, "IMPACT_TOKEN_INVALID", "Invalid quest impact token.");
        if (!textField(field("confirmation"), 255) ||
            json_object_get_string(field("confirmation")) != (request.scope == "Self" ? std::string{} : id))
            return error(400, "RESET_CONFIRMATION_INVALID", "Invalid reset confirmation.");
        request.options = ResetOptions{json_object_get_string(field("impactToken")),
                                       json_object_get_string(field("requestId")),
                                       json_object_get_string(field("confirmation"))};
    }
    return Query{std::move(request)};
}

void factionWarnings(json_object* array, const char* path, std::vector<std::string>& warnings)
{
    if (!json_object_is_type(array, json_type_array)) return;
    for (size_t i = 0; i < json_object_array_length(array); ++i) {
        auto* entry = json_object_array_get_idx(array, i);
        if (json_object_object_get(entry, "factionId"))
            warnings.push_back(std::string(path) + "[" + std::to_string(i) + "]");
    }
}
} // namespace

Route parseWrite(std::string_view path, const std::string& body, const std::string& moderator)
{
    std::unique_ptr<json_tokener, decltype(&json_tokener_free)> parser(json_tokener_new(), json_tokener_free);
    if (!parser) throw std::bad_alloc();
    json_tokener_set_flags(parser.get(), JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    std::unique_ptr<json_object, decltype(&json_object_put)> root(
        json_tokener_parse_ex(parser.get(), body.data(), body.size()), json_object_put);
    if (json_tokener_get_error(parser.get()) != json_tokener_success ||
        json_tokener_get_parse_end(parser.get()) != body.size() ||
        !json_object_is_type(root.get(), json_type_object))
        return error(400, "INVALID_REQUEST", "Expected a JSON object.");

    const bool reset = path == resetPreviewPath || path == resetPath;
    if ((reset || path == previewPath || path == migrationPath) &&
        memberCount(body) != memberCount(json_object_to_json_string_ext(root.get(), JSON_C_TO_STRING_PLAIN)))
        return error(400, "INVALID_REQUEST", "Duplicate JSON fields are not allowed.");

    if (reset) {
        if (!validResetStrings(body))
            return error(400, "INVALID_REQUEST", "Invalid quest reset request.");
        return parseReset(root.get(), path == resetPath, moderator);
    }
    if (path == refreshPath) {
        if (json_object_object_length(root.get()) != 0)
            return error(400, "INVALID_REQUEST", "Expected an empty JSON object.");
        return LootOperation::refresh;
    }
    if (path == "/api/QuestXAdmin/SetEnabled") {
        auto* id = json_object_object_get(root.get(), "questId");
        auto* flag = json_object_object_get(root.get(), "isEnabled");
        if (!textField(id, 255) || !*json_object_get_string(id) ||
            !json_object_is_type(flag, json_type_boolean))
            return error(400, "INVALID_REQUEST", "Provide a questId and a boolean isEnabled.");
        return Query{SetEnabled{json_object_get_string(id), json_object_get_boolean(flag) != 0}};
    }

    auto* quest = json_object_object_get(root.get(), "quest");
    if (!json_object_is_type(quest, json_type_object))
        return error(400, "INVALID_REQUEST", "Provide a quest object.");
    for (auto key : {"questVersion", "createdBy", "modifiedBy", "modifiedAt", "publishedBy",
                     "publishedAt", "changeComment", "moderator"})
        json_object_object_del(quest, key);

    QuestPayload payload;
    payload.json = json_object_to_json_string_ext(quest, JSON_C_TO_STRING_PLAIN);
    auto* id = json_object_object_get(quest, "questId");
    if (textField(id, 255)) payload.questId = json_object_get_string(id);
    if (path == "/api/QuestXAdmin/ValidateQuest") {
        factionWarnings(json_object_object_get(quest, "requirements"), "requirements", payload.factionWarnings);
        auto* rewards = json_object_object_get(quest, "rewards");
        factionWarnings(json_object_object_get(rewards, "factionRewards"), "rewards.factionRewards",
                        payload.factionWarnings);
        return Query{ValidateQuest{std::move(payload)}};
    }
    auto* version = json_object_object_get(root.get(), "expectedVersion");
    if (!json_object_is_type(version, json_type_int) || json_object_get_int64(version) < 0 ||
        json_object_get_uint64(version) > UINT32_MAX)
        return error(400, "EXPECTED_VERSION_REQUIRED", "Provide an unsigned 32-bit expectedVersion.");
    auto* comment = json_object_object_get(root.get(), "changeComment");
    if (comment && !textField(comment, 2048))
        return error(400, "INVALID_CHANGE_COMMENT", "Use a change comment of at most 2048 characters.");
    SaveQuest save{std::move(payload), static_cast<std::uint32_t>(json_object_get_uint64(version)), {}};
    if (comment) save.changeComment = json_object_get_string(comment);
    if (path == previewPath) save.operation = PreviewSaveImpact{};
    if (path == migrationPath) {
        if (!save.expectedVersion)
            return error(400, "EXPECTED_VERSION_REQUIRED", "Provide a positive expectedVersion.");
        auto field = [&](const char* key, unsigned limit, const char* fallback = "") -> std::string {
            json_object* value = nullptr;
            if (!json_object_object_get_ex(root.get(), key, &value)) return fallback;
            return textField(value, limit) ? json_object_get_string(value) : "";
        };
        MigrationOptions options{field("migrationPolicy", 32), field("changedTargetProgress", 16, "Reset"),
                                 field("impactToken", 255), field("requestId", 36)};
        if ((options.policy != "FutureAttemptsOnly" && options.policy != "UpdateActive" &&
             options.policy != "ResetActive") ||
            (options.changedTargetProgress != "Reset" &&
             !(options.policy == "UpdateActive" && options.changedTargetProgress == "Preserve")))
            return error(422, "MIGRATION_POLICY_INVALID", "Invalid migration policy or target progress choice.");
        if (options.impactToken.empty() || !requestUuid(options.requestId))
            return error(400, "INVALID_REQUEST", "Provide an impact token and a canonical nonzero request UUID.");
        save.operation = std::move(options);
    }
    return Query{std::move(save)};
}
} // namespace quest_x
