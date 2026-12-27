#include "quest_x_json.h"
#include <json-c/json.h>
#include <memory>
#include <charconv>
#include <cmath>
#include <stdexcept>

namespace quest_x {
namespace {
using Json = std::unique_ptr<json_object, decltype(&json_object_put)>;

void append(json_object*, const MobLootItem&);
void append(json_object*, const QuestXJournal&);
void append(json_object*, const QuestXRepeat&);
void append(json_object*, const QuestXTiming&);
void append(json_object*, const QuestXAvailability&);
void append(json_object*, const QuestXGroup&);
void append(json_object*, const QuestXFailure&);
void append(json_object*, const QuestXStep&);
void append(json_object*, const QuestXRequirement&);
void append(json_object*, const QuestXReward&);
void append(json_object*, const QuestXFactionReward&);
void append(json_object*, const QuestXRewards&);
void append(json_object*, const QuestXDefinition&);
void append(json_object*, const QuestXAdminMetadata&);
void append(json_object*, const QuestXAdminListItem&);
void append(json_object*, const QuestXAdminDependency&);
void append(json_object*, const QuestXAdminTreeItem&);
void append(json_object*, const QuestXAdminPublication&);
void append(json_object*, const QuestXAdminSnapshot&);
void append(json_object*, const QuestXAdminQuest&);
void append(json_object*, const QuestXAdminFaction&);
void append(json_object*, const QuestXAdminTimeline&);
void append(json_object*, const ExclusiveQuestReward&);
void append(json_object*, const QuestXAdminReferenceData&);

json_object* encode(const std::string& value)
{
    return json_object_new_string_len(value.data(), value.size());
}

json_object* encode(const LootDecimal& value)
{
    // json-c retains the exact validated DECIMAL text as a JSON number.
    const auto& text = value.text;
    double number;
    auto end = text.data() + text.size();
    auto parsed = std::from_chars(text.data(), end, number);
    // from_chars also accepts forms like .5 and 1. that are invalid in JSON.
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(number) ||
        text.find_first_not_of("0123456789.") != std::string::npos ||
        text.front() == '.' || text.back() == '.' ||
        (text.size() > 1 && text.front() == '0' && text[1] != '.'))
        throw std::runtime_error("Invalid loot decimal");
    return json_object_new_double_s(number, text.c_str());
}

template<class T>
json_object* encode(const T& value)
{
    if constexpr (std::is_same_v<T, bool>) {
        return json_object_new_boolean(value);
    } else if constexpr (std::is_integral_v<T>) {
        return json_object_new_int64(value);
    } else if constexpr (std::is_floating_point_v<T>) {
        return json_object_new_double(value);
    } else {
        Json object(json_object_new_object(), json_object_put);
        append(object.get(), value);
        return object.release();
    }
}

template<class T>
json_object* encode(const std::optional<T>& value)
{
    return value ? encode(*value) : nullptr;
}

template<class T>
json_object* encode(const std::vector<T>& values)
{
    Json array(json_object_new_array(), json_object_put);
    for (const auto& value : values) {
        json_object_array_add(array.get(), encode(value));
    }
    return array.release();
}

template<class T>
void put(json_object* out, const char* key, const T& value)
{
    json_object_object_add(out, key, encode(value));
}

void append(json_object* out, const QuestXJournal& value)
{
    put(out, "showInJournal", value.showInJournal);
    put(out, "canAbandon", value.canAbandon);
    put(out, "autoTrack", value.autoTrack);
}

void append(json_object* out, const QuestXRepeat& value)
{
    put(out, "repeatType", value.repeatType);
    put(out, "repeatCooldownSeconds", value.repeatCooldownSeconds);
    put(out, "resetTimeUTC", value.resetTimeUTC);
    put(out, "resetWeekday", value.resetWeekday);
}

void append(json_object* out, const QuestXTiming& value)
{
    put(out, "timeLimitSeconds", value.timeLimitSeconds);
    put(out, "allowRetry", value.allowRetry);
    put(out, "retryCooldownSeconds", value.retryCooldownSeconds);
}

void append(json_object* out, const QuestXAvailability& value)
{
    put(out, "availabilityType", value.availabilityType);
    put(out, "availableFrom", value.availableFrom);
    put(out, "availableUntil", value.availableUntil);
    put(out, "expireOnAvailabilityEnd", value.expireOnAvailabilityEnd);
}

void append(json_object* out, const QuestXGroup& value)
{
    put(out, "recommendedPlayers", value.recommendedPlayers);
    put(out, "requiredGroupSize", value.requiredGroupSize);
    put(out, "canShare", value.canShare);
    put(out, "creditPolicy", value.creditPolicy);
    put(out, "creditRadius", value.creditRadius);
    put(out, "requireContribution", value.requireContribution);
}

void append(json_object* out, const QuestXFailure& value)
{
    put(out, "failOnDeath", value.failOnDeath);
    put(out, "failOnGroupLeave", value.failOnGroupLeave);
    put(out, "failOnZoneLeave", value.failOnZoneLeave);
    put(out, "failOnTargetDeath", value.failOnTargetDeath);
    put(out, "failureTargetId", value.failureTargetId);
    put(out, "failureZoneId", value.failureZoneId);
}

void append(json_object* out, const QuestXStep& value)
{
    put(out, "questStepId", value.questStepId);
    put(out, "questStepOrder", value.questStepOrder);
    put(out, "questStepName", value.questStepName);
    put(out, "questStepDescription", value.questStepDescription);
    put(out, "questStepSuccessMsg", value.questStepSuccessMsg);
    put(out, "action", value.action);
    put(out, "itemName", value.itemName);
    put(out, "actionReceiver", value.actionReceiver);
    put(out, "neededItems", value.neededItems);
    put(out, "questStepZoneId", value.questStepZoneId);
    put(out, "questStepArea", value.questStepArea);
    put(out, "objectiveGroup", value.objectiveGroup);
    put(out, "isOptional", value.isOptional);
    put(out, "isHidden", value.isHidden);
    put(out, "isBonus", value.isBonus);
    put(out, "bonusXP", value.bonusXP);
    put(out, "bonusRewardId", value.bonusRewardId);
}

void append(json_object* out, const QuestXRequirement& value)
{
    put(out, "group", value.group);
    put(out, "type", value.type);
    const bool faction = value.type == "FactionMinimum" || value.type == "FactionMaximum";
    put(out, faction ? "factionId" : "questId", value.target);
    put(out, "amount", value.amount);
    put(out, "enabled", value.enabled);
    put(out, "adminComment", value.adminComment);
}

void append(json_object* out, const QuestXReward& value)
{
    put(out, "rewardId", value.rewardId);
    put(out, "order", value.order);
    put(out, "enabled", value.enabled);
    put(out, "adminComment", value.adminComment);
}

void append(json_object* out, const QuestXFactionReward& value)
{
    put(out, "factionId", value.factionId);
    put(out, "reputationChange", value.reputationChange);
    put(out, "enabled", value.enabled);
    put(out, "adminComment", value.adminComment);
}

void append(json_object* out, const QuestXRewards& value)
{
    put(out, "guaranteed", value.guaranteed);
    put(out, "selectable", value.selectable);
    put(out, "factionRewards", value.factionRewards);
}

void append(json_object* out, const QuestXDefinition& value)
{
    put(out, "questId", value.questId);
    put(out, "questName", value.questName);
    put(out, "questDescription", value.questDescription);
    put(out, "shortDescription", value.shortDescription);
    put(out, "successMsg", value.successMsg);
    put(out, "completionDescription", value.completionDescription);
    put(out, "failureMessage", value.failureMessage);
    put(out, "questGiver", value.questGiver);
    put(out, "questZoneId", value.questZoneId);
    put(out, "questOrder", value.questOrder);
    put(out, "questType", value.questType);
    put(out, "questCategory", value.questCategory);
    put(out, "questDifficulty", value.questDifficulty);
    put(out, "questPriority", value.questPriority);
    put(out, "questLevel", value.questLevel);
    put(out, "questXP", value.questXP);
    put(out, "questDevStatus", value.questDevStatus);
    put(out, "restrictedClass", value.restrictedClass);
    put(out, "timelineId", value.timelineId);
    put(out, "questReqId", value.questReqId);
    put(out, "questIconId", value.questIconId);
    put(out, "questImageId", value.questImageId);
    put(out, "journal", value.journal);
    put(out, "repeat", value.repeat);
    put(out, "timing", value.timing);
    put(out, "availability", value.availability);
    put(out, "group", value.group);
    put(out, "failure", value.failure);
    put(out, "steps", value.steps);
    put(out, "requirements", value.requirements);
    put(out, "rewards", value.rewards);
}

void append(json_object* out, const QuestXAdminMetadata& value)
{
    put(out, "isEnabled", value.isEnabled);
    put(out, "createdBy", value.createdBy);
    put(out, "modifiedBy", value.modifiedBy);
    put(out, "modifiedAt", value.modifiedAt);
}

void append(json_object* out, const QuestXAdminListItem& value)
{
    put(out, "questId", value.questId);
    put(out, "questName", value.questName);
    put(out, "questGiver", value.questGiver);
    put(out, "questZoneId", value.questZoneId);
    put(out, "questType", value.questType);
    put(out, "questCategory", value.questCategory);
    put(out, "questDifficulty", value.questDifficulty);
    put(out, "questLevel", value.questLevel);
    put(out, "questVersion", value.questVersion);
    put(out, "questDevStatus", value.questDevStatus);
    put(out, "stepCount", value.stepCount);
    append(out, value.metadata);
}

void append(json_object* out, const QuestXAdminPublication& value)
{
    put(out, "questVersion", value.questVersion);
    put(out, "publishedBy", value.publishedBy);
    put(out, "publishedAt", value.publishedAt);
    put(out, "changeComment", value.changeComment);
}

void append(json_object* out, const QuestXAdminSnapshot& value)
{
    append(out, static_cast<const QuestXAdminPublication&>(value));
    append(out, value.definition);
}

void append(json_object* out, const QuestXAdminQuest& value)
{
    append(out, static_cast<const QuestXAdminSnapshot&>(value));
    append(out, value.metadata);
}

void append(json_object* out, const QuestXAdminFaction& value)
{
    put(out, "factionId", value.factionId);
    put(out, "factionName", value.factionName);
    put(out, "isActive", value.isActive);
}

void append(json_object* out, const QuestXAdminTimeline& value)
{
    put(out, "timelineId", value.timelineId);
    put(out, "timeline", value.timeline);
}

void append(json_object* out, const QuestXAdminDependency& value)
{
    put(out, "questId", value.questId);
    put(out, "group", value.group);
    put(out, "type", value.type);
    put(out, "amount", value.amount);
}

void append(json_object* out, const QuestXAdminTreeItem& value)
{
    put(out, "questId", value.questId);
    put(out, "questName", value.questName);
    put(out, "questLevel", value.questLevel);
    put(out, "questOrder", value.questOrder);
    put(out, "questZoneId", value.questZoneId);
    put(out, "questGiver", value.questGiver);
    put(out, "questType", value.questType);
    put(out, "questCategory", value.questCategory);
    put(out, "questVersion", value.questVersion);
    put(out, "isEnabled", value.isEnabled);
    put(out, "dependencies", value.dependencies);
}

void append(json_object* out, const ExclusiveQuestReward& value)
{
    put(out, "itemId", value.itemId);
    put(out, "questId", value.questId);
}

void append(json_object* out, const QuestXAdminReferenceData& value)
{
    using Strings = std::vector<std::string>;
    put(out, "repeatTypes", Strings{"Never", "Immediate", "Cooldown", "Daily", "Weekly"});
    put(out, "availabilityTypes", Strings{"Always", "FromDate", "UntilDate", "DateRange"});
    put(out, "creditPolicies", Strings{"Individual", "GroupNearby", "GroupZone", "Contribution", "Alliance"});
    put(out, "requirementTypes", Strings{"QuestCompleted", "QuestNotCompleted", "QuestActive",
                                        "QuestInactive", "FactionMinimum", "FactionMaximum"});
    put(out, "factions", value.factions);
    put(out, "timelines", value.timelines);
    put(out, "exclusiveQuestRewards", value.exclusiveQuestRewards);
}

void append(json_object* out, const MobLootItem& item)
{
    put(out, "itemId", item.itemId);
    put(out, "itemName", item.itemName);
    put(out, "itemType", item.itemType);
    put(out, "quality", item.quality);
    put(out, "distribution", item.distribution);
    put(out, "dropChance", item.dropChance);
    put(out, "probabilityMethod", item.probabilityMethod);
    put(out, "minAmount", item.minAmount);
    put(out, "maxAmount", item.maxAmount);
    put(out, "weight", item.weight);
    put(out, "isGuaranteed", item.isGuaranteed);
}

Response finish(Json& out, unsigned status = 200)
{
    put(out.get(), "success", status >= 200 && status < 300);
    return {status, json_object_to_json_string_ext(out.get(), JSON_C_TO_STRING_PLAIN)};
}
} // namespace

