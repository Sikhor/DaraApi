#include "quest_x_player.h"
#include "quest_x_json.h"
#include <openssl/hmac.h>
#include <algorithm>
#include <charconv>
#include <ctime>
#include <set>
#include <stdexcept>

namespace quest_x::player {
namespace {
constexpr Operation operations[] = {
    {"Bootstrap", "MDSAPRFCTGX", false},
    {"GetForQuestGiver", "MQRF", false},
    {"GetNPCAvailability", "NV", false},
    {"Start", "MDSAPRFXT", true},
    {"ApplyEvent", "MOXCTGI", true},
    {"Abandon", "MXT", true},
    {"Fail", "MXT", true},
    {"ClaimReward", "MG", true},
    {"ReconcileTimers", "MXT", true},
    {"GetCompleted", "ML", false},
    {"GetHistory", "MH", false}
};
struct Invalid { const char* code; };
void require(bool ok, const char* code = "INVALID_REQUEST")
{
    if (!ok) throw Invalid{code};
}
bool oneOf(std::string_view s, std::initializer_list<std::string_view> values)
{
    return std::find(values.begin(), values.end(), s) != values.end();
}
bool uuid(std::string_view s)
{
    if (s.size() != 36 || s == "00000000-0000-0000-0000-000000000000") return false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i] != '-') return false;
        } else if (std::string_view("0123456789abcdef").find(s[i]) == std::string_view::npos) return false;
    }
    return true;
}

// json-c replaces duplicate keys. Compare member counts before and after parsing,
// including the nested candidate records, so ambiguous commands are rejected.
size_t memberCount(std::string_view input)
{
    size_t count = 0;
    bool quoted = false;
    for (size_t i=0; i<input.size(); ++i) {
        if (quoted && input[i]=='\\') {
            require(input.substr(i,6)!="\\u0000");
            ++i;
        } else if (input[i]=='"') quoted = !quoted;
        else if (!quoted && input[i]==':') ++count;
    }
    return count;
}

struct Fields {
    json_object* obj;
    int seen = 0;
    json_object* take(const char* key, bool optional = false)
    {
        json_object* v = nullptr;
        if (json_object_object_get_ex(obj, key, &v)) ++seen;
        else require(optional);
        return v;
    }
    void done() const { require(seen == json_object_object_length(obj)); }
    std::string text(const char* key, bool empty = false)
    {
        auto v = take(key);
        require(json_object_is_type(v, json_type_string));
        auto s = str(v);
        require(s.find('\0') == s.npos && (empty || s.find_first_not_of(" \t\r\n") != s.npos));
        require(std::count_if(s.begin(), s.end(), [](unsigned char c){ return (c & 192) != 128; }) <= 255);
        return s;
    }
    std::string decimal(const char* key, bool zero = false)
    {
        auto s = text(key);
        uint64_t n;
        auto end = s.data() + s.size();
        auto parsed = std::from_chars(s.data(), end, n);
        require(parsed.ec == std::errc{} && parsed.ptr == end && (zero || n) && s == std::to_string(n));
        return s;
    }
    unsigned number(const char* key, uint32_t limit = UINT32_MAX)
    {
        auto v = take(key);
        auto n = json_object_get_int64(v);
        require(json_object_is_type(v, json_type_int) && n > 0 && n <= limit);
        return static_cast<unsigned>(n);
    }
};

void candidates(json_object* list)
{
    require(json_object_is_type(list,json_type_array));
    auto count = json_object_array_length(list);
    require(count && count <= 256);
    std::set<std::pair<std::string,unsigned>> unique;
    for (size_t i=0; i<count; ++i) {
        Fields f{json_object_array_get_idx(list,i)};
        require(json_object_is_type(f.obj,json_type_object));
        auto attempt = f.decimal("attemptId");
        f.text("questId");
        f.number("questVersion");
        require(unique.emplace(attempt, f.number("questStepId",INT32_MAX)).second);
        f.decimal("activationRevision", true);
        f.done();
    }
}

