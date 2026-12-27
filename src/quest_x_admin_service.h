#pragma once
#include "quest_x_admin.h"
namespace sql { class Statement; class SQLException; }
namespace quest_x {
struct VersionConflict {};
struct ValidationFailure { Response response; };
Response execute(sql::Statement&, const Query&, const std::string& actor);
Response executeLootSystem(sql::Statement&, LootOperation);
Response lootSystemFailure(LootOperation, unsigned status);
Response lootSystemError(LootOperation, const sql::SQLException&);
Response databaseError(const sql::SQLException&);
Response readConflict(sql::Statement&, const SaveQuest&);
Response internalError();
}