Response serialize(const QuestXAdminHistory& history)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "questId", history.questId);
    // The procedure orders newest first. Use the same result for the list and its version.
    put(out.get(), "currentVersion", history.versions.at(0).questVersion);
    put(out.get(), "versions", history.versions);
    return finish(out);
}

Response serialize(const QuestXAdminSnapshot& snapshot)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "quest", snapshot);
    return finish(out);
}

Response serialize(const QuestXAdminQuest& quest)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "quest", quest);
    return finish(out);
}

Response serialize(const QuestXAdminListResponse& list)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "total", list.total);
    put(out.get(), "page", list.page);
    put(out.get(), "pageSize", list.pageSize);
    put(out.get(), "quests", list.quests);
    return finish(out);
}

Response serialize(const QuestXAdminTree& tree)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "quests", tree.quests);
    return finish(out);
}

Response serialize(const LootSystemStatus& data)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "catalogChanged", data.catalogChanged);
    put(out.get(), "profilesChanged", data.profilesChanged);
    put(out.get(), "itemsChanged", data.itemsChanged);
    put(out.get(), "refreshRequired", data.refreshRequired);
    put(out.get(), "runId", data.runId);
    put(out.get(), "issueCount", data.issueCount);
    put(out.get(), "activeMobs", data.activeMobs);
    put(out.get(), "readyMobs", data.readyMobs);
    put(out.get(), "poolEntries", data.poolEntries);
    return finish(out);
}

