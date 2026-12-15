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

struct QuestXAdminReferenceData {
    std::vector<QuestXAdminFaction> factions{};
    std::vector<QuestXAdminTimeline> timelines{};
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
struct QuestPayload {
    std::string json;
    std::string questId;
    std::vector<std::string> factionWarnings;
};
struct ValidateQuest { QuestPayload quest; };
struct SaveQuest {
    QuestPayload quest;
    std::uint32_t expectedVersion;
    std::optional<std::string> changeComment;
};
struct SetEnabled { std::string questId; bool enabled; };
struct SaveResult {
    std::string questId;
    std::uint32_t version;
    bool created;
    std::string modifiedBy, modifiedAt;
};
struct Issue { const char* code; const char* message; };
using Query = std::variant<QuestXAdminListRequest, GetQuest, GetQuestTree, GetReferenceData, GetVersions, GetVersion,
                           ValidateQuest, SaveQuest, SetEnabled>;

struct Response {
    unsigned status;
    std::string body;
};
} // namespace quest_x
