#include "quest_x_player.h"
#include <stdexcept>

using namespace quest_x::player;

void check(bool valid)
{
    if (!valid) throw std::runtime_error("QuestX Player contract failed");
}

int main()
{
    check(!route("/api/QuestXAdmin/Bootstrap"));
    check(!route("/api/QuestXPlayer/Bootstrap/"));
    check(!route("/api/QuestXPlayer/Unknown"));
    auto bootstrap = route("/api/QuestXPlayer/Bootstrap");
    check(bootstrap && !bootstrap->mutation);
    auto body = parse(*bootstrap, R"({"characterName":"Commander"})", "world-1", "key");
    auto& request = std::get<Request>(body);
    check(request.args.size() == 2 && request.args[0]=="Commander" && request.args[1]=="world-1");
    for (auto invalid : {R"({"characterName":"A","characterName":"B"})",
                         R"({"characterName":"A","serverId":"B"})",
                         R"({"characterName":"A","sessionId":"B"})",
                         R"({"characterName":"  "})", R"({"characterName":42})", "null", "{}"}) {
        check(std::get<quest_x::Response>(parse(*bootstrap,invalid,"world-1","key")).status == 400);
    }
    check(timestamp("2024-02-29T23:59:59.999999Z"));
    check(!timestamp("2025-02-29T23:59:59.999999Z"));
    check(!timestamp("2024-02-29T23:59:59.999999+01:00"));
    auto history = route("/api/QuestXPlayer/GetHistory");
    check(std::get<Request>(parse(*history,R"({"characterName":"A"})","world-1","key")).pageSize==50);
    check(std::get<quest_x::Response>(parse(*history,R"({"characterName":"A","pageSize":101})",
                                           "world-1","key")).status==400);
    check(signCursor("key","A","page")!=signCursor("key","B","page"));
}
