#include "mob_catalog.h"
#include "quest_x_json.h"
#include <boost/locale/utf.hpp>
#include <cppconn/connection.h>
#include <cppconn/exception.h>
#include <cppconn/prepared_statement.h>
#include <cppconn/resultset.h>
#include <cppconn/resultset_metadata.h>
#include <json-c/json.h>
#include <algorithm>
#include <charconv>
#include <map>
#include <memory>
#include <array>
#include <stdexcept>
#include <string_view>

namespace mob {
namespace {
using quest_x::error;
using Rows = std::unique_ptr<sql::ResultSet>;
using Prepared = std::unique_ptr<sql::PreparedStatement>;
using Lengths = std::map<std::string, std::size_t>;
constexpr const char* fields[] = {
    "MobId", "MobName", "ClassName", "BlueprintClass", "SkeletalMesh", "Bloodline",
    "Alliance", "Voice", "Difficulty", "WeaponMain", "WeaponOff", "QuestItemId"
};

json_object* field(json_object* object, const char* name)
{
    return json_object_object_get(object, name);
}

std::string_view stringValue(json_object* value)
{
    if (!json_object_is_type(value, json_type_string)) return {};
    return {json_object_get_string(value), static_cast<std::size_t>(json_object_get_string_len(value))};
}

bool validateRow(json_object* row, Lengths& lengths)
{
    if (!json_object_is_type(row, json_type_object) ||
        !json_object_is_type(field(row, "MobLevel"), json_type_int) ||
        !json_object_is_type(field(row, "LegacyLootMinRoll"), json_type_int) ||
        !json_object_is_type(field(row, "IsAggressive"), json_type_boolean)) return false;

    for (auto name : fields) {
        auto value = stringValue(field(row, name));
        if (!value.data() || value.find('\0') != value.npos) return false;
        const std::string_view key(name);
        if ((key == "MobId" || key == "MobName") &&
            value.find_first_not_of(" \t\r\n") == value.npos) return false;
        if ((key == "BlueprintClass" || key == "SkeletalMesh") &&
            value.find_first_of("/\\") != value.npos) return false;
        std::size_t size = 0;
        namespace utf = boost::locale::utf;
        for (auto it = value.begin(); it != value.end(); ++size) {
            auto cp = utf::utf_traits<char>::decode(it, value.end());
            if (cp == utf::illegal || cp == utf::incomplete) return false;
        }
        auto& longest = lengths[name];
        longest = std::max(longest, size);
    }
    constexpr std::string_view difficulties[] = {"SingleMob", "GroupMob", "RaidMob",
        "SingleBoss", "GroupBoss", "RaidBoss", "AllianceBoss"};
    auto difficulty = stringValue(field(row, "Difficulty"));
    return std::find(std::begin(difficulties), std::end(difficulties), difficulty) != std::end(difficulties);
}

// Use the installed schema even when the connection defaults differ from MobId.
bool checkColumns(sql::Statement& statement, Lengths lengths, std::string& collation)
{
    Rows columns(statement.executeQuery(
        "SELECT COLUMN_NAME, CHARACTER_MAXIMUM_LENGTH, COLLATION_NAME FROM information_schema.COLUMNS "
        "WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='MobCatalog'"));
    bool fits = true;
    while (columns->next()) {
        auto it = lengths.find(columns->getString(1).asStdString());
        if (it == lengths.end() || columns->isNull(2)) continue;
        if (it->second > columns->getUInt64(2)) fits = false;
        if (it->first == "MobId") collation = columns->getString(3).asStdString();
        lengths.erase(it);
    }
    if (!lengths.empty() || collation.rfind("utf8mb4_", 0) != 0 ||
        collation.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos)
        throw CatalogError("Incompatible catalog metadata");
    return fits;
}

// A procedure may include extra audit columns or use the HTTP field names.
// Resolve by label and read by position so connector case rules do not matter.
struct ImportStatistics {
    enum Field { Batch, Total, Added, Changed, Retired, Unchanged, Size };
    std::array<unsigned, Size> columns{};
    std::array<std::string, Size> values{};
    std::string labels;
    unsigned rowCount = 0;
    bool ambiguous = false;

