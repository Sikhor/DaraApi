-- Test double for the external procedure. Only the history table stores snapshots.
CREATE TABLE MobCatalog (
    MobId VARCHAR(64) COLLATE utf8mb4_0900_ai_ci PRIMARY KEY,
    MobName VARCHAR(100), ClassName VARCHAR(100), BlueprintClass VARCHAR(100),
    SkeletalMesh VARCHAR(100), Bloodline VARCHAR(100), Alliance VARCHAR(100),
    Voice VARCHAR(100), Difficulty VARCHAR(20), WeaponMain VARCHAR(100),
    WeaponOff VARCHAR(100), QuestItemId VARCHAR(100)
) DEFAULT CHARSET=utf8mb4;
CREATE TABLE History (
    id BIGINT AUTO_INCREMENT PRIMARY KEY, worker BIGINT, snapshot JSON
);
DELIMITER //
CREATE PROCEDURE sp_ImportMobCatalog(IN doc JSON, IN allowRetire BOOLEAN)
BEGIN
    DECLARE previous JSON;
    DECLARE n, additions, changes INT;
    DECLARE batch BIGINT;
    DECLARE EXIT HANDLER FOR SQLEXCEPTION
    BEGIN
        DO RELEASE_LOCK('fixture_import');
        RESIGNAL;
    END;
    IF allowRetire IS NOT FALSE THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='unexpected flag'; END IF;
    IF GET_LOCK('fixture_import',0) <> 1 THEN
        SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='MOB_IMPORT_BUSY';
    END IF;
    IF doc->>'$.rows[0].Voice' = 'slow' THEN DO SLEEP(0.5); END IF;
    SET previous = (SELECT snapshot FROM History ORDER BY id DESC LIMIT 1);
    SET n = JSON_LENGTH(doc,'$.rows');
    IF EXISTS (
        SELECT 1 FROM JSON_TABLE(IFNULL(previous,JSON_OBJECT()),'$.rows[*]'
            COLUMNS (k VARCHAR(64) PATH '$.MobId')) oldrow
        WHERE JSON_SEARCH(doc,'one',oldrow.k,NULL,'$.rows[*].MobId') IS NULL
    ) THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='MOB_RETIREMENT_REQUIRED'; END IF;
    SELECT SUM(o.k IS NULL), COALESCE(SUM(o.item <> r.item),0) INTO additions, changes
    FROM JSON_TABLE(doc,'$.rows[*]' COLUMNS(k VARCHAR(64) PATH '$.MobId',item JSON PATH '$')) r
    LEFT JOIN JSON_TABLE(IFNULL(previous,JSON_OBJECT()),'$.rows[*]'
        COLUMNS(k VARCHAR(64) PATH '$.MobId',item JSON PATH '$')) o ON o.k=r.k;
    INSERT INTO History(worker,snapshot) VALUES(CONNECTION_ID(),doc);
    SET batch=LAST_INSERT_ID();
    DO RELEASE_LOCK('fixture_import');
    SELECT 'intermediate' AS phase;
    IF doc->>'$.rows[0].Voice' = 'ambiguous' THEN
        SELECT batch AS ImportBatchId, n AS RowCountImported, n+1 AS total,
               additions AS Added, changes AS Changed, 0 AS Retired;
    ELSEIF doc->>'$.rows[0].Voice' = 'bad_counts' THEN
        SELECT batch AS ImportBatchId, n AS RowCountImported, additions AS Added,
               changes AS Changed, 0 AS Retired, n+1 AS Unchanged;
    ELSEIF n = 442 THEN
        SELECT NOW() AS ImportedAt, n AS total, changes AS changed, batch AS importBatchId,
               0 AS retired, n-additions-changes AS unchanged, additions AS added;
    ELSEIF doc->>'$.rows[0].Voice' <> 'no_stats' THEN
        SELECT batch AS ImportBatchId, n AS RowCountImported, additions AS Added, changes AS Changed, 0 AS Retired;
    END IF;
END//
DELIMITER ;
