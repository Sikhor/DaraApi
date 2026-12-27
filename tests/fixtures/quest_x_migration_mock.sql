-- Only loaded by test_quest_x_admin.py into its disposable, socket-only server.
-- Scripted result sets and receipt collisions. No real quest or player writes.
CREATE TABLE MockPublications (
    RequestId CHAR(36) PRIMARY KEY,
    QuestId VARCHAR(255) UNIQUE,
    Payload JSON NOT NULL,
    Calls INT DEFAULT 1
);

DELIMITER //
CREATE PROCEDURE sp_QuestAdminPreviewSaveImpact(IN draft JSON, IN expected INT UNSIGNED,
    IN actor VARCHAR(255), IN commentText VARCHAR(2048))
BEGIN
    DECLARE q VARCHAR(255) DEFAULT JSON_UNQUOTE(JSON_EXTRACT(draft,'$.questId'));
    DECLARE n INT DEFAULT IF(q='Empty',0,20);
    DECLARE blocked INT DEFAULT IF(q='Blocked',5,0);
    IF actor <> 'TestService' OR @@session.time_zone <> '+00:00'
        OR JSON_CONTAINS_PATH(draft,'one','$.moderator','$.modifiedBy','$.questVersion') THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='private diagnostic';
    END IF;
    CALL MockRewardSignal(JSON_UNQUOTE(JSON_EXTRACT(draft,'$.rewards.selectable[0].rewardId')), q);
    IF expected <> 3 THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='QUEST_VERSION_CONFLICT'; END IF;
    IF q='Missing' THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='QUEST_NOT_FOUND'; END IF;
    IF q='Invalid' THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='INVALID_QUEST_STEP'; END IF;
    SELECT q QuestId, expected CurrentVersion, expected+1 ProposedVersion,
        n ActiveCharacterCount, n ActiveAttemptCount, n-blocked CompatibleAttemptCount,
        blocked IncompatibleAttemptCount, IF(n,7,0) AffectedProgressCount,
        blocked=0 CanUpdateActive, 1 CanResetActive,
        SHA2(CAST(JSON_ARRAY(draft,expected,actor,commentText) AS CHAR),256) ImpactToken,
        IF(n,JSON_ARRAY(JSON_OBJECT('questVersion',3,'activeAttemptCount',15,'compatible',1),
                        JSON_OBJECT('questVersion',1,'activeAttemptCount',5,'compatible',IF(blocked,0,1))),
            JSON_ARRAY()) Versions,
        CAST(IF(n,JSON_ARRAY(JSON_OBJECT('questStepId',2,'changeType','NewChangeKind','oldTargetId','',
            'newTargetId','雪','sourceVersion',3,'affectedAttemptCount',15,'canPreserveProgress',1)),
            JSON_ARRAY()) AS BINARY) Changes,
        CASE WHEN q='Malformed' THEN '"[]"'
             WHEN blocked THEN '["Older version"]' ELSE '[]' END Warnings;
    IF q='Extra' THEN SELECT 'private diagnostic'; END IF;
END //

CREATE PROCEDURE sp_QuestAdminSaveWithMigration(IN draft JSON, IN expected INT UNSIGNED,
    IN actor VARCHAR(255), IN commentText VARCHAR(2048), IN policy VARCHAR(32), IN progress VARCHAR(16),
    IN impact VARCHAR(255), IN uid CHAR(36))
BEGIN
    DECLARE q VARCHAR(255) DEFAULT JSON_UNQUOTE(JSON_EXTRACT(draft,'$.questId'));
    DECLARE n INT DEFAULT IF(q='Empty',0,20);
    DECLARE payloadDoc JSON DEFAULT JSON_ARRAY(draft,expected,actor,commentText,policy,progress,impact);
    IF @@session.time_zone <> '+00:00' THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='wrong timezone'; END IF;
    CALL MockRewardSignal(JSON_UNQUOTE(JSON_EXTRACT(draft,'$.rewards.selectable[0].rewardId')), q);
    IF expected <> 3 THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='QUEST_VERSION_CONFLICT'; END IF;
    IF impact IN ('IMPACT_CHANGED','MIGRATION_PERMISSION_DENIED','MIGRATION_TOO_LARGE',
                  'MIGRATION_POLICY_INVALID','private diagnostic') THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT=impact;
    END IF;
    IF BINARY impact <> BINARY SHA2(CAST(JSON_ARRAY(draft,expected,actor,commentText) AS CHAR),256) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='IMPACT_TOKEN_INVALID';
    END IF;
    IF q='Blocked' AND policy='UpdateActive' THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='MIGRATION_INCOMPATIBLE';
    END IF;
    INSERT INTO MockPublications(RequestId,QuestId,Payload) VALUES(uid,q,payloadDoc)
        ON DUPLICATE KEY UPDATE Calls=Calls+1;
    IF NOT EXISTS (SELECT 1 FROM MockPublications WHERE RequestId=uid) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='QUEST_VERSION_CONFLICT';
    END IF;
    IF NOT EXISTS (SELECT 1 FROM MockPublications WHERE RequestId=uid AND Payload=payloadDoc) THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='REQUEST_ID_CONFLICT';
    END IF;
    -- Lose the first reply after the mock receipt was committed.
    IF q='Timeout' AND (SELECT Calls FROM MockPublications WHERE RequestId=uid)=1 THEN
        DO SLEEP(4);
    END IF;
    SELECT q QuestId, expected+1 QuestVersion, 0 Created, actor ModifiedBy,
        CAST('2026-12-22 10:00:00' AS DATETIME(6)) ModifiedAt, uid RequestId, policy MigrationPolicy,
        n ActiveAttemptCount, IF(policy='UpdateActive',n,0) UpdatedAttemptCount,
        IF(policy='ResetActive',n,0) ResetAttemptCount, IF(policy='FutureAttemptsOnly',n,0) UnchangedAttemptCount,
        IF(policy='UpdateActive' AND progress='Reset',7,0) ResetObjectiveCount;
END //
DELIMITER ;