    void read(sql::ResultSet& rows)
    {
        static constexpr std::array<std::string_view, Size> names{
            "importbatchid", "rowcountimported", "added", "changed", "retired", "unchanged"};
        auto meta = rows.getMetaData();
        for (unsigned i = 1; i <= meta->getColumnCount(); ++i) {
            auto label = meta->getColumnLabel(i).asStdString();
            // Never log SQL expressions, control characters or row values.
            if (labels.size() < 256) {
                if (!labels.empty()) labels += ", ";
                labels += label.size() <= 64 && label.find_first_not_of(
                    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") == label.npos
                    ? label : "<expression>";
            }
            for (auto& c : label)
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (label == "total") label = "rowcountimported";
            const auto it = std::find(names.begin(), names.end(), label);
            if (it == names.end()) continue;
            auto& column = columns[it - names.begin()];
            if (column) ambiguous = true;
            column = i;
        }
        while (rows.next()) {
            if (++rowCount != 1) continue;
            for (unsigned i = 0; i < Size; ++i) {
                if (columns[i] && !rows.isNull(columns[i]))
                    values[i] = rows.getString(columns[i]).asStdString();
            }
        }
    }

    std::uint64_t number(Field field) const
    {
        const auto& text = values[field];
        std::uint64_t value;
        auto end = text.data() + text.size();
        auto parsed = std::from_chars(text.data(), end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != end)
            throw CatalogError("Invalid import statistics");
        return value;
    }
};

void importSnapshot(sql::Statement& statement, Result& result)
{
    using Stats = ImportStatistics;
    Stats stats;
    bool receivedSet = false;
    bool hasRows = statement.execute("CALL sp_ImportMobCatalog(@mob_doc, FALSE)");
    while (hasRows || statement.getUpdateCount() != static_cast<std::uint64_t>(-1)) {
        if (hasRows) {
            Rows rows(statement.getResultSet());
            stats = {};
            stats.read(*rows);
            receivedSet = true;
        }
        hasRows = statement.getMoreResults();
    }
    if (!receivedSet) throw CatalogError("Import returned no statistics result set");
    if (stats.ambiguous || !stats.columns[Stats::Batch] || !stats.columns[Stats::Total] ||
        !stats.columns[Stats::Added] || !stats.columns[Stats::Changed] || !stats.columns[Stats::Retired])
        throw CatalogError("Missing or ambiguous final import statistics columns. Received [" +
                           stats.labels + "]");
    if (stats.rowCount != 1) throw CatalogError("Expected one import statistics row");
    const auto batch = stats.number(Stats::Batch);
    const auto total = stats.number(Stats::Total);
    const auto added = stats.number(Stats::Added);
    const auto changed = stats.number(Stats::Changed);
    if (!batch || total != result.count || added > total || changed > total - added ||
        stats.number(Stats::Retired) != 0 ||
        (stats.columns[Stats::Unchanged] && stats.number(Stats::Unchanged) != total - added - changed))
        throw CatalogError("Inconsistent import statistics");
    result.batch = batch;
    result.response = {200, R"({"success":true,"importBatchId":)" + std::to_string(batch) +
        R"(,"total":)" + std::to_string(total) + R"(,"added":)" + std::to_string(added) +
        R"(,"changed":)" + std::to_string(changed) + R"(,"unchanged":)" +
        std::to_string(total - added - changed) +
        R"(,"retired":0})"};
}
} // namespace

void synchronize(sql::Statement& statement, const std::string& body, unsigned maxRows, Result& result)
{
    auto& response = result.response;
    std::unique_ptr<json_tokener, decltype(&json_tokener_free)> parser(json_tokener_new(), json_tokener_free);
    if (!parser) throw std::bad_alloc();
    json_tokener_set_flags(parser.get(), JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    std::unique_ptr<json_object, decltype(&json_object_put)> doc(
        json_tokener_parse_ex(parser.get(), body.data(), body.size()), json_object_put);
    if (json_tokener_get_error(parser.get()) != json_tokener_success ||
        json_tokener_get_parse_end(parser.get()) != body.size() ||
        !json_object_is_type(doc.get(), json_type_object)) {
        response = error(400, "INVALID_JSON", "Provide a UTF-8 JSON object.");
        return;
    }
    auto rows = field(doc.get(), "rows");
    auto version = field(doc.get(), "version");
    auto count = field(doc.get(), "count");
    if (json_object_is_type(rows, json_type_array)) result.count = json_object_array_length(rows);
    if (result.count > maxRows) {
        response = error(413, "TOO_MANY_MOBS", "The catalog exceeds the row limit.");
        return;
    }
    if (!json_object_is_type(version, json_type_int) || json_object_get_int64(version) != 1 ||
        stringValue(field(doc.get(), "asset")) != "/Game/AASikhor/Character/Mob/DaraMobDataTable" ||
        !json_object_is_type(rows, json_type_array) || !json_object_is_type(count, json_type_int) ||
        json_object_get_int64(count) != static_cast<std::int64_t>(result.count)) {
        response = error(400, "INVALID_SNAPSHOT", "Check version, asset, count and rows.");
        return;
    }
    if (!result.count) {
        response = error(422, "EMPTY_CATALOG", "At least one mob is required.");
        return;
    }
    Lengths lengths;
    for (std::size_t i = 0; i < result.count; ++i) {
        if (!validateRow(json_object_array_get_idx(rows, i), lengths)) {
            auto message = "Invalid mob at rows[" + std::to_string(i) + "].";
            response = error(422, "INVALID_MOB", message.c_str());
            return;
        }
    }
    doc.reset();
    std::string collation;
    if (!checkColumns(statement, lengths, collation)) {
        response = error(422, "MOB_FIELD_TOO_LONG", "A string exceeds its catalog column length.");
        return;
    }
    {
        // As in QuestXAdmin, bind separately because Connector/C++ 1.x cannot
        // advance through prepared CALL result sets. Failures discard this session.
        Prepared bind(statement.getConnection()->prepareStatement("SET @mob_doc=CONVERT(? USING utf8mb4)"));
        bind->setString(1, body);
        bind->executeUpdate();
    }
    {
        Rows ids(statement.executeQuery(
            "SELECT COUNT(DISTINCT MobId COLLATE " + collation + ") FROM JSON_TABLE(@mob_doc, "
            "'$.rows[*]' COLUMNS (MobId LONGTEXT CHARACTER SET utf8mb4 PATH '$.MobId' ERROR ON ERROR)) ids"));
        if (!ids->next()) throw CatalogError("Missing identifier count");
        if (ids->getUInt64(1) != result.count) {
            response = error(409, "DUPLICATE_MOB_ID", "MobId must be unique.");
        }
    }
    if (!response.status) importSnapshot(statement, result);
    statement.executeUpdate("SET @mob_doc=NULL");
}

quest_x::Response databaseError(const sql::SQLException& e)
{
    const int code = e.getErrorCode();
    const std::string_view signal = code == 1644 ? e.what() : "";
    if (signal == "MOB_RETIREMENT_REQUIRED")
        return error(409, "MOB_RETIREMENT_REQUIRED", "The snapshot would retire existing mob definitions.");
    if (signal == "MOB_IMPORT_BUSY" || code == 1205 || code == 1213)
        return error(409, "MOB_IMPORT_BUSY", "Another catalog import is in progress.");
    if (signal == "DUPLICATE_MOB_ID" || code == 1062)
        return error(409, "DUPLICATE_MOB_ID", "MobId must be unique.");
    if (code == 3140 || code == 3141) return error(400, "INVALID_JSON", "Invalid JSON.");
    if (signal == "INVALID_MOB" || code == 1406 || code == 1264)
        return error(422, "INVALID_MOB", "Invalid mob data.");
    return error(500, "IMPORT_FAILED", "Could not confirm the catalog import.");
}
}
