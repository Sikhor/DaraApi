-- Only for the private HTTP test database with the pre-Phase 4 snapshot.
CREATE TABLE MockExclusiveRewards (ItemId VARCHAR(255), QuestId VARCHAR(255));

DELIMITER //
CREATE PROCEDURE sp_QuestAdminGetExclusiveRewards()
BEGIN
    SELECT ItemId, QuestId FROM MockExclusiveRewards ORDER BY BINARY ItemId;
END //

CREATE PROCEDURE MockRewardSignal(IN item VARCHAR(255), IN quest VARCHAR(255))
BEGIN
    IF item='ApprenticeStaff' THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='QUEST_REWARD_NOT_ALLOWED: ApprenticeStaff';
    ELSEIF item='BordgerShield000' AND quest <> 'MS_DetailedCheckNewArrivals' THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='QUEST_REWARD_RESERVED: BordgerShield000 / MS_DetailedCheckNewArrivals';
    ELSEIF item='BadDiagnostic' THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='QUEST_REWARD_NOT_ALLOWED: SELECT private FROM diagnostics';
    END IF;
END //

CREATE TRIGGER MockRewardPublication BEFORE INSERT ON QuestRewardChoices
FOR EACH ROW CALL MockRewardSignal(NEW.RewardId, NEW.QuestId) //

-- Exercise both a direct SIGNAL and a failure returned as a validation row.
CREATE PROCEDURE sp_QuestAdminValidate(IN draft JSON)
BEGIN
    IF JSON_UNQUOTE(JSON_EXTRACT(draft,'$.questId'))='DirectSignal' THEN
        CALL MockRewardSignal(JSON_UNQUOTE(JSON_EXTRACT(draft,'$.rewards.selectable[0].rewardId')), JSON_UNQUOTE(JSON_EXTRACT(draft,'$.questId')));
    END IF;
    CALL MockSnapshotValidate(draft);
END //
DELIMITER ;
