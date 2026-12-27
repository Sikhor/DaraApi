#include "dara_admin.h"
#include "admin_input.h"
#include "quest_x_json.h"
#include <boost/spirit/home/support/char_encoding/unicode/query.hpp>
#include <cppconn/connection.h>
#include <cppconn/prepared_statement.h>

#include <boost/locale/utf.hpp>
#include <cppconn/datatype.h>
#include <cppconn/resultset.h>
#include <cppconn/resultset_metadata.h>
#include <cppconn/statement.h>
#include <json-c/json.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace dara_admin {
namespace {
enum class Kind { text, integer, flag, stat, acquisitionType };
struct Field {
    const char* column;
    const char* property;
    Kind kind = Kind::text;
    bool nullable = false;
};
constexpr Field fields[] = {
    {"ItemId", "itemId"}, {"ItemName", "itemName"}, {"Type", "type"}, {"Slot", "slot"},
    {"ArmorLevel", "armorLevel", Kind::integer, true}, {"isClassRestricted", "isClassRestricted", Kind::flag, true},
    {"CharClass", "charClass"}, {"Gender", "gender"}, {"Value", "value", Kind::integer, true},
    {"Quality", "quality"}, {"MaxStackSize", "maxStackSize", Kind::integer, true},
    {"Stat1", "stat1"}, {"Stat1Value", "stat1Value", Kind::stat},
    {"Stat2", "stat2"}, {"Stat2Value", "stat2Value", Kind::stat},
    {"Stat3", "stat3"}, {"Stat3Value", "stat3Value", Kind::stat},
    {"Stat4", "stat4"}, {"Stat4Value", "stat4Value", Kind::stat},
    {"Stat5", "stat5"}, {"Stat5Value", "stat5Value", Kind::stat},
    {"Description", "description"}, {"Lore", "lore", Kind::flag, true},
    {"ItemTemporary", "temporary", Kind::flag, true}, {"NoTrade", "noTrade", Kind::flag, true},
    {"AcquisitionType", "acquisitionType", Kind::acquisitionType},
    {"AcquisitionLocked", "acquisitionLocked", Kind::flag}
};

constexpr std::string_view acquisitionTypes[] = {
    "Unassigned", "Common", "MobRestricted", "MobExclusive", "QuestRestricted",
    "QuestExclusive", "CraftRestricted", "HarvestExclusive", "HarvestRestricted", "Pickup"
};

void require(bool ok)
{
    if (!ok) throw std::runtime_error("Invalid inventory result");
}

template<class T>
T number(std::string_view text)
{
    T value{};
    auto end = text.data() + text.size();
    auto parsed = std::from_chars(text.data(), end, value);
    require(parsed.ec == std::errc{} && parsed.ptr == end);
    return value;
}

json_object* value(sql::ResultSet& row, unsigned index, Kind kind)
{
    if (kind == Kind::flag && row.getMetaData()->getColumnType(index) == sql::DataType::BIT) {
        auto bit = row.getUInt64(index);
        require(bit <= 1);
        return json_object_new_boolean(bit);
    }
    const auto text = row.getString(index).asStdString();
    if (kind == Kind::integer) return json_object_new_int64(number<int64_t>(text));
    if (kind == Kind::flag) {
        require(text == "0" || text == "1");
        return json_object_new_boolean(text == "1");
    }
    if (kind == Kind::stat) {
        auto stat = number<double>(text);
        require(std::isfinite(stat));
        return json_object_new_double(stat);
    }
    if (kind == Kind::acquisitionType) {
        require(std::find(std::begin(acquisitionTypes), std::end(acquisitionTypes), text)
                != std::end(acquisitionTypes));
    }
    namespace utf = boost::locale::utf;
    for (auto it = text.begin(); it != text.end();) {
        auto cp = utf::utf_traits<char>::decode(it, text.end());
        require(cp != utf::illegal && cp != utf::incomplete);
    }
    require(text.size() <= std::numeric_limits<int>::max());
    return json_object_new_string_len(text.data(), static_cast<int>(text.size()));
}
} // namespace

