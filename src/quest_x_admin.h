#pragma once

#include "quest_x.h"
#include <variant>

namespace quest_x {
struct QuestXAdminMetadata {
    bool isEnabled{};
    std::optional<std::string> createdBy{};
    std::optional<std::string> modifiedBy{};
    std::optional<std::string> modifiedAt{};
};

struct QuestXAdminListItem {
    std::string questId{};
    std::string questName{};
    std::string questGiver{};
    std::string questZoneId{};
    std::string questType{};
    std::string questCategory{};
    std::string questDifficulty{};
    std::int32_t questLevel{};
    std::uint32_t questVersion{};
    std::string questDevStatus{};
    std::int64_t stepCount{};
    QuestXAdminMetadata metadata{};
};

struct QuestXAdminDependency {
    std::string questId{};
    std::uint32_t group{};
    std::string type{};
    std::int64_t amount{};
};

struct QuestXAdminTreeItem {
    std::string questId{};
    std::string questName{};
    std::int32_t questLevel{};
    std::optional<std::int32_t> questOrder{};
    std::string questZoneId{};
    std::string questGiver{};
    std::string questType{};
    std::string questCategory{};
    std::uint32_t questVersion{};
    bool isEnabled{};
    std::vector<QuestXAdminDependency> dependencies{};
};

struct QuestXAdminTree {
    std::vector<QuestXAdminTreeItem> quests{};
};

struct QuestXAdminPublication {
    std::uint32_t questVersion{};
    std::optional<std::string> publishedBy{};
    std::optional<std::string> publishedAt{};
    std::optional<std::string> changeComment{};
};

struct QuestXAdminSnapshot : QuestXAdminPublication {
    QuestXDefinition definition{};
};

struct QuestXAdminQuest : QuestXAdminSnapshot {
    QuestXAdminMetadata metadata{};
};

struct QuestXAdminHistory {
    std::string questId;
    std::vector<QuestXAdminPublication> versions;
};

struct QuestXAdminFaction {
    std::string factionId{};
    std::string factionName{};
    bool isActive{};
};

struct QuestXAdminTimeline {
    std::string timelineId{};
    std::string timeline{};
};

struct ExclusiveQuestReward {
    std::string itemId;
    std::string questId;
};

struct QuestXAdminReferenceData {
    std::vector<QuestXAdminFaction> factions{};
    std::vector<QuestXAdminTimeline> timelines{};
    std::vector<ExclusiveQuestReward> exclusiveQuestRewards{};
};

struct QuestXAdminListRequest {
    std::optional<std::string> search, zoneId, questGiver, category;
    std::optional<bool> enabled;
    int page = 1;
    int pageSize = 50;
};

struct QuestXAdminListResponse {
    std::int64_t total = 0;
    int page = 1;
    int pageSize = 50;
    std::vector<QuestXAdminListItem> quests;
};

struct GetQuest { std::string questId; };
struct GetVersions { std::string questId; };
struct GetVersion { std::string questId; int version; };
struct GetQuestTree {};
struct GetReferenceData {};
enum class LootOperation { status, refresh };
struct LootSystemStatus {
    bool catalogChanged, profilesChanged, itemsChanged, refreshRequired;
    std::int64_t runId, issueCount, activeMobs, readyMobs, poolEntries;
};

struct GetMobLootOverview { std::string mobId; };

// Preserve the database's decimal representation through JSON serialization.
struct LootDecimal { std::string text; };
struct MobLootItem {
    std::string itemId;
    std::optional<std::string> itemName, itemType, quality, distribution;
    std::optional<LootDecimal> dropChance;
    std::optional<std::string> probabilityMethod;
    std::optional<std::int64_t> minAmount, maxAmount;
    std::optional<LootDecimal> weight;
    bool isGuaranteed;
};

struct MobLootOverview {
    std::string mobId;
    std::optional<std::string> mobName;
    std::optional<std::int64_t> mobLevel;
    std::optional<std::string> difficulty, profileCode;
    std::string overviewStatus;
    std::optional<std::string> resolutionStatus;
    std::optional<bool> hasZoneAliases;
    std::optional<LootDecimal> configuredEquipmentChance, configuredResourceChance;
    std::optional<std::int64_t> configuredDropCount;
    std::vector<MobLootItem> items;
};

struct QuestPayload {
    std::string json;
    std::string questId;
    std::vector<std::string> factionWarnings;
};
struct ValidateQuest { QuestPayload quest; };
struct ResetOptions {
    std::string impactToken, requestId, confirmation;
};
struct QuestReset {
    std::string questId, scope, moderator;
    std::optional<ResetOptions> options;
};
struct ResetPreview {
    std::string currentStatus;
    bool canAbandon;
    std::int64_t eligibleCharacters, dependentQuests;
    bool canReset;
    std::string reasonCode, impactToken;
};
struct ResetOutcome {
    std::string requestId;
    std::int64_t resetCharacters;
    bool moderatorReset, replayed;
};
struct ResetResult {
    std::string questId, scope;
    std::int64_t questVersion, activeExcluded, historyRecords;
    std::variant<ResetPreview, ResetOutcome> details;
};
inline bool resetTokenValid(const std::string& token)
{
    return token.size() == 64 && token.find_first_not_of("0123456789abcdef") == std::string::npos;
}
struct PreviewSaveImpact {};
struct MigrationOptions {
    std::string policy, changedTargetProgress, impactToken, requestId;
};
struct SaveQuest {
    QuestPayload quest;
    std::uint32_t expectedVersion;
    std::optional<std::string> changeComment;
    std::variant<std::monostate, PreviewSaveImpact, MigrationOptions> operation{};
};
struct SetEnabled { std::string questId; bool enabled; };
struct SaveResult {
    std::string questId;
    std::uint32_t version;
    bool created;
    std::string modifiedBy, modifiedAt;
};
struct SaveImpact {
    std::string questId;
    std::uint32_t currentVersion, proposedVersion;
    std::int64_t activeCharacterCount, activeAttemptCount, compatibleAttemptCount,
                 incompatibleAttemptCount, affectedProgressCount;
    bool canUpdateActive, canResetActive;
    std::string impactToken, versionsJson, changesJson, warningsJson;
};
struct MigrationResult {
    SaveResult save;
    std::string requestId, migrationPolicy;
    std::int64_t activeAttemptCount, updatedAttemptCount, resetAttemptCount,
                 unchangedAttemptCount, resetObjectiveCount;
};
struct Issue { const char* code; std::string message; };
using Query = std::variant<QuestXAdminListRequest, GetQuest, GetQuestTree, GetReferenceData, GetMobLootOverview, GetVersions, GetVersion,
                           ValidateQuest, SaveQuest, SetEnabled, QuestReset>;

struct Response {
    unsigned status;
    std::string body;
    struct LootLog {
        std::string overviewStatus;
        std::size_t items;
    };
    std::optional<LootLog> lootLog{};
};
} // namespace quest_x
