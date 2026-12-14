#pragma once
#include "quest_x_admin.h"
namespace sql { class Statement; }

namespace quest_x {
QuestXAdminListResponse read(sql::Statement&, const QuestXAdminListRequest&);
QuestXAdminQuest read(sql::Statement&, const GetQuest&);
QuestXAdminReferenceData read(sql::Statement&, const GetReferenceData&);
}