std::string inventory(sql::Statement& statement, const std::atomic_bool& cancelled)
{
    if (cancelled) return {};
    bool rows = statement.execute("CALL sp_DaraAdminGetInventoryClass();");
    require(rows);
    std::string items;
    size_t count = 0;
    {
        std::unique_ptr<sql::ResultSet> result(statement.getResultSet());
        auto metadata = result->getMetaData();
        require(metadata->getColumnCount() == std::size(fields));
        for (unsigned i = 0; i < std::size(fields); ++i)
            require(metadata->getColumnLabel(i + 1) == fields[i].column);

        while (result->next()) {
            // Throw to discard the connection with unread results.
            if (cancelled) throw std::runtime_error("Inventory request cancelled");
            std::unique_ptr<json_object, decltype(&json_object_put)> item(json_object_new_object(), json_object_put);
            require(item != nullptr);
            unsigned index = 0;
            for (const auto& field : fields) {
                json_object* cell = nullptr;
                if (result->isNull(++index)) {
                    require(field.nullable);
                } else {
                    cell = value(*result, index, field.kind);
                    require(cell != nullptr);
                }
                if (json_object_object_add(item.get(), field.property, cell) != 0) {
                    json_object_put(cell);
                    throw std::bad_alloc();
                }
            }
            if (count++) items += ',';
            const char* json = json_object_to_json_string_ext(item.get(), JSON_C_TO_STRING_PLAIN);
            require(json != nullptr);
            items += json;
        }
    }
    // Consume the CALL status and reject any additional rowset.
    do {
        require(!statement.getMoreResults());
    } while (statement.getUpdateCount() != uint64_t(-1));
    return R"({"schemaVersion":2,"count":)" + std::to_string(count) + R"(,"items":[)" + items + "]}";
}
}

