#include "quest_x_admin_service.h"
#include "quest_x_admin_repository.h"
#include "quest_x_json.h"
#include <cppconn/exception.h>
#include <cppconn/statement.h>
#include <string_view>

namespace quest_x {
namespace {
std::optional<Issue> rewardIssue(std::string_view message)
{
    constexpr std::string_view denied = "QUEST_REWARD_NOT_ALLOWED:";
    constexpr std::string_view reserved = "QUEST_REWARD_RESERVED:";
    // Only interpolate simple identifiers, never arbitrary diagnostic text.
    auto identifier = [](std::string_view value) {
        return !value.empty() && value.size() <= 255 &&
            value.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-")
                == std::string_view::npos;
    };
    auto details = [&](std::string_view prefix) {
        auto value = message.substr(prefix.size());
        if (!value.empty() && value.front() == ' ') value.remove_prefix(1);
        return value;
    };
    if (message.substr(0, denied.size()) == denied) {
        auto item = details(denied);
        return Issue{"QUEST_REWARD_NOT_ALLOWED", identifier(item)
            ? std::string(item) + " is not allowed as a quest reward."
            : "This item is not allowed as a quest reward."};
    }
    if (message.substr(0, reserved.size()) == reserved) {
        auto value = details(reserved);
        auto separator = value.find(" / ");
        if (separator != std::string_view::npos) {
            auto item = value.substr(0, separator);
            auto quest = value.substr(separator + 3);
            if (identifier(item) && identifier(quest))
                return Issue{"QUEST_REWARD_RESERVED", std::string(item) + " is already assigned to " +
                             std::string(quest) + "."};
        }
        return Issue{"QUEST_REWARD_RESERVED", "This reward is already assigned to another quest."};
    }
    return std::nullopt;
}

std::optional<Issue> validationIssue(std::string_view message)
{
    if (auto reward = rewardIssue(message)) return reward;
    static const Issue issues[] = {
        {"INVALID_QUEST_CONFIGURATION", "Check the complete quest configuration and required collections."},
        {"INVALID_QUEST_DEFINITION", "Check the quest ID, name, status, repeat type and prerequisites."},
        {"INVALID_QUEST_STEP", "Each step needs a positive ID and a name."},
        {"INVALID_FIELD_VALUE", "A field has an invalid value."},
        {"DUPLICATE_QUEST_ENTRY", "Check for duplicate steps, rewards or reward orders."},
        {"CIRCULAR_QUEST_REQUIREMENT", "The quest prerequisites contain a cycle."},
        {"UNKNOWN_OR_INACTIVE_FACTION", "A referenced faction is unknown or inactive."},
        {"QUEST_ID_MISMATCH", "Preserve the exact spelling of the existing quest ID."},
        {"QUEST_ID_RESERVED", "This quest ID is reserved by a historical version."},
        {"QUEST_ALREADY_EXISTS", "This quest ID already exists."}
    };
    for (const auto& issue : issues) {
        if (message == issue.code) return issue;
    }
    if (message == "Invalid objectives, reset policy or prerequisite")
        return Issue{"INVALID_QUEST_SETTINGS", "Check objectives, reset settings and prerequisites."};
    if (message == "Unknown or inactive faction, or invalid reputation change")
        return Issue{"INVALID_FACTION_REWARD", "Check the faction and its reputation change."};
    if (message == "Invalid reward list" || message == "Reward ID must not be blank")
        return Issue{"INVALID_REWARD_LIST", "Check reward IDs, ordering and values."};
    if (message == "Expected JSON requirement array" ||
        message == "Positive group and explicit faction threshold required")
        return Issue{"INVALID_REQUIREMENT", "Check requirement groups and faction thresholds."};
    return std::nullopt;
}

template<class T>
Response dispatch(sql::Statement& statement, const T& request, const std::string&)
{
    return serialize(read(statement, request));
}

Response dispatch(sql::Statement& statement, const QuestReset& request, const std::string&)
{
    try {
        return serialize(read(statement, request));
    } catch (const sql::SQLException& e) {
        // The Windows routine rolls back and drops its temporary tables before
        // signalling. Clear the bound arguments before returning to the worker.
        if (e.getSQLState() != "45000") throw;
        clearReset(statement);
        const std::string_view message = e.what();
        static constexpr struct { unsigned status; const char* code; const char* description; } errors[] = {
            {400, "INVALID_REQUEST", "Invalid quest reset request."},
            {400, "RESET_SCOPE_INVALID", "Use Self or AllCompleted."},
            {400, "IMPACT_TOKEN_INVALID", "Invalid quest impact token."},
            {400, "RESET_CONFIRMATION_INVALID", "Invalid reset confirmation."},
            {403, "MODERATOR_REQUIRED", "Moderator identity required."},
            {404, "QUEST_NOT_FOUND", "The requested quest does not exist."},
            {409, "ACTIVE_ATTEMPT", "An active quest attempt prevents reset."},
            {409, "NOTHING_TO_RESET", "No completed progress to reset."},
            {409, "RESET_TOO_LARGE", "The reset exceeds the allowed size."},
            {409, "IMPACT_CHANGED", "Quest impact changed. Review the impact again."},
            {409, "REQUEST_ID_CONFLICT", "The reset request ID is already in use."}
        };
        for (const auto& issue : errors)
            if (message == issue.code) return error(issue.status, issue.code, issue.description);
        return internalError();
    }
}

Response dispatch(sql::Statement& statement, const GetVersions& request, const std::string&)
{
    auto history = read(statement, request);
    if (history.versions.empty())
        return error(404, "QUEST_NOT_FOUND", "The requested quest does not exist.");
    return serialize(history);
}

Response dispatch(sql::Statement& statement, const GetVersion& request, const std::string&)
{
    auto snapshot = read(statement, request);
    if (!snapshot)
        return error(404, "QUEST_VERSION_NOT_FOUND", "The requested quest version does not exist.");
    return serialize(*snapshot);
}

Response dispatch(sql::Statement& statement, const ValidateQuest& request, const std::string&)
{
    std::optional<std::string> problem;
    try {
        problem = validate(statement, request);
    } catch (const sql::SQLException& e) {
        // Unwind through the worker so the failed CALL discards its session.
        if (e.getSQLState() == "45000") {
            if (auto issue = rewardIssue(e.what()))
                throw ValidationFailure{validationResponse(issue, request.quest.factionWarnings)};
        }
        throw;
    }
    std::optional<Issue> issue;
    if (problem) {
        issue = validationIssue(*problem).value_or(Issue{"INVALID_QUEST_CONFIGURATION",
                                                        "The quest configuration is invalid."});
    }
    return validationResponse(issue, request.quest.factionWarnings);
}

Response dispatch(sql::Statement& statement, const SaveQuest& request, const std::string& actor)
{
    try {
        if (std::holds_alternative<PreviewSaveImpact>(request.operation))
            return serialize(preview(statement, request, actor));
        if (std::holds_alternative<MigrationOptions>(request.operation))
            return serialize(migrate(statement, request, actor));
        return serialize(save(statement, request, actor));
    } catch (const sql::SQLException& e) {
        if (e.getSQLState() == "45000" && std::string_view(e.what()) == "QUEST_VERSION_CONFLICT")
            throw VersionConflict{};
        throw;
    }
}

Response dispatch(sql::Statement& statement, const SetEnabled& request, const std::string& actor)
{
    return enabledResponse(setEnabled(statement, request, actor));
}
template<class Operation>
Response inUtc(sql::Statement& statement, Operation operation)
{
    // A worker also serves legacy requests. On failure Database discards the connection.
    statement.executeUpdate("SET @qx_tz=@@session.time_zone");
    statement.executeUpdate("SET SESSION time_zone='+00:00'");
    auto response = operation();
    statement.executeUpdate("SET SESSION time_zone=@qx_tz");
    statement.executeUpdate("SET @qx_tz=NULL");
    return response;
}
} // namespace

Response execute(sql::Statement& statement, const Query& query, const std::string& actor)
{
    return inUtc(statement, [&] {
        return std::visit([&](const auto& request) {
            return dispatch(statement, request, actor);
        }, query);
    });
}

Response readConflict(sql::Statement& statement, const SaveQuest& save)
{
    return inUtc(statement, [&] {
        auto current = read(statement, GetQuest{save.quest.questId});
        return conflictResponse(save.expectedVersion, &current);
    });
}

Response internalError()
{
    return error(500, "INTERNAL_ERROR", "Could not complete the request.");
}

Response executeLootSystem(sql::Statement& statement, LootOperation operation)
{
    return serialize(callLootSystem(statement, operation));
}

Response lootSystemFailure(LootOperation operation, unsigned status)
{
    if (operation == LootOperation::refresh)
        return error(status, "LOOT_REFRESH_OUTCOME_UNKNOWN",
                     "Refresh outcome unknown. Check GetLootSystemStatus before retrying.");
    if (status == 504) return error(504, "LOOT_STATUS_TIMEOUT", "Loot status request timed out.");
    if (status == 503) return error(503, "DATABASE_UNAVAILABLE", "Database unavailable.");
    return internalError();
}

Response lootSystemError(LootOperation operation, const sql::SQLException& e)
{
    const int code = e.getErrorCode();
    bool busy = code == 1205 || code == 1213 || code == 3572;
    if (code == 1644 || e.getSQLState() == "45000") {
        std::string signal = e.what();
        for (auto& c : signal) {
            if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
            if (c == ' ') c = '_';
        }
        busy = busy || signal == "MOB_IMPORT_BUSY" || signal == "LOOT_REFRESH_BUSY" ||
               (signal.find("CATALOG") != signal.npos && signal.find("BUSY") != signal.npos);
    }
    if (busy)
        return error(409, "CATALOG_BUSY", "The catalog is busy. Check GetLootSystemStatus before retrying.");
    if (code == 2013 || code == 3024) return lootSystemFailure(operation, 504);
    if (code == 2006) return lootSystemFailure(operation, 503);
    return lootSystemFailure(operation, 500);
}

Response databaseError(const sql::SQLException& e)
{
    if (e.getSQLState() == "45000") {
        const std::string_view message = e.what();
        static const Issue conflicts[] = {
            {"IMPACT_CHANGED", "Quest impact changed. Review the impact again."},
            {"IMPACT_TOKEN_INVALID", "Invalid quest impact token."},
            {"MIGRATION_INCOMPATIBLE", "Active attempts are incompatible with this migration."},
            {"REQUEST_ID_CONFLICT", "The publication request ID is already in use."}
        };
        for (const auto& issue : conflicts)
            if (message == issue.code) return error(409, issue.code, issue.message.c_str());
        if (message == "MIGRATION_PERMISSION_DENIED")
            return error(403, "MIGRATION_PERMISSION_DENIED", "Migration permission denied.");
        if (message == "MIGRATION_POLICY_INVALID")
            return error(422, "MIGRATION_POLICY_INVALID", "Invalid migration policy or target progress choice.");
        if (message == "MIGRATION_TOO_LARGE")
            return error(422, "MIGRATION_TOO_LARGE", "The migration exceeds the allowed size.");
        if (message == "EXPECTED_VERSION_REQUIRED")
            return error(400, "EXPECTED_VERSION_REQUIRED", "Provide expectedVersion.");
        if (auto issue = validationIssue(message)) {
            const bool conflict = message == "QUEST_ALREADY_EXISTS" || message == "QUEST_ID_MISMATCH" ||
                                  message == "QUEST_ID_RESERVED";
            return error(conflict ? 409 : 422, issue->code, issue->message.c_str());
        }
        if (message == "QUEST_NOT_FOUND")
            return error(404, "QUEST_NOT_FOUND", "The requested quest does not exist.");
        if (message == "INVALID_LIST_PARAMETERS")
            return error(400, "INVALID_LIST_PARAMETERS", "Invalid quest list parameters.");
    }
    switch (e.getErrorCode()) {
    case 2002: case 2003: case 2006: case 2013:
        return error(503, "DATABASE_UNAVAILABLE", "Database unavailable.");
    default:
        return internalError();
    }
}
} // namespace quest_x
