#pragma once
#include "quest_x_admin.h"
namespace sql { class Statement; class SQLException; }
namespace quest_x {
Response execute(sql::Statement&, const Query&);
Response databaseError(const sql::SQLException&);
Response internalError();
}
