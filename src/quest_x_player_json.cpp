#include "quest_x_player.h"
#include "quest_x_json.h"
#include <map>
#include <stdexcept>
#include <unordered_map>

namespace quest_x::player {
namespace {
void check(bool valid)
{
    if (!valid) throw std::runtime_error("Inconsistent player result");
}
template<typename Fn> void each(json_object* array, Fn fn)
{
    for (size_t i=0; i<json_object_array_length(array); ++i) fn(json_object_array_get_idx(array,i));
}
json_object* single(json_object* array)
{
    check(json_object_array_length(array)==1);
    return json_object_array_get_idx(array,0);
}
void moveFields(json_object* row, const char* name, std::initializer_list<const char*> keys)
{
    auto nested = object();
    for (auto k : keys) {
        copy(nested.get(),row,k);
        json_object_object_del(row,k);
    }
    put(row,name,nested.release());
}
void append(json_object* row, const char* name, json_object* child)
{
    json_object_array_add(get(row,name),json_object_get(child));
}
using Version = std::pair<std::string,int64_t>;
Version version(json_object* row)
{
    return {str(get(row,"questId")),json_object_get_int64(get(row,"questVersion"))};
}
void removeVersion(json_object* row)
{
    json_object_object_del(row,"questId");
    json_object_object_del(row,"questVersion");
}

void definitions(json_object* sets, bool offers)
{
    std::map<Version,json_object*> index;
    each(get(sets,offers?"Q":"D"),[&](auto row) {
        check(index.emplace(version(row),row).second);
        moveFields(row,"rewards",{"questXP"});
        for (auto name : {"guaranteed","selectable","factionRewards"})
            put(get(row,"rewards"),name,json_object_new_array());
        if (offers) return;
        moveFields(row,"journal",{"showInJournal","canAbandon","autoTrack"});
        moveFields(row,"repeat",{"repeatType","repeatCooldownSeconds","resetTimeUTC","resetWeekday"});
        moveFields(row,"timing",{"timeLimitSeconds","allowRetry","retryCooldownSeconds"});
        moveFields(row,"availability",{"availabilityType","availableFrom","availableUntil","expireOnAvailabilityEnd"});
        moveFields(row,"group",{"recommendedPlayers","requiredGroupSize","canShare","creditPolicy",
                                "creditRadius","requireContribution"});
        moveFields(row,"failure",{"failOnDeath","failOnGroupLeave","failOnZoneLeave","failOnTargetDeath",
                                  "failureTargetId","failureZoneId"});
        put(row,"objectives",json_object_new_array());
    });
    each(get(sets,"R"),[&](auto row) {
        auto parent = index.at(version(row));
        auto type = str(get(row,"rewardType"));
        check(type=="Guaranteed" || type=="Selectable");
        removeVersion(row);
        json_object_object_del(row,"rewardType");
        append(get(parent,"rewards"),type=="Guaranteed"?"guaranteed":"selectable",row);
    });
    each(get(sets,"F"),[&](auto row) {
        auto parent = index.at(version(row));
        removeVersion(row);
        append(get(parent,"rewards"),"factionRewards",row);
    });
    if (offers) return;
    std::map<Version,std::map<int,int>> steps;
    each(get(sets,"S"),[&](auto row) {
        auto key = version(row);
        int required = json_object_get_int(get(row,"requiredAmount"));
        check(required>0 && steps[key].emplace(json_object_get_int(get(row,"questStepId")),required).second);
        append(index.at(key),"objectives",row);
        removeVersion(row);
    });
    std::unordered_map<std::string,json_object*> attempts;
    each(get(sets,"A"),[&](auto row) {
        check(index.count(version(row)) && !steps.at(version(row)).empty() && str(get(row,"status"))=="Active");
        check(attempts.emplace(str(get(row,"attemptId")),row).second);
        put(row,"objectives",json_object_new_array());
    });
    each(get(sets,"P"),[&](auto row) {
        auto parent = attempts.at(str(get(row,"attemptId")));
        auto& pending = steps.at(version(parent));
        int id = json_object_get_int(get(row,"questStepId"));
        int required = pending.at(id);
        int amount = json_object_get_int(get(row,"currentAmount"));
        check(required==json_object_get_int(get(row,"requiredAmount")) && amount>=0 && amount<=required);
        pending.erase(id);
        json_object_object_del(row,"attemptId");
        append(parent,"objectives",row);
    });
    check(attempts.size()==index.size());
    for (auto& entry : steps) check(entry.second.empty());
}

void page(json_object* out, json_object* sets, json_object* meta, const Request& r, std::string_view key)
{
    bool completed = std::string_view(r.operation->name)=="GetCompleted";
    auto rows = get(sets,completed?"L":"H");
    auto size = json_object_array_length(rows);
    check(size<=r.pageSize+1);
    put(out,"items",json_object_get(rows));
    put(out,"hasMore",json_object_new_boolean(size>r.pageSize));
    if (size<=r.pageSize) return put(out,"nextCursor",nullptr);
    json_object_array_del_idx(rows,r.pageSize,1);
    auto last = json_object_array_get_idx(rows,r.pageSize-1);
    auto values = own(json_object_new_array());
    auto add = [&](json_object* field, bool date=false) {
        check(field!=nullptr);
        auto s = str(field);
        if (date) { s.at(10)=' '; s.pop_back(); }
        json_object_array_add(values.get(),json_object_new_string(s.c_str()));
    };
    add(get(last,completed?"lastCompletedAt":"finishedAt"),true);
    add(get(last,completed?"questId":"attemptId"));
    add(get(meta,completed?"snapshotRevision":"snapshotHistoryId"));
    if (completed) add(get(meta,"snapshotTime"),true);
    auto payload = encode(values.get());
    auto cursor = payload+"."+signCursor(key,r.cursorScope,payload);
    put(out,"nextCursor",json_object_new_string(cursor.c_str()));
}

Response failure(json_object* meta, const std::string& code)
{
    static const std::map<std::string,unsigned> allowed{
        {"INVALID_REQUEST",400},{"INVALID_CURSOR",400},
        {"QUEST_NOT_FOUND",404},{"ATTEMPT_NOT_FOUND",404},{"REWARD_NOT_FOUND",404},
        {"REVISION_CONFLICT",409},{"SEQUENCE_GAP",409},{"SEQUENCE_CONFLICT",409},
        {"IDEMPOTENCY_CONFLICT",409},{"ATTEMPT_STALE",409},{"OFFER_VERSION_CHANGED",409},
        {"QUEST_ALREADY_ACTIVE",409},{"QUEST_COOLDOWN_ACTIVE",409},{"QUEST_ALREADY_COMPLETED",409},
        {"REWARD_ALREADY_SELECTED",409},{"CURSOR_STALE",409},{"QUEST_DISABLED",422},
        {"QUEST_REQUIREMENTS_MISSING",422},{"QUEST_CANNOT_ABANDON",422},{"QUEST_NOT_AVAILABLE",422},
        {"QUEST_OUTSIDE_AVAILABILITY",422},{"QUEST_RETRY_NOT_ALLOWED",422},{"INVALID_FAILURE_REASON",422},
        {"INVENTORY_INSUFFICIENT",422},{"INVALID_REWARD_SELECTION",422},{"INVALID_SOURCE_TRANSACTION",422},
        {"INVALID_ACTION",422},{"INVALID_TARGET",422},{"INVALID_RECEIVER",422},{"INVALID_QUANTITY",422}
    };
    auto status = allowed.at(code);
    auto out = object();
    put(out.get(),"success",json_object_new_boolean(false));
    put(out.get(),"errorCode",json_object_new_string(code.c_str()));
    put(out.get(),"message",json_object_new_string("Quest command rejected."));
    put(out.get(),"currentRevision",json_object_get(get(meta,"revision")));
    copy(out.get(),meta,"nextSequence");
    bool retry = code=="REVISION_CONFLICT" || code=="SEQUENCE_GAP";
    put(out.get(),"retryable",json_object_new_boolean(retry));
    put(out.get(),"recovery",json_object_new_string(code=="CURSOR_STALE"?"RestartPage":
        code=="SEQUENCE_GAP"?"DeliverPredecessor":retry || code=="ATTEMPT_STALE"?"Bootstrap":"None"));
    return {status,encode(out.get())};
}
} // namespace

Response project(const Request& r, json_object* sets, std::string_view cursorKey)
{
    std::string_view name = r.operation->name;
    const bool availability = name=="GetNPCAvailability";
    auto meta = single(get(sets,availability ? "N" : "M"));
    check(str(get(meta,"characterName"))==r.character);
    auto code = str(get(meta,"resultCode"));
    if (availability) {
        check(str(get(meta,"zoneId"))==r.args.at(2).value());
        // This read has no command metadata (in particular, no nextSequence).
        if (code=="INVALID_REQUEST") return error(400,"INVALID_REQUEST","Invalid QuestX Player request.");
        check(code=="OK");
    } else if (code!="OK") return failure(meta,code);
    if (name=="Bootstrap" || name=="ApplyEvent" || name=="ClaimReward") {
        each(get(sets,"G"),[](auto row) {
            auto kind = str(get(row,"kind"));
            auto status = str(get(row,"status"));
            check(kind=="Guaranteed" || kind=="Choice" || kind=="Bonus" || kind=="XP" ||
                  kind=="Currency" || kind=="Faction");
            check(status=="AwaitingChoice" || status=="PendingDelivery" || status=="Granted" ||
                  status=="DeliveryFailed");
        });
    }
    auto doc = object();
    auto out = doc.get();
    auto attach = [&](const char* name, const char* id) { put(out,name,json_object_get(get(sets,id))); };
    put(out,"success",json_object_new_boolean(true));
    for (auto key : {"serverTime","revision"}) copy(out,meta,key);
    if (r.operation->mutation || name=="Bootstrap") {
        copy(out,meta,"nextSequence");
        copy(out,meta,"nextExpirationAt");
    }
    if (r.operation->mutation) {
        check(get(meta,"commandId") && get(meta,"sequence") && str(get(meta,"commandId"))==r.commandId &&
              str(get(meta,"sequence"))==r.sequence);
        put(out,name=="ApplyEvent"?"eventId":"commandId",json_object_get(get(meta,"commandId")));
        for (auto key : {"previousRevision","sequence","replayed"}) copy(out,meta,key);
    }
    if (name=="Bootstrap" || name=="Start") {
        definitions(sets,false);
        if (name=="Bootstrap") {
            copy(out,meta,"characterName");
            attach("definitions","D"); attach("attempts","A");
            attach("completionFacts","C"); attach("pendingRewards","G");
        } else {
            auto definition = single(get(sets,"D"));
            check(str(get(definition,"questId"))==r.args.at(5).value() &&
                  std::to_string(json_object_get_int64(get(definition,"questVersion")))==r.args.at(6).value());
            put(out,"definition",json_object_get(definition));
            put(out,"attempt",json_object_get(single(get(sets,"A"))));
        }
        attach("expiredAttempts","X"); attach("cooldowns","T");
    } else if (availability) {
        copy(out,meta,"zoneId");
        copy(out,meta,"nextRefreshAt");
        attach("questGivers","V");
    } else if (name=="GetForQuestGiver") {
        definitions(sets,true);
        put(out,"questGiver",json_object_new_string(r.args.at(2).value().c_str()));
        put(out,"zoneId",json_object_new_string(r.args.at(3).value().c_str()));
        attach("quests","Q");
    } else if (r.pageSize) {
        page(out,sets,meta,r,cursorKey);
    } else if (name=="ClaimReward") {
        attach("rewardChanges","G");
    } else {
        attach("attemptChanges","X"); attach("cooldowns","T");
        if (name=="ApplyEvent") {
            auto outcome = str(get(meta,"outcome"));
            check(outcome=="Applied" || outcome=="NoMatch");
            copy(out,meta,"outcome");
            attach("objectiveChanges","O"); attach("completionChanges","C");
            attach("rewardChanges","G"); attach("ignoredCandidates","I");
        }
    }
    return {200,encode(out)};
}
}
