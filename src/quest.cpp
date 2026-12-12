#include "quest.h"

#include <cppconn/connection.h>
#include <cppconn/datatype.h>
#include <cppconn/prepared_statement.h>
#include <cppconn/resultset.h>
#include <cppconn/resultset_metadata.h>
#include <json-c/json.h>

#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <vector>

namespace quest {
namespace {
using Json = std::unique_ptr<json_object, decltype(&json_object_put)>;

constexpr const char* fields[] = {
    "QuestId", "QuestName", "QuestDescription", "SuccessMsg", "QuestReqId",
    "QuestGiver", "QuestOrder", "QuestRepeatable", "QuestType", "QuestTimeLine",
    "QuestZone", "RestrictedClass", "QuestLevel", "QuestXP", "QuestDevStatus",
    "RewardId", "QuestStatus", "QuestStepId", "QuestStepOrder", "QuestStepName",
    "QuestStepDescription", "QuestStepSuccessMsg", "QuestStepZone", "QuestStepArea",
    "Action", "ActionReceiver", "QuestStepItemName", "NeededItems", "DoneItems",
    "QuestStepStatus",
};

json_object* value_for(sql::ResultSet& result, unsigned column, int type)
{
    if (result.isNull(column)) {
        return nullptr;
    }
    const auto value = result.getString(column).asStdString();
    switch (type) {
        case sql::DataType::TINYINT:
        case sql::DataType::SMALLINT:
        case sql::DataType::MEDIUMINT:
        case sql::DataType::INTEGER:
        case sql::DataType::BIGINT:
            return value.front() == '-' ? json_object_new_int64(std::stoll(value)) :
                                         json_object_new_uint64(std::stoull(value));
        case sql::DataType::REAL:
        case sql::DataType::DOUBLE:
        case sql::DataType::DECIMAL:
        case sql::DataType::NUMERIC:
            return json_object_new_double(std::strtod(value.c_str(), nullptr));
        default:
            return json_object_new_string_len(value.data(), static_cast<int>(value.size()));
    }
}

void append_rows(json_object* rows, sql::ResultSet& result)
{
    struct Column {
        const char* name;
        unsigned index;
        int type;
    };
    auto* metadata = result.getMetaData();
    std::vector<Column> columns;
    const auto count = metadata->getColumnCount();
    for (const auto* field : fields) {
        for (unsigned index = 1; index <= count; ++index) {
            if (metadata->getColumnLabel(index).asStdString() == field) {
                columns.push_back({std::string_view(field) == "QuestId" ? "QuestID" : field,
                                   index, metadata->getColumnType(index)});
                break;
            }
        }
    }

    while (result.next()) {
        auto* row = json_object_new_object();
        json_object_array_add(rows, row);
        for (const auto& column : columns) {
            json_object_object_add(row, column.name, value_for(result, column.index, column.type));
        }
    }
}
} // namespace

std::optional<std::string> parse_character_name(std::string_view body)
{
    if (body.empty()) {
        return std::nullopt;
    }
    std::unique_ptr<json_tokener, decltype(&json_tokener_free)> parser(
        json_tokener_new(), json_tokener_free);
    if (!parser) {
        throw std::bad_alloc();
    }
    json_tokener_set_flags(parser.get(), JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    const Json payload(json_tokener_parse_ex(parser.get(), body.data(), static_cast<int>(body.size())),
                       json_object_put);
    json_object* name = nullptr;
    if (json_tokener_get_error(parser.get()) != json_tokener_success ||
        !json_object_is_type(payload.get(), json_type_object) ||
        !json_object_object_get_ex(payload.get(), "charName", &name) ||
        !json_object_is_type(name, json_type_string) || json_object_get_string_len(name) == 0) {
        return std::nullopt;
    }
    return std::string(json_object_get_string(name), json_object_get_string_len(name));
}

std::string get_open(sql::Statement& statement, const std::string& character_name)
{
    // Bind the name, then use a regular statement to drain all CALL results on the legacy driver.
    std::unique_ptr<sql::PreparedStatement> bind_name(
        statement.getConnection()->prepareStatement("SET @dara_quest_character_name = ?"));
    bind_name->setString(1, character_name);
    bind_name->executeUpdate();

    const Json response(json_object_new_object(), json_object_put);
    auto* rows = json_object_new_array();
    json_object_object_add(response.get(), "rows", rows);

    bool has_rows = statement.execute("CALL sp_QuestGetOpen(@dara_quest_character_name)");
    bool first_result = true;
    while (has_rows || statement.getUpdateCount() != static_cast<uint64_t>(-1)) {
        if (has_rows) {
            std::unique_ptr<sql::ResultSet> result(statement.getResultSet());
            if (first_result) {
                append_rows(rows, *result);
                first_result = false;
            }
        }
        has_rows = statement.getMoreResults();
    }
    statement.executeUpdate("SET @dara_quest_character_name = NULL");
    return json_object_to_json_string_ext(response.get(), JSON_C_TO_STRING_PLAIN);
}
}