void page(Fields& fields, Request& request, std::string_view key, bool completed)
{
    auto size = fields.take("pageSize", true);
    require(!size || (json_object_is_type(size,json_type_int) && json_object_get_int64(size) >= 1 &&
                      json_object_get_int64(size) <= 100));
    request.pageSize = size ? json_object_get_int(size) : 50;
    request.args.emplace_back(std::to_string(request.pageSize));
    std::vector<std::optional<std::string>> filters;
    auto scope = object();
    put(scope.get(), "character", json_object_new_string(request.character.c_str()));
    put(scope.get(), "operation", json_object_new_string(request.operation->name));
    auto filter = [&](const char* name, bool boolean = false) {
        auto value = fields.take(name,true);
        put(scope.get(), name, json_object_get(value));
        if (!value) filters.emplace_back(std::nullopt);
        else if (boolean) {
            require(json_object_is_type(value,json_type_boolean));
            filters.emplace_back(json_object_get_boolean(value) ? "1" : "0");
        } else {
            require(json_object_is_type(value,json_type_string));
            auto s = str(value);
            require(s.find('\0') == s.npos && std::count_if(s.begin(),s.end(),
                [](unsigned char c){ return (c & 192) != 128; }) <= 255);
            filters.emplace_back(s);
        }
    };
    if (completed) {
        filter("search"); filter("questType"); filter("zoneId"); filter("repeatAvailable",true);
    } else {
        filter("questId"); filter("result");
        if (filters.back()) require(oneOf(*filters.back(),{"Completed","Failed","Expired","Abandoned"}));
    }
    request.cursorScope = encode(scope.get());
    auto token = fields.take("cursor", true);
    const size_t count = completed ? 4 : 3;
    if (!token) request.args.resize(request.args.size() + count);
    else {
        require(json_object_is_type(token,json_type_string), "INVALID_CURSOR");
        auto text = str(token);
        require(text.size() > 65 && text[text.size()-65] == '.', "INVALID_CURSOR");
        auto payload = text.substr(0,text.size()-65);
        auto signature = signCursor(key,request.cursorScope,payload);
        require(CRYPTO_memcmp(signature.data(),text.data()+text.size()-64,64)==0, "INVALID_CURSOR");
        auto values = parseJson(payload);
        require(json_object_is_type(values.get(),json_type_array) &&
                json_object_array_length(values.get()) == count, "INVALID_CURSOR");
        for (size_t i=0; i<count; ++i) request.args.emplace_back(str(json_object_array_get_idx(values.get(),i)));
    }
    request.args.insert(request.args.end(),filters.begin(),filters.end());
}
} // namespace

const Operation* route(std::string_view path)
{
    constexpr std::string_view prefix = "/api/QuestXPlayer/";
    if (path.substr(0,prefix.size()) != prefix) return nullptr;
    for (auto& op : operations) if (path.substr(prefix.size()) == op.name) return &op;
    return nullptr;
}

std::string signCursor(std::string_view key, std::string_view scope, std::string_view value)
{
    std::string message(scope);
    message.push_back('\0');
    message.append(value);
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned len = 0;
    if (!HMAC(EVP_sha256(),key.data(),key.size(),reinterpret_cast<const unsigned char*>(message.data()),
              message.size(),digest,&len)) throw std::runtime_error("Cursor signing failed");
    constexpr char hex[] = "0123456789abcdef";
    std::string signature;
    for (unsigned i=0; i<len; ++i) {
        signature += hex[digest[i]>>4];
        signature += hex[digest[i]&15];
    }
    return signature;
}

bool timestamp(std::string_view text)
{
    if (text.size()!=27 || text[19]!='.' || text[26]!='Z' ||
        text.substr(20,6).find_first_not_of("0123456789") != text.npos) return false;
    std::tm tm{};
    if (!strptime(std::string(text).c_str(),"%Y-%m-%dT%H:%M:%S",&tm) || tm.tm_year < -900) return false;
    timegm(&tm);
    char normalized[32];
    return std::strftime(normalized,sizeof(normalized),"%Y-%m-%dT%H:%M:%S",&tm) == 19 &&
           text.substr(0,19) == normalized;
}

