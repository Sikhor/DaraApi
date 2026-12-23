-- Private HTTP schema only. One accepted, one overdue and one completed attempt per login.
INSERT INTO Quests(QuestId,QuestVersion,QuestName,QuestDescription,SuccessMsg,QuestReqId,
    QuestGiver,QuestZoneId,RestrictedClass,QuestDevStatus)
SELECT id,2,'Draft','','','','NPC','Station','','Ready'
FROM (SELECT 'Journal' id UNION ALL SELECT 'Timer' UNION ALL SELECT 'Done') q;
INSERT INTO QuestVersions(QuestId,QuestVersion,QuestName,SuccessMsg,QuestReqId,QuestGiver,
    QuestZoneId,RestrictedClass,QuestDevStatus,RepeatType,RepeatCooldownSeconds,ResetTimeUTC,
    ResetWeekday,TimeLimitSeconds,AllowRetry,RetryCooldownSeconds)
SELECT QuestId,n,IF(n=1,'Accepted','Published'),'','','NPC','Station','','Ready',
    'Never',0,'04:00:00',0,0,n=1,7200 FROM Quests CROSS JOIN (SELECT 1 n UNION ALL SELECT 2) v;
INSERT INTO QuestStepVersions(QuestId,QuestVersion,QuestStepId,QuestStepOrder,Action,ItemName,NeededItems,IsHidden,IsOptional)
VALUES ('Journal',1,1,1,'Kill','Spider',2,0,0),('Journal',1,2,2,'Loot','Ore',3,1,0),
       ('Journal',1,3,3,'Return','',1,0,0),('Journal',1,4,1,'Kill','Other',2,0,1),
       ('Journal',1,5,1,'Loot','Silver',1,0,1),('Journal',2,1,1,'Kill','Changed',4,0,0);
INSERT INTO QuestRewardChoices(QuestId,QuestVersion,RewardType,RewardOrder,RewardId,IsEnabled)
VALUES ('Journal',1,'Selectable',2,'Blue',1),('Journal',1,'Guaranteed',1,'Ore',1),
       ('Journal',1,'Selectable',3,'Disabled',0),('Journal',2,'Selectable',1,'New',1);
INSERT INTO QuestFactionRewards(QuestId,QuestVersion,FactionId,ReputationChange)
VALUES ('Journal',1,'SolarEmpire',-9007199254740993);
CREATE TEMPORARY TABLE logins AS
WITH RECURSIVE seq(n) AS (SELECT 0 UNION ALL SELECT n+1 FROM seq WHERE n<20)
SELECT CONCAT('Bench',LPAD(n,3,'0')) who,9007199254740993+n*10 aid FROM seq;
INSERT INTO CharacterQuestState(CharacterName,Revision,NextSequence) SELECT who,aid,aid FROM logins;
INSERT INTO CharacterQuests(Id,CharacterName,QuestId,QuestVersion,Status,AcceptedAt,CompletedAt,ExpiresAt)
SELECT aid+i,who,q,1,IF(i=2,'Completed','Active'),'2025-01-02 03:04:05.123456',
    IF(i=2,UTC_TIMESTAMP(6),NULL),CASE i WHEN 0 THEN '2037-01-01 00:00:00.654321'
    WHEN 1 THEN UTC_TIMESTAMP(6)-INTERVAL 1 MINUTE END
FROM logins CROSS JOIN (SELECT 0 i,'Journal' q UNION ALL SELECT 1,'Timer' UNION ALL SELECT 2,'Done') quests;
INSERT INTO CharacterQuestHistory(CharacterQuestId,CharacterName,QuestId,QuestVersion,Result,AcceptedAt,FinishedAt)
SELECT Id,CharacterName,QuestId,QuestVersion,Status,AcceptedAt,CompletedAt FROM CharacterQuests WHERE Status='Completed';
INSERT INTO CharacterQuestSteps(CharacterQuestId,QuestStepId,RequiredAmount,CurrentAmount,ObjectiveStatus,ActivationRevision)
SELECT aid,QuestStepId,NeededItems,IF(QuestStepId=1,2,IF(QuestStepId=2,1,0)),
    ELT(QuestStepId,'Completed','Active','Pending','Skipped','Missed'),IF(QuestStepId=3,NULL,aid)
FROM logins JOIN QuestStepVersions WHERE QuestId='Journal' AND QuestVersion=1;
INSERT INTO QuestRewardGrants(GrantId,CharacterName,AttemptId,QuestId,QuestVersion,SourceId,
    GrantKind,Amount,GrantStatus,ChoiceIds)
SELECT UUID(),who,aid+2,'Done',1,k,k,9007199254740993,s,IF(k='Choice',JSON_ARRAY('A','B'),JSON_ARRAY())
FROM logins CROSS JOIN (SELECT 'Choice' k,'AwaitingChoice' s UNION ALL SELECT 'XP','Granted'
    UNION ALL SELECT 'Currency','PendingDelivery' UNION ALL SELECT 'Bonus','DeliveryFailed') grants_fixture;
UPDATE CharacterQuestSteps SET RequiredAmount=0 WHERE CharacterQuestId=9007199254741193 AND QuestStepId=2;
