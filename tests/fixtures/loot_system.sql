-- Private test server only. A separate control session holds the scenario locks.
DELIMITER //
CREATE PROCEDURE fixtureLootStatus(IN refreshed BOOLEAN)
BEGIN
    DECLARE changed BOOLEAN DEFAULT FALSE;
    IF @@session.sql_safe_updates <> 1 OR @@session.character_set_connection <> 'utf8mb4'
       OR @@session.autocommit <> 1 THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='unexpected session settings';
    END IF;
    IF IS_USED_LOCK('catalog_busy') IS NOT NULL THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='MOB_CATALOG_BUSY';
    END IF;
    IF IS_USED_LOCK('timeout') IS NOT NULL THEN DO SLEEP(IF(refreshed,34,19)); END IF;
    IF IS_USED_LOCK('internal') IS NOT NULL THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='private database detail';
    END IF;
    SET changed = NOT refreshed AND IS_USED_LOCK('changed') IS NOT NULL;
    SELECT 'auxiliary' AS Note;
    IF IS_USED_LOCK('missing') IS NOT NULL THEN
        SELECT 1 AS ActiveMobs;
    ELSE
        SELECT changed AS CatalogChanged, 0 AS ProfilesChanged,
               IF(IS_USED_LOCK('flag') IS NULL,changed,2) AS ItemsChanged,
               changed AS RefreshRequired, IF(changed,0,4) AS RunId,
               IF(IS_USED_LOCK('null_count') IS NULL,495,NULL) AS IssueCount,
               442 AS ActiveMobs, 288 AS ReadyMobs,
               IF(IS_USED_LOCK('negative') IS NULL,1871,-1) AS PoolEntries, NOW() AS CompletedAt
        FROM JSON_TABLE('[1,2]', '$[*]' COLUMNS(n INT PATH '$')) ids
        WHERE IS_USED_LOCK('empty') IS NULL AND (n=1 OR IS_USED_LOCK('multiple') IS NOT NULL);
    END IF;
    SELECT 123 AS TrailingResult;
END//
CREATE PROCEDURE sp_GetLootSystemStatus()
BEGIN
    CALL fixtureLootStatus(FALSE);
END//
CREATE PROCEDURE sp_RefreshLootSystem()
BEGIN
    CALL fixtureLootStatus(TRUE);
END//
DELIMITER ;
