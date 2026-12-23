#include "quest_x_admin_controller.h"
#include "quest_x_json.h"
#include <stdexcept>

using namespace quest_x;

void check(bool condition)
{
    if (!condition) throw std::runtime_error("QuestXAdmin assertion failed");
}

int main()
{
    check(std::holds_alternative<std::monostate>(route("/QuestGetOpen", false)));
    const auto savePath = "/api/QuestXAdmin/SaveQuest";
    check(writePath(savePath));
    check(writePath(previewPath) && writePath(migrationPath));
    const std::string draft = R"({"quest":{"questId":"Q","moderator":"Fake","questVersion":1},"expectedVersion":3)";
    const auto preview = std::get<SaveQuest>(std::get<Query>(parseWrite(previewPath, draft + "}")));
    check(std::holds_alternative<PreviewSaveImpact>(preview.operation));
    check(preview.quest.json == R"({"questId":"Q"})");
    const auto publication = draft + R"(,"migrationPolicy":"UpdateActive","impactToken":"abc:123",)"
        R"("requestId":"01234567-89ab-cdef-0123-456789abcdef"})";
    const auto migration = std::get<SaveQuest>(std::get<Query>(parseWrite(migrationPath, publication)));
    check(migration.quest.json == preview.quest.json && !migration.changeComment);
    const auto& options = std::get<MigrationOptions>(migration.operation);
    check(options.changedTargetProgress == "Reset" && options.policy == "UpdateActive");
    check(options.impactToken == "abc:123" && options.requestId == "01234567-89ab-cdef-0123-456789abcdef");
    check(std::get<Response>(parseWrite(migrationPath, publication.substr(0, publication.size()-1) +
        R"(,"migrationPolicy":"ResetActive"})")).status == 400);
    for (auto invalid : {R"([{"questVersion":1,"activeAttemptCount":1,"compatible":2}])",
                         R"([{"questVersion":1,"activeAttemptCount":1,"compatible":1,"characterName":"X"}])"}) {
        SaveImpact result{};
        result.versionsJson = invalid;
        result.changesJson = result.warningsJson = "[]";
        bool rejected = false;
        try { serialize(result); } catch (const std::runtime_error&) { rejected = true; }
        check(rejected);
    }
    check(!writePath("/api/QuestXAdmin/GetVersion"));
    for (auto version : {"null", "true", "-1", "4294967296", "1.5", R"("2")"}) {
        const auto body = std::string(R"({"quest":{},"expectedVersion":)") + version + "}";
        check(std::get<Response>(parseWrite(savePath, body)).status == 400);
    }
    const auto save = std::get<SaveQuest>(std::get<Query>(parseWrite(savePath,
        R"({"quest":{"questId":"Q","modifiedBy":"Fake","questVersion":1,"changeComment":"Fake"},"expectedVersion":0})")));
    check(save.quest.json == R"({"questId":"Q"})" && !save.changeComment);
    check(std::get<Response>(parseWrite(savePath, "{} garbage")).status == 400);
    check(std::get<Response>(parseWrite("/api/QuestXAdmin/SetEnabled",
        R"({"questId":"Q","isEnabled":"false"})")).status == 400);
    auto list = std::get<QuestXAdminListRequest>(std::get<Query>(
        route("/api/QuestXAdmin/GetQuests?search=A%2BB+C&enabled=false&pageSize=200", true)));
    check(list.search == "A+B C" && list.enabled == false && list.pageSize == 200);
    check(!list.zoneId && list.page == 1);
    for (auto param : {"search=%", "search=%GG", "search=%C0%80", "search=%00", "page=2147483648",
                       "page=-1", "pageSize=0", "enabled=1", "page=1&page=2", "unknown=a"}) {
        check(std::get<Response>(route(std::string("/api/QuestXAdmin/GetQuests?") + param, true)).status == 400);
    }
    const std::string treePath = "/api/QuestXAdmin/GetQuestTree";
    check(std::holds_alternative<GetQuestTree>(std::get<Query>(route(treePath, true))));
    check(std::get<Response>(route(treePath, false)).status == 405);
    check(std::get<Response>(route(treePath + "?page=1", true)).status == 400);
    QuestXAdminTree tree;
    check(serialize(tree).body.find(R"("quests":[])") != std::string::npos);
    auto& node = tree.quests.emplace_back();
    node.dependencies.push_back({"Missing", 0, "QuestCompleted", INT64_MIN});
    const auto treeJson = serialize(tree).body;
    check(treeJson.find(R"("questOrder":null)") != std::string::npos);
    check(treeJson.find(R"("amount":-9223372036854775808)") != std::string::npos);

    const std::string versionPath = "/api/QuestXAdmin/GetVersion?questId=Old%20Quest";
    auto version = std::get<GetVersion>(std::get<Query>(route(versionPath + "&version=2", true)));
    check(version.questId == "Old Quest" && version.version == 2);
    for (auto suffix : {"", "&version=", "&version=0", "&version=-1", "&version=1.5",
                        "&version=2147483648", "&version=1&version=2", "&version=1&other=1"}) {
        check(std::get<Response>(route(versionPath + suffix, true)).status == 400);
    }
    check(std::get<Response>(route("/api/QuestXAdmin/GetVersions?questId=A&version=1", true)).status == 400);
    check(std::get<Response>(route(versionPath, false)).status == 405);
    QuestXAdminSnapshot snapshot;
    auto historical = serialize(snapshot).body;
    check(historical.find(R"("publishedBy":null)") != std::string::npos);
    check(historical.find(R"("changeComment":null)") != std::string::npos);
    for (auto field : {"isEnabled", "createdBy", "modifiedBy", "modifiedAt"}) {
        check(historical.find(field) == std::string::npos);
    }
    QuestXAdminQuest quest;
    quest.definition.requirements.push_back({1, "QuestCompleted", "Prior", 1, true, ""});
    auto json = serialize(quest).body;
    for (auto field : {R"("questId":"Prior")", R"("questOrder":null)", R"("modifiedBy":null)",
                       R"("isEnabled":false)", R"("guaranteed":[])", R"("questXP":0)"}) {
        check(json.find(field) != std::string::npos);
    }
    check(json.find("factionId") == std::string::npos);
    quest.definition.requirements.front().amount = INT64_MAX;
    quest.definition.rewards.factionRewards.push_back({"Faction", INT64_MIN, false, ""});
    json = serialize(quest).body;
    check(json.find(R"("amount":9223372036854775807)") != std::string::npos);
    check(json.find(R"("reputationChange":-9223372036854775808)") != std::string::npos);
}