namespace dara_admin {
namespace {
using Json = std::unique_ptr<json_object, decltype(&json_object_put)>;
using quest_x::error;

quest_x::Response invalidRequest()
{
    return error(400, "INVALID_ACQUISITION_REQUEST", "Check the item ID and acquisition request fields.");
}

quest_x::Response invalidType()
{
    return error(400, "INVALID_ACQUISITION_TYPE", "Use a supported case-sensitive acquisition type.");
}

bool validItem(const std::string& id)
{
    if (!admin_input::validText(id, 255)) return false;
    auto it = id.begin();
    while (it != id.end())
        if (!boost::spirit::ucd::is_white_space(boost::locale::utf::utf_traits<char>::decode(it, id.end())))
            return true;
    return false;
}

constexpr Field policy[] = {
    {"ItemId","itemId"}, {"AcquisitionType","acquisitionType",Kind::acquisitionType},
    {"AcquisitionLocked","acquisitionLocked",Kind::flag}, {"AutomaticType","automaticType",Kind::acquisitionType},
    {"RefreshRequired","refreshRequired",Kind::flag}
};
constexpr Field sources[] = {
    {"SourceKind","sourceKind"}, {"SourceKey","sourceKey"}, {"Detail","detail"}, {"InPool","inPool",Kind::flag}
};
constexpr Field conflicts[] = {
    {"AcquisitionType","acquisitionType",Kind::acquisitionType}, {"SourceKind","sourceKind"}, {"SourceKey","sourceKey"}
};
constexpr Field history[] = {
    {"PreviousType","previousType",Kind::acquisitionType}, {"NewType","newType",Kind::acquisitionType},
    {"PreviousLocked","previousLocked",Kind::flag}, {"NewLocked","newLocked",Kind::flag},
    {"ChangedBy","changedBy"}, {"ChangedAt","changedAt"}, {"ChangeReason","changeReason"}
};

template<size_t N>
void readSet(sql::ResultSet& rows, json_object* root, const Field (&columns)[N], const char* name = nullptr)
{
    auto meta = rows.getMetaData();
    require(meta->getColumnCount() == N);
    for (unsigned i = 0; i < N; ++i) require(meta->getColumnLabel(i+1) == columns[i].column);
    Json array(name ? json_object_new_array() : nullptr, json_object_put);
    if (name) require(array != nullptr);
    size_t count = 0;
    while (rows.next()) {
        require(name || count == 0);
        ++count;
        Json entry(name ? json_object_new_object() : json_object_get(root), json_object_put);
        require(entry != nullptr);
        for (unsigned i = 0; i < N; ++i) {
            require(!rows.isNull(i+1));
            Json cell(value(rows, i+1, columns[i].kind), json_object_put);
            require(cell && json_object_object_add(entry.get(), columns[i].property, cell.get()) == 0);
            cell.release();
        }
        if (name) {
            require(json_object_array_add(array.get(), entry.get()) == 0);
            entry.release();
        }
    }
    if (name) {
        require(json_object_object_add(root, name, array.get()) == 0);
        array.release();
    } else require(count == 1);
}
} // namespace

Parsed parseGet(std::string_view target)
{
    const auto pos = target.find('?');
    if (pos == target.npos) return invalidRequest();
    const auto query = target.substr(pos+1);
    std::string item;
    if (query.substr(0,7) != "itemId=" || query.find('&') != query.npos ||
        !admin_input::decode(query.substr(7), item) || !validItem(item)) return invalidRequest();
    return Acquisition{std::move(item), std::nullopt};
}

Parsed parseChange(const std::string& body, const std::string& actor, bool reset)
{
    std::unique_ptr<json_tokener, decltype(&json_tokener_free)> parser(json_tokener_new(), json_tokener_free);
    if (!parser) throw std::bad_alloc();
    json_tokener_set_flags(parser.get(), JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    Json root(json_tokener_parse_ex(parser.get(), body.data(), body.size()), json_object_put);
    if (json_tokener_get_error(parser.get()) != json_tokener_success ||
        json_tokener_get_parse_end(parser.get()) != body.size() ||
        !json_object_is_type(root.get(), json_type_object) || json_object_object_length(root.get()) != 5 ||
        admin_input::memberCount(body) != 5 || !admin_input::validStrings(body)) return invalidRequest();

    auto field = [&](const char* key) { return json_object_object_get(root.get(), key); };
    auto item = field("itemId"), reason = field("changeReason"), locked = field("expectedAcquisitionLocked");
    auto target = field("acquisitionType"), expected = field("expectedAcquisitionType");
    if (!admin_input::textField(item, 255) || !validItem(json_object_get_string(item)) ||
        !admin_input::textField(reason, 512) || !json_object_is_type(locked, json_type_boolean) ||
        !json_object_is_type(target, json_type_string) || !json_object_is_type(expected, json_type_string))
        return invalidRequest();
    for (auto type : {target, expected})
        if (std::find(std::begin(acquisitionTypes), std::end(acquisitionTypes), json_object_get_string(type))
            == std::end(acquisitionTypes)) return invalidType();
    return Acquisition{json_object_get_string(item), AcquisitionChange{
        json_object_get_string(expected), json_object_get_string(target), actor, json_object_get_string(reason),
        bool(json_object_get_boolean(locked)), reset}};
}

quest_x::Response acquisition(sql::Statement& statement, const Acquisition& request)
{
    // Connector/C++ 1.x needs a regular statement to drain a multi-result CALL.
    // Bind all values separately on this worker's connection.
    const auto& change = request.change;
    std::unique_ptr<sql::PreparedStatement> bind(statement.getConnection()->prepareStatement(change
        ? "SET @da_id=?,@da_expected=?,@da_locked=?,@da_target=?,@da_reset=?,@da_actor=?,@da_reason=?"
        : "SET @da_id=?"));
    bind->setString(1, request.item);
    if (change) {
        bind->setString(2, change->expectedType);
        bind->setBoolean(3, change->expectedLocked);
        bind->setString(4, change->target);
        bind->setBoolean(5, change->reset);
        bind->setString(6, change->actor);
        bind->setString(7, change->reason);
    }
    bind->executeUpdate();
    Json root(json_object_new_object(), json_object_put);
    require(root != nullptr);
    bool rows = statement.execute(change
        ? "CALL sp_DaraAdminSetItemAcquisition(@da_id,@da_expected,@da_locked,@da_target,@da_reset,@da_actor,@da_reason)"
        : "CALL sp_DaraAdminGetItemAcquisition(@da_id)");
    unsigned index = 0;
    while (rows || statement.getUpdateCount() != uint64_t(-1)) {
        if (rows) {
            std::unique_ptr<sql::ResultSet> set(statement.getResultSet());
            switch (index++) {
            case 0: readSet(*set, root.get(), policy); break;
            case 1: readSet(*set, root.get(), sources, "sources"); break;
            case 2: readSet(*set, root.get(), conflicts, "conflicts"); break;
            case 3: readSet(*set, root.get(), history, "history"); break;
            default: while (set->next()) {}
            }
        }
        rows = statement.getMoreResults();
    }
    require(index == 4);
    statement.executeUpdate("SET @da_id=NULL,@da_expected=NULL,@da_locked=NULL,@da_target=NULL,"
                            "@da_reset=NULL,@da_actor=NULL,@da_reason=NULL");
    return {200, json_object_to_json_string_ext(root.get(), JSON_C_TO_STRING_PLAIN)};
}

quest_x::Response acquisitionError(const sql::SQLException& e)
{
    if (e.getSQLState() == "45000") {
        const std::string_view code = e.what();
        if (code == "INVALID_ACQUISITION_REQUEST") return invalidRequest();
        if (code == "INVALID_ACQUISITION_TYPE") return invalidType();
        if (code == "ITEM_NOT_FOUND") return error(404, "ITEM_NOT_FOUND", "The item does not exist.");
        if (code == "ACQUISITION_STALE")
            return error(409, "ACQUISITION_STALE", "Reload the current acquisition policy before editing.");
        if (code == "ACQUISITION_CONFLICT")
            return error(422, "ACQUISITION_CONFLICT", "The selected type conflicts with existing item sources.");
        if (code == "CATALOG_BUSY")
            return error(503, "CATALOG_BUSY", "The catalog is busy. Check the current policy before retrying.");
    }
    if (e.getErrorCode() == 2002 || e.getErrorCode() == 2003 || e.getErrorCode() == 2006 || e.getErrorCode() == 2013)
        return error(503, "DATABASE_UNAVAILABLE", "Database unavailable. Reload the policy before retrying.");
    return error(500, "DATABASE_ERROR", "Could not confirm the item acquisition policy.");
}
} // namespace dara_admin
