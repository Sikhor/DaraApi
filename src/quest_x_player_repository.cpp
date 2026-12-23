#include "quest_x_player.h"
#include <cppconn/resultset_metadata.h>
#include <charconv>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace quest_x::player {
namespace {
// Explicit projection prevents additional database columns leaking into the journal.
// s=text, t=UTC datetime, b=boolean, i/u=32-bit, l/L=signed/unsigned decimal string,
// d=double, a=string array, g=group number array. '?' permits SQL NULL.
const std::unordered_map<char,const char*> schemas{
    {'M',"ResultCode:s CharacterName:s ServerTime:t PreviousRevision:L Revision:L NextSequence:L "
         "CommandId:s? Sequence:L? Replayed:b Outcome:s NextExpirationAt:t? SnapshotRevision:L? "
         "SnapshotHistoryId:L? SnapshotTime:t?"},
    {'N',"ResultCode:s CharacterName:s ZoneId:s ServerTime:t Revision:L NextRefreshAt:t?"},
    {'V',"QuestGiver:s AvailableCount:u RepeatableCount:u MinQuestLevel:i? MinRepeatableLevel:i?"},
    {'D',"QuestId:s QuestVersion:u QuestName:s QuestType:s QuestCategory:s QuestLevel:i QuestDifficulty:s "
         "QuestPriority:i QuestOrder:i? QuestGiver:s QuestZoneId:s TimelineId:s? RestrictedClass:s "
         "QuestDescription:s ShortDescription:s SuccessMsg:s CompletionDescription:s FailureMessage:s QuestXP:i "
         "ShowInJournal:b CanAbandon:b AutoTrack:b RepeatType:s RepeatCooldownSeconds:u ResetTimeUTC:s "
         "ResetWeekday:u TimeLimitSeconds:u AllowRetry:b RetryCooldownSeconds:u AvailabilityType:s "
         "AvailableFrom:t? AvailableUntil:t? ExpireOnAvailabilityEnd:b RecommendedPlayers:u RequiredGroupSize:u "
         "CanShare:b CreditPolicy:s CreditRadius:d RequireContribution:b FailOnDeath:b FailOnGroupLeave:b "
         "FailOnZoneLeave:b FailOnTargetDeath:b FailureTargetId:s FailureZoneId:s QuestImageId:s"},
    {'S',"QuestId:s QuestVersion:u QuestStepId:i Stage:i ObjectiveGroup:u QuestStepName:s QuestStepDescription:s "
         "QuestStepSuccessMsg:s Action:s TargetId:s ReceiverId:s ZoneId:s AreaId:s RequiredAmount:i "
         "IsOptional:b IsBonus:b IsHidden:b BonusXP:u BonusRewardId:s"},
    {'A',"AttemptId:L QuestId:s QuestVersion:u Status:s AcceptedAt:t UpdatedAt:t ExpiresAt:t? ActiveStage:i?"},
    {'P',"AttemptId:L QuestStepId:i ObjectiveStatus:s RequiredAmount:i CurrentAmount:i ActivationRevision:L? CompletedAt:t?"},
    {'R',"QuestId:s QuestVersion:u RewardType:s RewardId:s RewardOrder:u"},
    {'F',"QuestId:s QuestVersion:u FactionId:s ReputationChange:l"},
    {'C',"QuestId:s CompletionCount:L LastCompletedAt:t"},
    {'T',"QuestId:s AttemptId:L Reason:s AvailableAt:t?"},
    {'O',"AttemptId:L QuestId:s QuestVersion:u QuestStepId:i PreviousAmount:i CurrentAmount:i RequiredAmount:i "
         "PreviousStatus:s ObjectiveStatus:s ActivationRevision:L? CompletedAt:t?"},
    {'X',"AttemptId:L QuestId:s QuestVersion:u Status:s ActiveStage:i? UpdatedAt:t FinishedAt:t? ExpiresAt:t? "
         "FailureReason:s? RepeatAvailableAt:t?"},
    {'G',"GrantId:s AttemptId:L QuestId:s QuestVersion:u GrantKind:s RewardId:s Amount:l GrantStatus:s ChoiceIds:a"},
    {'I',"AttemptId:L QuestStepId:i ReasonCode:s"},
    {'Q',"QuestId:s QuestVersion:u QuestName:s QuestType:s QuestCategory:s QuestLevel:i ShortDescription:s "
         "Status:s CanStart:b ReasonCode:s RepeatAvailableAt:t? MissingRequirementGroups:g QuestXP:i QuestImageId:s"},
    {'L',"QuestId:s QuestName:s QuestVersion:u QuestType:s QuestCategory:s ZoneId:s FirstCompletedAt:t "
         "LastCompletedAt:t CompletionCount:L RepeatType:s RepeatAvailable:b RepeatAvailableAt:t? ActiveAttemptId:L?"},
    {'H',"AttemptId:L QuestId:s QuestName:s QuestVersion:u QuestType:s ZoneId:s Result:s AcceptedAt:t FinishedAt:t "
         "FailureReason:s?"}
};

struct Column {
    unsigned index;
    std::string key;
    char type;
    bool nullable;
};
std::vector<Column> columns(sql::ResultSet& set, char id)
{
    auto* meta = set.getMetaData();
    std::unordered_map<std::string,unsigned> labels;
    for (unsigned i=1; i<=meta->getColumnCount(); ++i)
        if (!labels.emplace(meta->getColumnLabel(i).asStdString(),i).second)
            throw std::runtime_error("Ambiguous player column");
    std::vector<Column> result;
    std::istringstream spec(schemas.at(id));
    for (std::string field; spec >> field;) {
        auto sep = field.find(':');
        auto key = field.substr(0,sep);
        // MySQL column indices start at 1. Older D and Q sets omit the banner.
        unsigned index = key=="QuestImageId" && !labels.count(key) ? 0 : labels.at(key);
        key[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[0])));
        if (key=="objectiveStatus" || key=="grantStatus") key="status";
        if (key=="grantKind") key="kind";
        if (key=="rewardOrder") key="order";
        if (key=="questStepName") key="name";
        if (key=="questStepDescription") key="description";
        if (key=="questStepSuccessMsg") key="successMsg";
        result.push_back({index,key,field[sep+1],field.back()=='?'});
    }
    return result;
}

