#pragma once
#include "quest_x_admin.h"

namespace quest_x {
Response serialize(const QuestXAdminQuest& quest);
Response serialize(const QuestXAdminListResponse& list);
Response serialize(const QuestXAdminReferenceData& data);
Response error(unsigned status, const char* code, const char* message);
}