Json parseJson(std::string_view input)
{
    std::unique_ptr<json_tokener,decltype(&json_tokener_free)> parser(json_tokener_new_ex(16),json_tokener_free);
    if (!parser) throw std::bad_alloc();
    json_tokener_set_flags(parser.get(),JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    auto doc = own(json_tokener_parse_ex(parser.get(),input.data(),input.size()));
    if (json_tokener_get_error(parser.get()) != json_tokener_success ||
        json_tokener_get_parse_end(parser.get()) != input.size()) return own(nullptr);
    return doc;
}

std::variant<Request,Response> parse(const Operation& op, std::string_view body, std::string_view server,
                                     std::string_view cursorKey)
{
    try {
        auto doc = parseJson(body);
        require(json_object_is_type(doc.get(),json_type_object));
        size_t members = json_object_object_length(doc.get());
        Fields fields{doc.get()};
        Request r{&op,fields.text("characterName"),{},{},{},0,{}};
        r.args = {r.character,std::string(server)};
        std::string_view name = op.name;
        auto add = [&](std::string s) { r.args.emplace_back(std::move(s)); };
        if (op.mutation) {
            r.commandId = fields.text(name=="ApplyEvent" ? "eventId" : "commandId");
            require(uuid(r.commandId));
            r.sequence = fields.decimal("sequence");
            add(r.commandId); add(r.sequence); add(fields.decimal("expectedRevision", true));
        }
        if (name=="Start" || name=="GetForQuestGiver") {
            if (name=="Start") {
                add(fields.text("questId"));
                add(std::to_string(fields.number("offeredVersion")));
            }
            add(fields.text("questGiver")); add(fields.text("zoneId"));
            if (name=="GetForQuestGiver") {
                auto locked = fields.take("includeLocked");
                require(json_object_is_type(locked,json_type_boolean));
                add(json_object_get_boolean(locked) ? "1" : "0");
            }
        } else if (name=="GetNPCAvailability") {
            add(fields.text("zoneId"));
        } else if (name=="ApplyEvent") {
            auto time = fields.text("occurredAt");
            require(timestamp(time));
            time[10]=' '; time.pop_back(); add(time);
            auto action = fields.text("action");
            require(oneOf(action,{"Kill","Loot","Bring","Show","Interview","Return","Interact","Discover","Dance"}),
                    "INVALID_ACTION");
            add(action); add(fields.text("targetId", oneOf(action,{"Dance","Interview","Return"})));
            add(fields.text("receiverId", !oneOf(action,{"Bring","Show","Return"})));
            auto quantity = fields.number("quantity", INT32_MAX);
            require(quantity==1 || oneOf(action,{"Kill","Loot","Bring","Show"}), "INVALID_QUANTITY");
            add(std::to_string(quantity));
            add(fields.text("zoneId")); add(fields.text("areaId",true));
            add(fields.text("sourceTransactionId", !oneOf(action,{"Loot","Bring"})));
            auto list = fields.take("candidates");
            candidates(list);
            members += 5 * json_object_array_length(list);
            add(encode(list));
        } else if (name=="Abandon" || name=="Fail") {
            add(fields.decimal("attemptId")); add(fields.text("questId"));
            add(std::to_string(fields.number("questVersion")));
            if (name=="Fail") {
                auto reason = fields.text("reason");
                require(oneOf(reason,{"CharacterDeath","NPCDeath","LeftArea","GroupLeave","ObjectiveFailed","ScriptedFailure"}));
                add(reason); add(fields.text("targetId",reason!="NPCDeath")); add(fields.text("zoneId"));
            }
        } else if (name=="ClaimReward") {
            add(fields.decimal("attemptId"));
            auto grant = fields.text("grantId");
            require(uuid(grant));
            add(grant); add(fields.text("selectedRewardId"));
        } else if (name=="GetHistory" || name=="GetCompleted") {
            page(fields,r,cursorKey,name=="GetCompleted");
        }
        fields.done();
        require(memberCount(body)==members);
        return r;
    } catch (Invalid failure) {
        return error(400,failure.code,"Invalid QuestX Player request.");
    }
}
}
