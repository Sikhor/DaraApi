#pragma once
#include "quest_x_admin.h"

namespace quest_x {
Response serialize(const QuestXAdminHistory& history);
Response serialize(const QuestXAdminSnapshot& snapshot);
Response serialize(const QuestXAdminQuest& quest);
Response serialize(const QuestXAdminListResponse& list);
Response serialize(const QuestXAdminTree& tree);
Response serialize(const LootSystemStatus&);
Response serialize(const MobLootOverview&);
Response serialize(const QuestXAdminReferenceData& data);
Response error(unsigned status, const char* code, const char* message);
Response serialize(const ResetResult&);
Response serialize(const SaveResult&);
Response serialize(const SaveImpact&);
Response serialize(const MigrationResult&);
Response enabledResponse(const QuestXAdminQuest&);
Response validationResponse(const std::optional<Issue>&, const std::vector<std::string>& warnings);
Response conflictResponse(std::uint32_t expected, const QuestXAdminQuest* current);
}
