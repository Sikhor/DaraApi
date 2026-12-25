#pragma once
#include "quest_x_admin.h"
#include <string_view>

namespace quest_x {
inline constexpr char resetPreviewPath[] = "/api/QuestXAdmin/PreviewQuestReset";
inline constexpr char resetPath[] = "/api/QuestXAdmin/ResetQuestProgress";
inline constexpr char previewPath[] = "/api/QuestXAdmin/PreviewSaveImpact";
inline constexpr char migrationPath[] = "/api/QuestXAdmin/SaveQuestWithMigration";
inline constexpr char refreshPath[] = "/api/QuestXAdmin/AdminRefreshLootSystem";
inline constexpr char statusPath[] = "/api/QuestXAdmin/GetLootSystemStatus";
using Route = std::variant<std::monostate, Query, LootOperation, Response>;
bool writePath(std::string_view path);
Route parseWrite(std::string_view path, const std::string& body, const std::string& moderator = {});
Route route(std::string_view target, bool get);
}
