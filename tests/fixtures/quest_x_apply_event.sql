-- Disposable HTTP data. No inventory tables or reward delivery service.
INSERT INTO Quests(QuestId,QuestVersion,QuestName,QuestDescription,SuccessMsg,QuestReqId,
    QuestGiver,QuestZoneId,RestrictedClass,QuestDevStatus)
VALUES ('Trial',1,'Trial','','','','NPC','Station','','Ready'),
       ('Side',1,'Side','','','','NPC','Station','','Ready');
INSERT INTO QuestVersions(QuestId,QuestVersion,QuestName,SuccessMsg,QuestReqId,QuestGiver,
    QuestZoneId,RestrictedClass,QuestDevStatus,RepeatType,RepeatCooldownSeconds,ResetTimeUTC,
    ResetWeekday,TimeLimitSeconds,AllowRetry,RetryCooldownSeconds,QuestXP)
SELECT QuestId,1,QuestName,'','','NPC','Station','','Ready','Cooldown',3600,'04:00:00',
    0,0,1,600,100 FROM Quests WHERE QuestId IN ('Trial','Side');
INSERT INTO QuestStepVersions(QuestId,QuestVersion,QuestStepId,QuestStepOrder,Action,ItemName,
    NeededItems,QuestStepZoneId,QuestStepArea,ObjectiveGroup,IsOptional)
VALUES ('Trial',1,1,1,'Loot','Ore',3,'Station','Mine',0,0),
       ('Trial',1,2,2,'Kill','Spider',1,'Station','Mine',1,0),
       ('Trial',1,3,2,'Kill','Spider',1,'Station','Mine',1,0),
       ('Trial',1,4,3,'Discover','Gate',1,'Station','Mine',0,0),
       ('Trial',1,5,4,'Interact','Switch',1,'Station','Mine',0,0),
       ('Trial',1,6,4,'Kill','Boss',1,'Station','Mine',0,1),
       ('Side',1,1,1,'Loot','Ore',3,'Station','Mine',0,0);
INSERT INTO QuestStepVersions(QuestId,QuestVersion,QuestStepId,QuestStepOrder,Action,ItemName,
    ActionReceiver,NeededItems,QuestStepZoneId,QuestStepArea)
VALUES ('Side',1,2,1,'Dance','','Guide',1,'Station','Mine'),
       ('Side',1,3,1,'Interview','','Guide',1,'Station','Mine'),
       ('Side',1,4,1,'Return','','Guide',1,'Station','Mine'),
       ('Side',1,5,1,'Bring','Ore','Guide',2,'Station','Mine'),
       ('Side',1,6,1,'Bring','Ore','Guide',2,'Station','Mine'),
       ('Side',1,7,1,'Show','Ore','Guide',5,'Station','Mine');
INSERT INTO QuestRewardChoices(QuestId,QuestVersion,RewardType,RewardOrder,RewardId,IsEnabled)
VALUES ('Trial',1,'Guaranteed',1,'Copper',1),('Trial',1,'Selectable',2,'Blue',1),
       ('Trial',1,'Selectable',3,'Red',1);
INSERT INTO QuestFactionRewards(QuestId,QuestVersion,FactionId,ReputationChange)
VALUES ('Trial',1,'SolarEmpire',-9007199254740993);
INSERT INTO CharacterQuestState(CharacterName,Revision,NextSequence) VALUES ('Pilot',9007199254740993,1);
INSERT INTO CharacterQuests(Id,CharacterName,QuestId,QuestVersion,Status,AcceptedAt)
VALUES (9007199254741993,'Pilot','Trial',1,'Active','2025-01-01'),
       (9007199254741994,'Pilot','Side',1,'Active','2025-01-01');
INSERT INTO CharacterQuestSteps(CharacterQuestId,QuestStepId,RequiredAmount,CurrentAmount,ObjectiveStatus,ActivationRevision)
SELECT c.Id,s.QuestStepId,s.NeededItems,0,IF(s.PlayerStage=1,'Active','Pending'),
    IF(s.PlayerStage=1,9007199254740993,NULL)
FROM CharacterQuests c JOIN QuestStepVersions s USING(QuestId,QuestVersion) WHERE c.CharacterName='Pilot';

-- Send directly to ApplyEvent so Bootstrap cannot expire this attempt first.
INSERT INTO CharacterQuestState(CharacterName,Revision,NextSequence) VALUES ('Late',1,1);
INSERT INTO CharacterQuests(Id,CharacterName,QuestId,QuestVersion,Status,AcceptedAt,ExpiresAt)
VALUES (9007199254741995,'Late','Side',1,'Active','2025-01-01','2025-01-02');
INSERT INTO CharacterQuestSteps(CharacterQuestId,QuestStepId,RequiredAmount,CurrentAmount,ObjectiveStatus,ActivationRevision)
SELECT 9007199254741995,QuestStepId,NeededItems,0,'Active',1 FROM QuestStepVersions
WHERE QuestId='Side' AND QuestVersion=1;
