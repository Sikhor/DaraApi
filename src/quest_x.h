#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace quest_x {
struct QuestXJournal {
    bool showInJournal{};
    bool canAbandon{};
    bool autoTrack{};
};

struct QuestXRepeat {
    std::string repeatType{};
    std::uint32_t repeatCooldownSeconds{};
    std::string resetTimeUTC{};
    std::uint32_t resetWeekday{};
};

struct QuestXTiming {
    std::uint32_t timeLimitSeconds{};
    bool allowRetry{};
    std::uint32_t retryCooldownSeconds{};
};

struct QuestXAvailability {
    std::string availabilityType{};
    std::optional<std::string> availableFrom{};
    std::optional<std::string> availableUntil{};
    bool expireOnAvailabilityEnd{};
};

struct QuestXGroup {
    std::uint32_t recommendedPlayers{};
    std::uint32_t requiredGroupSize{};
    bool canShare{};
    std::string creditPolicy{};
    double creditRadius{};
    bool requireContribution{};
};

struct QuestXFailure {
    bool failOnDeath{};
    bool failOnGroupLeave{};
    bool failOnZoneLeave{};
    bool failOnTargetDeath{};
    std::string failureTargetId{};
    std::string failureZoneId{};
};

struct QuestXStep {
    std::int32_t questStepId{};
    std::optional<std::int32_t> questStepOrder{};
    std::string questStepName{};
    std::string questStepDescription{};
    std::string questStepSuccessMsg{};
    std::string action{};
    std::string itemName{};
    std::string actionReceiver{};
    std::int32_t neededItems{};
    std::string questStepZoneId{};
    std::string questStepArea{};
    std::uint32_t objectiveGroup{};
    bool isOptional{};
    bool isHidden{};
    bool isBonus{};
    std::uint32_t bonusXP{};
    std::string bonusRewardId{};
};

struct QuestXRequirement {
    std::uint32_t group{};
    std::string type{};
    std::string target{};
    std::int64_t amount{};
    bool enabled{};
    std::string adminComment{};
};

struct QuestXReward {
    std::string rewardId{};
    std::uint32_t order{};
    bool enabled{};
    std::string adminComment{};
};

struct QuestXFactionReward {
    std::string factionId{};
    std::int64_t reputationChange{};
    bool enabled{};
    std::string adminComment{};
};

struct QuestXRewards {
    std::vector<QuestXReward> guaranteed{};
    std::vector<QuestXReward> selectable{};
    std::vector<QuestXFactionReward> factionRewards{};
};

struct QuestXDefinition {
    std::string questId{};
    std::string questName{};
    std::string questDescription{};
    std::string shortDescription{};
    std::string successMsg{};
    std::string completionDescription{};
    std::string failureMessage{};
    std::string questGiver{};
    std::string questZoneId{};
    std::optional<std::int32_t> questOrder{};
    std::string questType{};
    std::string questCategory{};
    std::string questDifficulty{};
    std::int32_t questPriority{};
    std::int32_t questLevel{};
    std::int32_t questXP{};
    std::string questDevStatus{};
    std::string restrictedClass{};
    std::optional<std::string> timelineId{};
    std::string questReqId{};
    std::string questIconId{};
    std::string questImageId{};
    QuestXJournal journal{};
    QuestXRepeat repeat{};
    QuestXTiming timing{};
    QuestXAvailability availability{};
    QuestXGroup group{};
    QuestXFailure failure{};
    std::vector<QuestXStep> steps{};
    std::vector<QuestXRequirement> requirements{};
    QuestXRewards rewards{};
};

} // namespace quest_x
