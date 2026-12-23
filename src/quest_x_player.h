#pragma once

#include "quest_x_admin.h"
#include <cppconn/statement.h>
#include <json-c/json.h>
#include <memory>
#include <string_view>

namespace quest_x::player {
using Json = std::unique_ptr<json_object, decltype(&json_object_put)>;
inline Json own(json_object* value) { return Json(value, json_object_put); }
inline json_object* get(json_object* obj, const char* key) { return json_object_object_get(obj, key); }
inline std::string str(json_object* obj) {
    return {json_object_get_string(obj), static_cast<size_t>(json_object_get_string_len(obj))};
}
inline std::string encode(json_object* obj) {
    return json_object_to_json_string_ext(obj, JSON_C_TO_STRING_PLAIN);
}
inline Json object() { return own(json_object_new_object()); }
inline void put(json_object* obj, const char* key, json_object* value) {
    json_object_object_add(obj, key, value);
}
inline void copy(json_object* dst, json_object* src, const char* key) {
    put(dst, key, json_object_get(get(src,key)));
}
inline constexpr unsigned bodyLimit = 65536;
struct Operation {
    const char* name;
    const char* sets;
    bool mutation;
};
struct Request {
    const Operation* operation;
    std::string character, commandId, sequence;
    std::vector<std::optional<std::string>> args;
    unsigned pageSize = 0;
    std::string cursorScope;
};
const Operation* route(std::string_view path);
Json parseJson(std::string_view input);
bool timestamp(std::string_view text);
std::string signCursor(std::string_view key, std::string_view scope, std::string_view value);
std::variant<Request,Response> parse(const Operation&, std::string_view body, std::string_view server,
                                     std::string_view cursorKey);
Response execute(sql::Statement&, const Request&, std::string_view cursorKey);
Response project(const Request&, json_object* sets, std::string_view cursorKey);
}
