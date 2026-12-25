#pragma once
#include "quest_x_admin.h"
namespace sql { class Statement; }

namespace quest_x {
QuestXAdminListResponse read(sql::Statement&, const QuestXAdminListRequest&);
QuestXAdminTree read(sql::Statement&, const GetQuestTree&);
QuestXAdminHistory read(sql::Statement&, const GetVersions&);
std::optional<QuestXAdminSnapshot> read(sql::Statement&, const GetVersion&);
QuestXAdminQuest read(sql::Statement&, const GetQuest&);
LootSystemStatus callLootSystem(sql::Statement&, LootOperation);
MobLootOverview read(sql::Statement&, const GetMobLootOverview&);
QuestXAdminReferenceData read(sql::Statement&, const GetReferenceData&);
std::optional<std::string> validate(sql::Statement&, const ValidateQuest&);
void clearReset(sql::Statement&);
ResetResult read(sql::Statement&, const QuestReset&);
SaveImpact preview(sql::Statement&, const SaveQuest&, const std::string& actor);
MigrationResult migrate(sql::Statement&, const SaveQuest&, const std::string& actor);
SaveResult save(sql::Statement&, const SaveQuest&, const std::string& actor);
QuestXAdminQuest setEnabled(sql::Statement&, const SetEnabled&, const std::string& actor);
}
