-- Minimal character snapshots for the disposable schema only.
CREATE TABLE LevelInfo(id INT AUTO_INCREMENT PRIMARY KEY, CharName VARCHAR(255),
    Level INT, CharClass VARCHAR(255), StoreTime DATETIME(6) DEFAULT CURRENT_TIMESTAMP(6));
INSERT INTO LevelInfo(CharName,Level,CharClass) VALUES
    ('Scout',9,'Mage'),('Knight',10,'Knight'),('Twin',10,'Mage'),('Race',10,'Mage');

INSERT INTO Quests(QuestId,QuestVersion,QuestName,QuestDescription,SuccessMsg,QuestReqId,
    QuestGiver,QuestZoneId,RestrictedClass,QuestDevStatus)
WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n WHERE i<15)
SELECT CASE i WHEN 1 THEN 'Test1' WHEN 2 THEN 'Test3' WHEN 3 THEN 'Test4'
    WHEN 4 THEN 'Dummy003' WHEN 5 THEN 'Dummy005' WHEN 15 THEN 'DummyFire'
    ELSE CONCAT('Gate',i) END,2,CONCAT('Dungeon ',i),'','','',
    IF(i=15,'Dungona','Dungina'),'Dungeon','Mage','Ready' FROM n;

INSERT INTO QuestVersions(QuestId,QuestVersion,QuestName,QuestType,QuestLevel,SuccessMsg,QuestReqId,
    QuestGiver,QuestZoneId,RestrictedClass,QuestDevStatus,RepeatType,RepeatCooldownSeconds,
    ResetTimeUTC,ResetWeekday,TimeLimitSeconds,AllowRetry,RetryCooldownSeconds,QuestXP)
SELECT QuestId,QuestVersion,QuestName,' Armor Mission ',10,'','',QuestGiver,QuestZoneId,
    RestrictedClass,'Ready','Never',0,'04:00:00',0,600,QuestId='Test3',IF(QuestId='Test3',600,0),100
FROM Quests WHERE QuestZoneId='Dungeon';
INSERT INTO QuestStepVersions(QuestId,QuestVersion,QuestStepId,QuestStepOrder,Action,ItemName,
    NeededItems,QuestStepZoneId,QuestStepArea)
SELECT QuestId,QuestVersion,1,1,'Kill','Spider',1,'Dungeon','Hall'
FROM Quests WHERE QuestZoneId='Dungeon';
INSERT INTO QuestRequirements(QuestId,QuestVersion,RequirementGroup,RequirementType,RequiredId,RequiredAmount)
SELECT QuestId,2,2,'QuestCompleted','Test1',1 FROM Quests WHERE QuestId LIKE 'Gate%';
INSERT INTO QuestRequirements(QuestId,QuestVersion,RequirementGroup,RequirementType,RequiredId,RequiredAmount)
VALUES ('DummyFire',2,2,'FactionMinimum','SolarEmpire',400);
INSERT INTO QuestRewardChoices(QuestId,QuestVersion,RewardType,RewardOrder,RewardId,IsEnabled)
VALUES ('Test1',2,'Guaranteed',1,'Copper',1),('Test1',2,'Selectable',2,'Blue',1);
INSERT INTO QuestFactionRewards(QuestId,QuestVersion,FactionId,ReputationChange)
VALUES ('Test1',2,'SolarEmpire',-9007199254740993);
