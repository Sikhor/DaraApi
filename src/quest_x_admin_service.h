#pragma once
#include "quest_x_admin.h"
namespace sql { class Statement; class SQLException; }
namespace quest_x {
struct VersionConflict {};
Response execute(sql::Statement&, const Query&, const std::string& actor);
Response databaseError(const sql::SQLException&);
Response readConflict(sql::Statement&, const SaveQuest&);
Response internalError();
}