Response serialize(const MobLootOverview& data)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "mobId", data.mobId);
    put(out.get(), "mobName", data.mobName);
    put(out.get(), "mobLevel", data.mobLevel);
    put(out.get(), "difficulty", data.difficulty);
    put(out.get(), "profileCode", data.profileCode);
    put(out.get(), "overviewStatus", data.overviewStatus);
    put(out.get(), "resolutionStatus", data.resolutionStatus);
    put(out.get(), "hasZoneAliases", data.hasZoneAliases);
    put(out.get(), "configuredEquipmentChance", data.configuredEquipmentChance);
    put(out.get(), "configuredDropCount", data.configuredDropCount);
    put(out.get(), "configuredResourceChance", data.configuredResourceChance);
    put(out.get(), "items", data.items);
    auto response = finish(out);
    response.lootLog = Response::LootLog{data.overviewStatus, data.items.size()};
    return response;
}

Response serialize(const QuestXAdminReferenceData& data)
{
    Json out(encode(data), json_object_put);
    return finish(out);
}

Response error(unsigned status, const char* code, const char* message)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "errorCode", std::string(code));
    put(out.get(), "message", std::string(message));
    return finish(out, status);
}

namespace {
void publicationFields(json_object* out, const SaveResult& result)
{
    put(out, "questId", result.questId);
    put(out, "questVersion", result.version);
    put(out, "created", result.created);
    put(out, "modifiedBy", result.modifiedBy);
    put(out, "modifiedAt", result.modifiedAt);
}

enum class ImpactArray { versions, changes, warnings };

Json impactArray(const std::string& text, ImpactArray kind)
{
    std::unique_ptr<json_tokener, decltype(&json_tokener_free)> parser(json_tokener_new(), json_tokener_free);
    if (!parser) throw std::bad_alloc();
    json_tokener_set_flags(parser.get(), JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    Json array(json_tokener_parse_ex(parser.get(), text.data(), text.size()), json_object_put);
    if (json_tokener_get_error(parser.get()) != json_tokener_success ||
        json_tokener_get_parse_end(parser.get()) != text.size() || !json_object_is_type(array.get(), json_type_array))
        throw std::runtime_error("Invalid impact array");

    for (size_t i = 0; i < json_object_array_length(array.get()); ++i) {
        auto* item = json_object_array_get_idx(array.get(), i);
        if (kind == ImpactArray::warnings) {
            if (!json_object_is_type(item, json_type_string)) throw std::runtime_error("Invalid warning");
            continue;
        }
        // Reject unexpected fields, including any per-character data.
        if (!json_object_is_type(item, json_type_object) ||
            json_object_object_length(item) != (kind == ImpactArray::versions ? 3 : 7))
            throw std::runtime_error("Unexpected impact fields");
        auto require = [&](const char* key, json_type type) {
            auto* value = json_object_object_get(item, key);
            if (!json_object_is_type(value, type) || (type == json_type_int && json_object_get_int64(value) < 0))
                throw std::runtime_error("Invalid impact field");
        };
        if (kind == ImpactArray::versions) {
            require("questVersion", json_type_int);
            require("activeAttemptCount", json_type_int);
        } else {
            require("questStepId", json_type_int);
            require("sourceVersion", json_type_int);
            require("affectedAttemptCount", json_type_int);
            require("changeType", json_type_string);
            require("oldTargetId", json_type_string);
            require("newTargetId", json_type_string);
        }
        const char* name = kind == ImpactArray::versions ? "compatible" : "canPreserveProgress";
        auto* flag = json_object_object_get(item, name);
        if (!json_object_is_type(flag, json_type_boolean)) {
            require(name, json_type_int);
            if (json_object_get_int64(flag) > 1) throw std::runtime_error("Invalid impact flag");
            put(item, name, json_object_get_int64(flag) == 1);
        }
    }
    return array;
}
} // namespace

Response serialize(const SaveResult& result)
{
    Json out(json_object_new_object(), json_object_put);
    publicationFields(out.get(), result);
    return finish(out, result.created ? 201 : 200);
}

Response serialize(const ResetResult& result)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "questId", result.questId);
    put(out.get(), "questVersion", result.questVersion);
    put(out.get(), "scope", result.scope);
    put(out.get(), "activeExcluded", result.activeExcluded);
    put(out.get(), "historyRecords", result.historyRecords);
    if (auto* preview = std::get_if<ResetPreview>(&result.details)) {
        put(out.get(), "currentStatus", preview->currentStatus);
        put(out.get(), "canAbandon", preview->canAbandon);
        put(out.get(), "eligibleCharacters", preview->eligibleCharacters);
        put(out.get(), "dependentQuests", preview->dependentQuests);
        put(out.get(), "canReset", preview->canReset);
        put(out.get(), "reasonCode", preview->reasonCode);
        put(out.get(), "impactToken", preview->impactToken);
    } else {
        const auto& outcome = std::get<ResetOutcome>(result.details);
        put(out.get(), "requestId", outcome.requestId);
        put(out.get(), "resetCharacters", outcome.resetCharacters);
        put(out.get(), "moderatorReset", outcome.moderatorReset);
        put(out.get(), "replayed", outcome.replayed);
    }
    // Reset successes have an exact flat contract. Errors still use the admin envelope.
    return {200, json_object_to_json_string_ext(out.get(), JSON_C_TO_STRING_PLAIN)};
}