template<class T> T integer(const std::string& value)
{
    T n;
    auto end = value.data()+value.size();
    auto parsed = std::from_chars(value.data(),end,n);
    if (parsed.ec!=std::errc{} || parsed.ptr!=end) throw std::runtime_error("Invalid player integer");
    return n;
}

json_object* value(sql::ResultSet& set, const Column& col)
{
    if (!col.index || set.isNull(col.index)) {
        if (col.nullable) return nullptr;
        if (col.key=="questType" || col.key=="questImageId") return json_object_new_string("");
        throw std::runtime_error("Unexpected player NULL");
    }
    auto s = set.getString(col.index).asStdString();
    switch (col.type) {
    case 'i': return json_object_new_int(integer<int32_t>(s));
    case 'u': return json_object_new_int64(integer<uint32_t>(s));
    case 'L': s=std::to_string(integer<uint64_t>(s)); break;
    case 'l': s=std::to_string(integer<int64_t>(s)); break;
    case 'b':
        if (s!="0" && s!="1") throw std::runtime_error("Invalid player boolean");
        return json_object_new_boolean(s=="1");
    case 'd': {
        auto n = set.getDouble(col.index);
        if (!std::isfinite(n)) throw std::runtime_error("Invalid player number");
        return json_object_new_double(n);
    }
    case 't':
        if (s.size()==19) s+=".000000";
        s.at(10)='T';
        s+='Z';
        if (!timestamp(s)) throw std::runtime_error("Invalid player date");
        break;
    case 'a':
    case 'g': {
        auto list = parseJson(s);
        if (!json_object_is_type(list.get(),json_type_array)) throw std::runtime_error("Invalid player array");
        for (size_t i=0; i<json_object_array_length(list.get()); ++i) {
            auto item = json_object_array_get_idx(list.get(),i);
            if (col.type=='a' ? !json_object_is_type(item,json_type_string) :
                (!json_object_is_type(item,json_type_int) || json_object_get_int64(item)<0 ||
                 json_object_get_int64(item)>UINT32_MAX)) throw std::runtime_error("Invalid player array element");
        }
        return list.release();
    }
    }
    return json_object_new_string_len(s.data(),s.size());
}

// Connector/C++ 1.x only drains multiple sets on regular statements. Encode every
// parameter as a UTF-8 hex literal, independent of SQL mode and connection escaping.
// Only the static operation table supplies identifiers. No session variables.
std::string call(const Request& request)
{
    std::string sql = std::string("CALL sp_QuestXPlayer") + request.operation->name + "(";
    constexpr char hex[] = "0123456789ABCDEF";
    for (const auto& arg : request.args) {
        if (!arg) sql += "NULL";
        else {
            sql += "CONVERT(X'";
            for (unsigned char c : *arg) {
                sql += hex[c>>4];
                sql += hex[c&15];
            }
            sql += "' USING utf8mb4)";
        }
        sql += ',';
    }
    sql.back()=')';
    return sql;
}
} // namespace

Response execute(sql::Statement& statement, const Request& request, std::string_view cursorKey)
{
    auto sets = object();
    auto expected = request.operation->sets;
    bool rows = statement.execute(call(request));
    while (rows || statement.getUpdateCount()!=static_cast<uint64_t>(-1)) {
        if (rows) {
            std::unique_ptr<sql::ResultSet> set(statement.getResultSet());
            if (!*expected) throw std::runtime_error("Extra player result set");
            char key[] = {*expected++,0};
            const auto schema = columns(*set,key[0]);
            auto array = json_object_new_array();
            put(sets.get(),key,array);
            while (set->next()) {
                auto row = object();
                for (auto& col : schema) put(row.get(),col.key.c_str(),value(*set,col));
                json_object_array_add(array,row.release());
            }
        }
        rows = statement.getMoreResults();
    }
    if (*expected) throw std::runtime_error("Missing player result set");
    return project(request,sets.get(),cursorKey);
}
}
