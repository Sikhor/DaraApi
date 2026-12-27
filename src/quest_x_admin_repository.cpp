#include "quest_x_admin_repository.h"
#include <array>
#include <algorithm>
#include <cppconn/resultset_metadata.h>
#include <charconv>
#include <exception>
#include <functional>
#include <cppconn/connection.h>
#include <cppconn/datatype.h>
#include <cppconn/prepared_statement.h>
#include <cppconn/resultset.h>
#include <memory>
#include <stdexcept>
#include <unordered_map>

namespace quest_x {
namespace {
std::string stringValue(sql::ResultSet& row, const char* column)
{
    return row.isNull(column) ? "" : row.getString(column).asStdString();
}

std::string timestamp(sql::ResultSet& row, const char* column)
{
    auto value = stringValue(row, column);
    value.at(10) = 'T';
    if (value.substr(19) == ".000000") value.resize(19);
    return value + 'Z';
}

QuestXJournal readJournal(sql::ResultSet& row)
{
    QuestXJournal value;
    value.showInJournal = row.getBoolean("ShowInJournal");
    value.canAbandon = row.getBoolean("CanAbandon");
    value.autoTrack = row.getBoolean("AutoTrack");
    return value;
}

QuestXRepeat readRepeat(sql::ResultSet& row)
{
    QuestXRepeat value;
    value.repeatType = stringValue(row, "RepeatType");
    value.repeatCooldownSeconds = row.getUInt("RepeatCooldownSeconds");
    value.resetTimeUTC = stringValue(row, "ResetTimeUTC");
    value.resetWeekday = row.getUInt("ResetWeekday");
    return value;
}

QuestXTiming readTiming(sql::ResultSet& row)
{
    QuestXTiming value;
    value.timeLimitSeconds = row.getUInt("TimeLimitSeconds");
    value.allowRetry = row.getBoolean("AllowRetry");
    value.retryCooldownSeconds = row.getUInt("RetryCooldownSeconds");
    return value;
}

QuestXAvailability readAvailability(sql::ResultSet& row)
{
    QuestXAvailability value;
    value.availabilityType = stringValue(row, "AvailabilityType");
    if (!row.isNull("AvailableFrom")) {
        value.availableFrom = timestamp(row, "AvailableFrom");
    }
    if (!row.isNull("AvailableUntil")) {
        value.availableUntil = timestamp(row, "AvailableUntil");
    }
    value.expireOnAvailabilityEnd = row.getBoolean("ExpireOnAvailabilityEnd");
    return value;
}

QuestXGroup readGroup(sql::ResultSet& row)
{
    QuestXGroup value;
    value.recommendedPlayers = row.getUInt("RecommendedPlayers");
    value.requiredGroupSize = row.getUInt("RequiredGroupSize");
    value.canShare = row.getBoolean("CanShare");
    value.creditPolicy = stringValue(row, "CreditPolicy");
    value.creditRadius = row.getDouble("CreditRadius");
    value.requireContribution = row.getBoolean("RequireContribution");
    return value;
}

QuestXFailure readFailure(sql::ResultSet& row)
{
    QuestXFailure value;
    value.failOnDeath = row.getBoolean("FailOnDeath");
    value.failOnGroupLeave = row.getBoolean("FailOnGroupLeave");
    value.failOnZoneLeave = row.getBoolean("FailOnZoneLeave");
    value.failOnTargetDeath = row.getBoolean("FailOnTargetDeath");
    value.failureTargetId = stringValue(row, "FailureTargetId");
    value.failureZoneId = stringValue(row, "FailureZoneId");
    return value;
}

QuestXStep readStep(sql::ResultSet& row)
{
    QuestXStep value;
    value.questStepId = row.getInt("QuestStepId");
    if (!row.isNull("QuestStepOrder")) {
        value.questStepOrder = row.getInt("QuestStepOrder");
    }
    value.questStepName = stringValue(row, "QuestStepName");
    value.questStepDescription = stringValue(row, "QuestStepDescription");
    value.questStepSuccessMsg = stringValue(row, "QuestStepSuccessMsg");
    value.action = stringValue(row, "Action");
    value.itemName = stringValue(row, "ItemName");
    value.actionReceiver = stringValue(row, "ActionReceiver");
    value.neededItems = row.getInt("NeededItems");
    value.questStepZoneId = stringValue(row, "QuestStepZoneId");
    value.questStepArea = stringValue(row, "QuestStepArea");
    value.objectiveGroup = row.getUInt("ObjectiveGroup");
    value.isOptional = row.getBoolean("IsOptional");
    value.isHidden = row.getBoolean("IsHidden");
    value.isBonus = row.getBoolean("IsBonus");
    value.bonusXP = row.getUInt("BonusXP");
    value.bonusRewardId = stringValue(row, "BonusRewardId");
    return value;
}

QuestXRequirement readRequirement(sql::ResultSet& row)
{
    QuestXRequirement value;
    value.group = row.getUInt("RequirementGroup");
    value.type = stringValue(row, "RequirementType");
    value.target = stringValue(row, "RequiredId");
    value.amount = row.getInt64("RequiredAmount");
    value.enabled = row.getBoolean("IsEnabled");
    value.adminComment = stringValue(row, "AdminComment");
    return value;
}

QuestXReward readReward(sql::ResultSet& row)
{
    QuestXReward value;
    value.rewardId = stringValue(row, "RewardId");
    value.order = row.getUInt("RewardOrder");
    value.enabled = row.getBoolean("IsEnabled");
    value.adminComment = stringValue(row, "AdminComment");
    return value;
}

QuestXFactionReward readFactionReward(sql::ResultSet& row)
{
    QuestXFactionReward value;
    value.factionId = stringValue(row, "FactionId");
    value.reputationChange = row.getInt64("ReputationChange");
    value.enabled = row.getBoolean("IsEnabled");
    value.adminComment = stringValue(row, "AdminComment");
    return value;
}

QuestXDefinition readDefinition(sql::ResultSet& row)
{
    QuestXDefinition value;
    value.questId = stringValue(row, "QuestId");
    value.questName = stringValue(row, "QuestName");
    value.questDescription = stringValue(row, "QuestDescription");
    value.shortDescription = stringValue(row, "ShortDescription");
    value.successMsg = stringValue(row, "SuccessMsg");
    value.completionDescription = stringValue(row, "CompletionDescription");
    value.failureMessage = stringValue(row, "FailureMessage");
    value.questGiver = stringValue(row, "QuestGiver");
    value.questZoneId = stringValue(row, "QuestZoneId");
    if (!row.isNull("QuestOrder")) {
        value.questOrder = row.getInt("QuestOrder");
    }
    value.questType = stringValue(row, "QuestType");
    value.questCategory = stringValue(row, "QuestCategory");
    value.questDifficulty = stringValue(row, "QuestDifficulty");
    value.questPriority = row.getInt("QuestPriority");
    value.questLevel = row.getInt("QuestLevel");
    value.questXP = row.getInt("QuestXP");
    value.questDevStatus = stringValue(row, "QuestDevStatus");
    value.restrictedClass = stringValue(row, "RestrictedClass");
    if (!row.isNull("TimelineId")) {
        value.timelineId = stringValue(row, "TimelineId");
    }
    value.questReqId = stringValue(row, "QuestReqId");
    value.questIconId = stringValue(row, "QuestIconId");
    value.questImageId = stringValue(row, "QuestImageId");
    value.journal = readJournal(row);
    value.repeat = readRepeat(row);
    value.timing = readTiming(row);
    value.availability = readAvailability(row);
    value.group = readGroup(row);
    value.failure = readFailure(row);
    return value;
}

QuestXAdminMetadata readAdminMetadata(sql::ResultSet& row)
{
    QuestXAdminMetadata value;
    value.isEnabled = row.getBoolean("IsEnabled");
    if (!row.isNull("CreatedBy")) {
        value.createdBy = stringValue(row, "CreatedBy");
    }
    if (!row.isNull("ModifiedBy")) {
        value.modifiedBy = stringValue(row, "ModifiedBy");
    }
    if (!row.isNull("ModifiedAt")) {
        value.modifiedAt = timestamp(row, "ModifiedAt");
    }
    return value;
}

QuestXAdminListItem readAdminListItem(sql::ResultSet& row)
{
    QuestXAdminListItem value;
    value.questId = stringValue(row, "QuestId");
    value.questName = stringValue(row, "QuestName");
    value.questGiver = stringValue(row, "QuestGiver");
    value.questZoneId = stringValue(row, "QuestZoneId");
    value.questCategory = stringValue(row, "QuestCategory");
    value.questDifficulty = stringValue(row, "QuestDifficulty");
    value.questLevel = row.getInt("QuestLevel");
    value.questVersion = row.getUInt("QuestVersion");
    value.questDevStatus = stringValue(row, "QuestDevStatus");
    value.stepCount = row.getInt64("StepCount");
    value.questType = stringValue(row, "QuestType");
    value.metadata = readAdminMetadata(row);
    return value;
}

QuestXAdminPublication readPublication(sql::ResultSet& row)
{
    QuestXAdminPublication value;
    value.questVersion = row.getUInt("QuestVersion");
    if (!row.isNull("PublishedBy")) {
        value.publishedBy = stringValue(row, "PublishedBy");
    }
    if (!row.isNull("PublishedAt")) {
        value.publishedAt = timestamp(row, "PublishedAt");
    }
    if (!row.isNull("ChangeComment")) {
        value.changeComment = stringValue(row, "ChangeComment");
    }
    return value;
}

QuestXAdminSnapshot readSnapshot(sql::ResultSet& row)
{
    return {readPublication(row), readDefinition(row)};
}

QuestXAdminQuest readAdminQuest(sql::ResultSet& row)
{
    return {readSnapshot(row), readAdminMetadata(row)};
}

QuestXAdminFaction readAdminFaction(sql::ResultSet& row)
{
    QuestXAdminFaction value;
    value.factionId = stringValue(row, "FactionId");
    value.factionName = stringValue(row, "FactionName");
    value.isActive = row.getBoolean("IsActive");
    return value;
}

QuestXAdminTimeline readAdminTimeline(sql::ResultSet& row)
{
    QuestXAdminTimeline value;
    value.timelineId = stringValue(row, "timelineid");
    value.timeline = stringValue(row, "Timeline");
    return value;
}

template<class... Readers>
void results(sql::Statement& statement, const char* command, Readers... readers)
{
    using Reader = std::function<void(sql::ResultSet&)>;
    const std::array<Reader, sizeof...(readers)> handlers{readers...};
    std::size_t index = 0;
    bool rows = statement.execute(command);
    while (rows || statement.getUpdateCount() != static_cast<uint64_t>(-1)) {
        if (rows) {
            std::unique_ptr<sql::ResultSet> set(statement.getResultSet());
            if (index < handlers.size()) handlers[index](*set);
            else while (set->next()) {} // Drain unexpected sets before reporting a contract error.
            ++index;
        }
        rows = statement.getMoreResults();
    }
    if (index != sizeof...(readers)) {
        throw std::runtime_error("Unexpected result set count");
    }
}

template<class T>
auto collect(std::vector<T>& target, T (*map)(sql::ResultSet&))
{
    return [&target, map](sql::ResultSet& rows) {
        while (rows.next()) {
            target.push_back(map(rows));
        }
    };
}

void requireRow(sql::ResultSet& rows)
{
    if (!rows.next()) {
        throw std::runtime_error("Missing result row");
    }
}
} // namespace

QuestXAdminListResponse read(sql::Statement& statement, const QuestXAdminListRequest& query)
{
    // Bind session variables separately so the legacy connector can drain CALL results.
    std::unique_ptr<sql::PreparedStatement> bind(statement.getConnection()->prepareStatement(
        "SET @qx_search=?, @qx_zone=?, @qx_giver=?, @qx_category=?, @qx_enabled=?, @qx_page=?, @qx_size=?"));
    int i = 1;
    for (auto value : {&query.search, &query.zoneId, &query.questGiver, &query.category}) {
        if (*value) bind->setString(i++, **value);
        else bind->setNull(i++, sql::DataType::VARCHAR);
    }
    if (query.enabled) bind->setInt(5, *query.enabled);
    else bind->setNull(5, sql::DataType::INTEGER);
    bind->setInt(6, query.page);
    bind->setInt(7, query.pageSize);
    bind->executeUpdate();

    QuestXAdminListResponse list{0, query.page, query.pageSize, {}};
    results(statement, "CALL sp_QuestAdminList(@qx_search,@qx_zone,@qx_giver,@qx_category,@qx_enabled,@qx_page,@qx_size)",
            [&](sql::ResultSet& rows) {
                requireRow(rows);
                list.total = rows.getInt64("Total");
            }, collect(list.quests, readAdminListItem));
    statement.executeUpdate("SET @qx_search=NULL,@qx_zone=NULL,@qx_giver=NULL,@qx_category=NULL,"
                            "@qx_enabled=NULL,@qx_page=NULL,@qx_size=NULL");
    return list;
}

QuestXAdminTree read(sql::Statement& statement, const GetQuestTree&)
{
    QuestXAdminTree tree;
    // The catalog and dependency result sets have different sort orders.
    std::unordered_map<std::string, std::size_t> positions;
    results(statement, "CALL sp_QuestAdminGetTree()", [&](sql::ResultSet& row) {
        while (row.next()) {
            auto& quest = tree.quests.emplace_back();
            quest.questId = stringValue(row, "QuestId");
            if (!positions.emplace(quest.questId, tree.quests.size() - 1).second)
                throw std::runtime_error("Duplicate quest in tree catalog");
            quest.questName = stringValue(row, "QuestName");
            quest.questLevel = row.getInt("QuestLevel");
            if (!row.isNull("QuestOrder")) quest.questOrder = row.getInt("QuestOrder");
            quest.questZoneId = stringValue(row, "QuestZoneId");
            quest.questGiver = stringValue(row, "QuestGiver");
            quest.questCategory = stringValue(row, "QuestCategory");
            quest.questVersion = row.getUInt("QuestVersion");
            quest.isEnabled = row.getBoolean("IsEnabled");
            quest.questType = stringValue(row, "QuestType");
        }
    }, [&](sql::ResultSet& row) {
        while (row.next()) {
            auto& quest = tree.quests.at(positions.at(stringValue(row, "QuestId")));
            quest.dependencies.push_back({stringValue(row, "RequiredQuestId"),
                                          row.getUInt("RequirementGroup"),
                                          stringValue(row, "RequirementType"),
                                          row.getInt64("RequiredAmount")});
        }
    });
    return tree;
}

QuestXAdminQuest read(sql::Statement& statement, const GetQuest& query)
{
    std::unique_ptr<sql::PreparedStatement> bind(
        statement.getConnection()->prepareStatement("SET @qx_id=?"));
    bind->setString(1, query.questId);
    bind->executeUpdate();

    QuestXAdminQuest quest;
    auto& definition = quest.definition;
    auto& rewards = definition.rewards;
    results(statement, "CALL sp_QuestAdminGet(@qx_id)",
            [&](sql::ResultSet& rows) {
                requireRow(rows);
                quest = readAdminQuest(rows);
            },
            collect(definition.steps, readStep),
            collect(definition.requirements, readRequirement),
            collect(rewards.guaranteed, readReward),
            collect(rewards.selectable, readReward),
            collect(rewards.factionRewards, readFactionReward));
    statement.executeUpdate("SET @qx_id=NULL");
    return quest;
}

QuestXAdminHistory read(sql::Statement& statement, const GetVersions& query)
{
    // Purged quests can retain snapshots. Confirm the quest still exists using
    // the public admin procedure, without requiring direct access to Quests.
    const auto current = read(statement, GetQuest{query.questId});
    QuestXAdminHistory history{current.definition.questId, {}};
    std::unique_ptr<sql::PreparedStatement> bind(
        statement.getConnection()->prepareStatement("SET @qx_id=?"));
    bind->setString(1, history.questId);
    bind->executeUpdate();
    results(statement, "CALL sp_QuestGetVersions(@qx_id)", collect(history.versions, readPublication));
    statement.executeUpdate("SET @qx_id=NULL");
    return history;
}

std::optional<QuestXAdminSnapshot> read(sql::Statement& statement, const GetVersion& query)
{
    std::unique_ptr<sql::PreparedStatement> bind(
        statement.getConnection()->prepareStatement("SET @qx_id=?, @qx_version=?"));
    bind->setString(1, query.questId);
    bind->setInt(2, query.version);
    bind->executeUpdate();

    QuestXAdminSnapshot snapshot;
    bool found = false;
    auto& definition = snapshot.definition;
    results(statement, "CALL sp_QuestGetVersion(@qx_id,@qx_version)",
            [&](sql::ResultSet& rows) {
                found = rows.next();
                if (found) snapshot = readSnapshot(rows);
            },
            collect(definition.steps, readStep),
            [&](sql::ResultSet& rows) {
                while (rows.next()) {
                    auto rule = readRequirement(rows);
                    if (rule.group == 0) {
                        definition.questReqId = rule.target;
                    } else {
                        definition.requirements.push_back(std::move(rule));
                    }
                }
            });
    if (found) {
        auto& rewards = definition.rewards;
        results(statement, "CALL sp_QuestGetRewards(@qx_id,@qx_version)",
                collect(rewards.guaranteed, readReward),
                collect(rewards.selectable, readReward),
                collect(rewards.factionRewards, readFactionReward));
    }
    statement.executeUpdate("SET @qx_id=NULL,@qx_version=NULL");
    if (!found) return std::nullopt;
    return snapshot;
}

namespace {
std::optional<std::string> optionalText(sql::ResultSet& row, const char* name)
{
    if (row.isNull(name)) return std::nullopt;
    return row.getString(name).asStdString();
}

std::optional<std::int64_t> optionalInteger(sql::ResultSet& row, const char* name)
{
    auto text = optionalText(row, name);
    if (!text) return std::nullopt;
    std::int64_t value;
    auto end = text->data() + text->size();
    auto parsed = std::from_chars(text->data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::runtime_error("Invalid integer");
    return value;
}

std::optional<bool> optionalFlag(sql::ResultSet& row, const char* name)
{
    auto value = optionalInteger(row, name);
    if (!value) return std::nullopt;
    if (*value != 0 && *value != 1) throw std::runtime_error("Invalid flag");
    return *value == 1;
}

std::optional<LootDecimal> lootDecimal(sql::ResultSet& row, const char* name)
{
    auto text = optionalText(row, name);
    if (!text) return std::nullopt;
    return LootDecimal{std::move(*text)};
}
} // namespace

LootSystemStatus callLootSystem(sql::Statement& statement, LootOperation operation)
{
    // One CALL only. The refresh procedure owns its lock and transaction.
    constexpr std::array<const char*, 9> fields{
        "CatalogChanged", "ProfilesChanged", "ItemsChanged", "RefreshRequired",
        "RunId", "IssueCount", "ActiveMobs", "ReadyMobs", "PoolEntries"};
    std::array<std::string, fields.size()> values;
    unsigned statusRows = 0;
    bool malformed = false;
    bool rows = statement.execute(operation == LootOperation::refresh
        ? "CALL sp_RefreshLootSystem()" : "CALL sp_GetLootSystemStatus()");
    while (rows || statement.getUpdateCount() != static_cast<std::uint64_t>(-1)) {
        if (rows) {
            std::unique_ptr<sql::ResultSet> set(statement.getResultSet());
            auto* metadata = set->getMetaData();
            std::array<unsigned, fields.size()> columns{};
            unsigned found = 0;
            for (unsigned col = 1; col <= metadata->getColumnCount(); ++col) {
                auto label = metadata->getColumnLabel(col).asStdString();
                auto field = std::find(fields.begin(), fields.end(), label);
                if (field == fields.end()) continue;
                auto& index = columns[field - fields.begin()];
                if (index) malformed = true;
                index = col;
                ++found;
            }
            // Drain auxiliary results as well as invalid or duplicate status rows.
            if (found && found != fields.size()) malformed = true;
            while (set->next()) {
                if (malformed || !found) continue;
                if (++statusRows != 1) {
                    malformed = true;
                    continue;
                }
                for (std::size_t i = 0; i < columns.size(); ++i) {
                    if (!set->isNull(columns[i])) values[i] = set->getString(columns[i]).asStdString();
                }
            }
        }
        rows = statement.getMoreResults();
    }
    if (malformed || statusRows != 1) throw std::runtime_error("Invalid loot status result");

    std::array<std::int64_t, fields.size()> numbers{};
    for (std::size_t i = 0; i < values.size(); ++i) {
        const auto& text = values[i];
        const auto end = text.data() + text.size();
        auto parsed = std::from_chars(text.data(), end, numbers[i]);
        if (parsed.ec != std::errc{} || parsed.ptr != end || numbers[i] < 0 ||
            (i < 4 && numbers[i] > 1))
            throw std::runtime_error("Invalid loot status value");
    }
    return {numbers[0] != 0, numbers[1] != 0, numbers[2] != 0, numbers[3] != 0,
            numbers[4], numbers[5], numbers[6], numbers[7], numbers[8]};
}

MobLootOverview read(sql::Statement& statement, const GetMobLootOverview& request)
{
    // Use the same prepared binding and multi-result handling as the quest reads.
    std::unique_ptr<sql::PreparedStatement> bind(
        statement.getConnection()->prepareStatement("SET @qx_mob_id=?"));
    bind->setString(1, request.mobId);
    bind->executeUpdate();
    MobLootOverview data;
    results(statement, "CALL sp_GetMobLootOverview(@qx_mob_id)", [&](sql::ResultSet& row) {
        requireRow(row);
        // Check the item columns even when MySQL only returned a status row.
        for (auto name : {"ItemId", "ItemName", "ItemType", "Quality", "Distribution",
                          "DropChance", "ProbabilityMethod", "MinAmount", "MaxAmount",
                          "Weight", "IsGuaranteed"})
            if (!row.findColumn(name)) throw std::runtime_error("Missing loot column");
        data.mobId = stringValue(row, "MobId");
        data.mobName = optionalText(row, "MobName");
        data.mobLevel = optionalInteger(row, "MobLevel");
        data.difficulty = optionalText(row, "Difficulty");
        data.profileCode = optionalText(row, "ProfileCode");
        data.overviewStatus = stringValue(row, "OverviewStatus");
        data.resolutionStatus = optionalText(row, "ResolutionStatus");
        data.hasZoneAliases = optionalFlag(row, "HasZoneAliases");
        data.configuredEquipmentChance = lootDecimal(row, "ConfiguredEquipmentChance");
        data.configuredDropCount = optionalInteger(row, "ConfiguredDropCount");
        data.configuredResourceChance = lootDecimal(row, "ConfiguredResourceChance");
        if (data.mobId.empty() || data.overviewStatus.empty())
            throw std::runtime_error("Missing mob overview identity or status");
        do {
            if (stringValue(row, "MobId") != data.mobId ||
                stringValue(row, "OverviewStatus") != data.overviewStatus)
                throw std::runtime_error("Inconsistent mob overview");
            if (row.isNull("ItemId")) continue;
            auto guaranteed = optionalFlag(row, "IsGuaranteed");
            if (!guaranteed) throw std::runtime_error("Missing loot flag");
            data.items.push_back({
                stringValue(row, "ItemId"), optionalText(row, "ItemName"), optionalText(row, "ItemType"),
                optionalText(row, "Quality"), optionalText(row, "Distribution"), lootDecimal(row, "DropChance"),
                optionalText(row, "ProbabilityMethod"), optionalInteger(row, "MinAmount"),
                optionalInteger(row, "MaxAmount"), lootDecimal(row, "Weight"), *guaranteed
            });
        } while (row.next());
    });
    statement.executeUpdate("SET @qx_mob_id=NULL");
    return data;
}

QuestXAdminReferenceData read(sql::Statement& statement, const GetReferenceData&)
{
    QuestXAdminReferenceData data;
    results(statement, "CALL sp_FactionGetAll()", collect(data.factions, readAdminFaction));
    results(statement, "SELECT timelineid, Timeline FROM Timeline ORDER BY timelineid",
            collect(data.timelines, readAdminTimeline));
    results(statement, "CALL sp_QuestAdminGetExclusiveRewards()", [&](sql::ResultSet& rows) {
        if (!rows.findColumn("ItemId") || !rows.findColumn("QuestId"))
            throw std::runtime_error("Missing exclusive reward columns");
        std::unordered_map<std::string, std::string> owners;
        while (rows.next()) {
            auto item = stringValue(rows, "ItemId");
            auto quest = stringValue(rows, "QuestId");
            if (item.empty() || quest.empty())
                throw std::runtime_error("Missing exclusive reward identifier");
            auto [owner, inserted] = owners.emplace(item, quest);
            if (!inserted && owner->second != quest)
                throw std::runtime_error("Conflicting exclusive reward owners");
            if (inserted) data.exclusiveQuestRewards.push_back({std::move(item), std::move(quest)});
        }
    });
    return data;
}

std::optional<std::string> validate(sql::Statement& statement, const ValidateQuest& request)
{
    std::unique_ptr<sql::PreparedStatement> bind(
        statement.getConnection()->prepareStatement("SET @qx_doc=?"));
    bind->setString(1, request.quest.json);
    bind->executeUpdate();
    std::optional<std::string> issue;
    results(statement, "CALL sp_QuestAdminValidate(@qx_doc)", [&](sql::ResultSet& row) {
        requireRow(row);
        if (!row.getBoolean("Valid")) issue = stringValue(row, "Issue");
    });
    statement.executeUpdate("SET @qx_doc=NULL");
    return issue;
}

namespace {
void bindSave(sql::Statement& statement, const SaveQuest& request, const std::string& actor,
              const MigrationOptions* migration = nullptr)
{
    std::string params = "SET @qx_doc=?, @qx_expected=?, @qx_actor=?, @qx_comment=?";
    if (migration) params += ", @qx_policy=?, @qx_progress=?, @qx_token=?, @qx_request=?";
    std::unique_ptr<sql::PreparedStatement> bind(statement.getConnection()->prepareStatement(params));
    bind->setString(1, request.quest.json);
    bind->setUInt(2, request.expectedVersion);
    bind->setString(3, actor);
    if (request.changeComment) bind->setString(4, *request.changeComment);
    else bind->setNull(4, sql::DataType::VARCHAR);
    if (migration) {
        bind->setString(5, migration->policy);
        bind->setString(6, migration->changedTargetProgress);
        bind->setString(7, migration->impactToken);
        bind->setString(8, migration->requestId);
    }
    bind->executeUpdate();
}

void clearSave(sql::Statement& statement)
{
    statement.executeUpdate("SET @qx_doc=NULL,@qx_expected=NULL,@qx_actor=NULL,@qx_comment=NULL,"
                            "@qx_policy=NULL,@qx_progress=NULL,@qx_token=NULL,@qx_request=NULL");
}

SaveResult publication(sql::ResultSet& row)
{
    return {stringValue(row, "QuestId"), row.getUInt("QuestVersion"), row.getBoolean("Created"),
            stringValue(row, "ModifiedBy"), timestamp(row, "ModifiedAt")};
}

std::int64_t countValue(sql::ResultSet& row, const char* name)
{
    auto value = optionalInteger(row, name);
    if (!value || *value < 0) throw std::runtime_error("Invalid quest count");
    return *value;
}

std::string requiredText(sql::ResultSet& row, const char* name)
{
    auto value = stringValue(row, name);
    if (value.empty()) throw std::runtime_error("Missing quest field");
    return value;
}
} // namespace

SaveResult save(sql::Statement& statement, const SaveQuest& request, const std::string& actor)
{
    bindSave(statement, request, actor);
    SaveResult result{};
    results(statement, "CALL sp_QuestAdminSave(@qx_doc,@qx_expected,@qx_actor,@qx_comment)",
            [&](sql::ResultSet& row) {
                requireRow(row);
                result = publication(row);
            });
    clearSave(statement);
    return result;
}

void clearReset(sql::Statement& statement)
{
    statement.executeUpdate("SET @qx_id=NULL,@qx_scope=NULL,@qx_moderator=NULL,"
                            "@qx_token=NULL,@qx_request=NULL,@qx_confirmation=NULL");
}

ResetResult read(sql::Statement& statement, const QuestReset& request)
{
    const auto& options = request.options;
    std::string params = "SET @qx_id=?,@qx_scope=?,@qx_moderator=?";
    if (options) params += ",@qx_token=?,@qx_request=?,@qx_confirmation=?";
    {
        std::unique_ptr<sql::PreparedStatement> bind(statement.getConnection()->prepareStatement(params));
        bind->setString(1, request.questId);
        bind->setString(2, request.scope);
        bind->setString(3, request.moderator);
        if (options) {
            bind->setString(4, options->impactToken);
            bind->setString(5, options->requestId);
            bind->setString(6, options->confirmation);
        }
        bind->executeUpdate();
    }
    const auto command = options
        ? "CALL sp_QuestAdminResetProgress(@qx_id,@qx_scope,@qx_moderator,@qx_token,@qx_request,@qx_confirmation)"
        : "CALL sp_QuestAdminPreviewReset(@qx_id,@qx_scope,@qx_moderator)";
    ResetResult result{};
    std::exception_ptr invalid;
    results(statement, command, [&](sql::ResultSet& row) {
        try {
            requireRow(row);
            if (row.getMetaData()->getColumnCount() != (options ? 9u : 12u))
                throw std::runtime_error("Unexpected reset columns");
            result.questId = requiredText(row, "QuestId");
            result.scope = requiredText(row, "Scope");
            result.questVersion = countValue(row, "QuestVersion");
            result.activeExcluded = countValue(row, "ActiveExcluded");
            result.historyRecords = countValue(row, "HistoryRecords");
            if (result.questId != request.questId || result.scope != request.scope ||
                !result.questVersion || result.questVersion > UINT32_MAX)
                throw std::runtime_error("Invalid reset metadata");
            if (options) {
                ResetOutcome outcome{requiredText(row, "RequestId"), countValue(row, "ResetCharacters"),
                                     optionalFlag(row, "ModeratorReset").value(), optionalFlag(row, "Replayed").value()};
                if (outcome.requestId != options->requestId)
                    throw std::runtime_error("Unexpected reset request ID");
                result.details = std::move(outcome);
            } else {
                ResetPreview preview{requiredText(row, "CurrentStatus"), optionalFlag(row, "CanAbandon").value(),
                                     countValue(row, "EligibleCharacters"), countValue(row, "DependentQuests"),
                                     optionalFlag(row, "CanReset").value(), requiredText(row, "ReasonCode"),
                                     requiredText(row, "ImpactToken")};
                const auto& status = preview.currentStatus;
                const auto& reason = preview.reasonCode;
                const bool validStatus = request.scope == "Self"
                    ? status == "None" || status == "HistoryOnly" || status == "Active" ||
                      status == "Completed" || status == "Failed" || status == "Expired" || status == "Abandoned"
                    : status == "AllCompleted";
                if (!validStatus || !resetTokenValid(preview.impactToken) || preview.canReset != (reason == "OK") ||
                    (reason != "OK" && reason != "ACTIVE_ATTEMPT" && reason != "NOTHING_TO_RESET" &&
                     reason != "RESET_TOO_LARGE"))
                    throw std::runtime_error("Invalid reset preview");
                result.details = std::move(preview);
            }
            if (row.next()) throw std::runtime_error("Multiple reset rows");
        } catch (...) {
            // Finish consuming the CALL before surfacing malformed output.
            invalid = std::current_exception();
            while (row.next()) {}
        }
    });
    clearReset(statement);
    if (invalid) std::rethrow_exception(invalid);
    return result;
}

SaveImpact preview(sql::Statement& statement, const SaveQuest& request, const std::string& actor)
{
    bindSave(statement, request, actor);
    SaveImpact result{};
    results(statement, "CALL sp_QuestAdminPreviewSaveImpact(@qx_doc,@qx_expected,@qx_actor,@qx_comment)",
            [&](sql::ResultSet& row) {
                requireRow(row);
                result = {requiredText(row, "QuestId"), row.getUInt("CurrentVersion"), row.getUInt("ProposedVersion"),
                          countValue(row, "ActiveCharacterCount"), countValue(row, "ActiveAttemptCount"),
                          countValue(row, "CompatibleAttemptCount"), countValue(row, "IncompatibleAttemptCount"),
                          countValue(row, "AffectedProgressCount"), optionalFlag(row, "CanUpdateActive").value(),
                          optionalFlag(row, "CanResetActive").value(), requiredText(row, "ImpactToken"),
                          requiredText(row, "Versions"), requiredText(row, "Changes"), requiredText(row, "Warnings")};
                if (result.questId != request.quest.questId || result.currentVersion != request.expectedVersion ||
                    !result.proposedVersion || row.next()) throw std::runtime_error("Invalid preview response");
            });
    clearSave(statement);
    return result;
}

MigrationResult migrate(sql::Statement& statement, const SaveQuest& request, const std::string& actor)
{
    const auto& options = std::get<MigrationOptions>(request.operation);
    bindSave(statement, request, actor, &options);
    MigrationResult result{};
    results(statement, "CALL sp_QuestAdminSaveWithMigration(@qx_doc,@qx_expected,@qx_actor,@qx_comment,"
                       "@qx_policy,@qx_progress,@qx_token,@qx_request)", [&](sql::ResultSet& row) {
        requireRow(row);
        result = {publication(row), requiredText(row, "RequestId"), requiredText(row, "MigrationPolicy"),
                  countValue(row, "ActiveAttemptCount"), countValue(row, "UpdatedAttemptCount"),
                  countValue(row, "ResetAttemptCount"), countValue(row, "UnchangedAttemptCount"),
                  countValue(row, "ResetObjectiveCount")};
        if (result.requestId != options.requestId || result.migrationPolicy != options.policy ||
            result.save.questId != request.quest.questId || !result.save.version || result.save.modifiedBy.empty() ||
            optionalFlag(row, "Created").value() || row.next())
            throw std::runtime_error("Invalid migration response");
    });
    clearSave(statement);
    return result;
}

QuestXAdminQuest setEnabled(sql::Statement& statement, const SetEnabled& request, const std::string& actor)
{
    std::unique_ptr<sql::PreparedStatement> bind(statement.getConnection()->prepareStatement(
        "SET @qx_id=?, @qx_enabled=?, @qx_actor=?"));
    bind->setString(1, request.questId);
    bind->setInt(2, request.enabled);
    bind->setString(3, actor);
    bind->executeUpdate();
    results(statement, "CALL sp_QuestAdminSetEnabled(@qx_id,@qx_enabled,@qx_actor)");
    statement.executeUpdate("SET @qx_id=NULL,@qx_enabled=NULL,@qx_actor=NULL");
    return read(statement, GetQuest{request.questId});
}
} // namespace quest_x