Response serialize(const SaveImpact& result)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "questId", result.questId);
    put(out.get(), "currentVersion", result.currentVersion);
    put(out.get(), "proposedVersion", result.proposedVersion);
    put(out.get(), "activeCharacterCount", result.activeCharacterCount);
    put(out.get(), "activeAttemptCount", result.activeAttemptCount);
    put(out.get(), "compatibleAttemptCount", result.compatibleAttemptCount);
    put(out.get(), "incompatibleAttemptCount", result.incompatibleAttemptCount);
    put(out.get(), "affectedProgressCount", result.affectedProgressCount);
    put(out.get(), "canUpdateActive", result.canUpdateActive);
    put(out.get(), "canResetActive", result.canResetActive);
    put(out.get(), "impactToken", result.impactToken);
    json_object_object_add(out.get(), "versions", impactArray(result.versionsJson, ImpactArray::versions).release());
    json_object_object_add(out.get(), "changes", impactArray(result.changesJson, ImpactArray::changes).release());
    json_object_object_add(out.get(), "warnings", impactArray(result.warningsJson, ImpactArray::warnings).release());
    return finish(out);
}

Response serialize(const MigrationResult& result)
{
    Json out(json_object_new_object(), json_object_put);
    publicationFields(out.get(), result.save);
    put(out.get(), "requestId", result.requestId);
    put(out.get(), "migrationPolicy", result.migrationPolicy);
    put(out.get(), "activeAttemptCount", result.activeAttemptCount);
    put(out.get(), "updatedAttemptCount", result.updatedAttemptCount);
    put(out.get(), "resetAttemptCount", result.resetAttemptCount);
    put(out.get(), "unchangedAttemptCount", result.unchangedAttemptCount);
    put(out.get(), "resetObjectiveCount", result.resetObjectiveCount);
    return finish(out);
}

Response enabledResponse(const QuestXAdminQuest& quest)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "questId", quest.definition.questId);
    put(out.get(), "questVersion", quest.questVersion);
    put(out.get(), "isEnabled", quest.metadata.isEnabled);
    return finish(out);
}

Response validationResponse(const std::optional<Issue>& issue, const std::vector<std::string>& warnings)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "valid", !issue);
    auto* errors = json_object_new_array();
    auto* notes = json_object_new_array();
    json_object_object_add(out.get(), "errors", errors);
    json_object_object_add(out.get(), "warnings", notes);
    if (issue) {
        auto* entry = json_object_new_object();
        json_object_array_add(errors, entry);
        put(entry, "code", std::string(issue->code));
        put(entry, "message", issue->message);
    }
    for (const auto& field : warnings) {
        auto* entry = json_object_new_object();
        json_object_array_add(notes, entry);
        put(entry, "code", std::string("FACTION_RUNTIME_UNAVAILABLE"));
        put(entry, "field", field);
        put(entry, "message", std::string("Faction reputation is currently configuration only."));
    }
    return finish(out);
}

Response conflictResponse(std::uint32_t expected, const QuestXAdminQuest* current)
{
    Json out(json_object_new_object(), json_object_put);
    put(out.get(), "errorCode", std::string("QUEST_VERSION_CONFLICT"));
    put(out.get(), "message", std::string("The quest has changed. Reload before saving."));
    put(out.get(), "expectedVersion", expected);
    if (current) {
        put(out.get(), "currentVersion", current->questVersion);
        put(out.get(), "modifiedBy", current->metadata.modifiedBy);
    }
    return finish(out, 409);
}
} // namespace quest_x
