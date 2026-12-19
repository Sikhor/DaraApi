-- Fixed overview responses for the disposable test schema. No gameplay tables.
DELIMITER //
CREATE PROCEDURE sp_GetMobLootOverview(IN pMobId VARCHAR(255) CHARACTER SET utf8mb4)
READS SQL DATA SQL SECURITY DEFINER
BEGIN
    DECLARE stateName VARCHAR(32) DEFAULT 'OK';
    DECLARE itemCount INT DEFAULT 1;
    CASE pMobId
        WHEN 'KrakenMother' THEN SET itemCount = 8;
        WHEN '002_Spider' THEN SET itemCount = 3;
        WHEN '008GBBoardaSinna' THEN SET itemCount = 4;
        WHEN 'Guaranteed' THEN SET itemCount = 1;
        WHEN 'HighPrecision' THEN SET itemCount = 1;
        WHEN 'CoarsieNorsi' THEN SET stateName = 'Ambiguous';
        WHEN 'NoRows' THEN SET itemCount = 0;
        WHEN 'BadColumns' THEN SELECT pMobId AS MobId, 'OK' AS OverviewStatus;
        WHEN 'DatabaseError' THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='private database detail';
        ELSE SET stateName = IF(pMobId IN ('ProfileNotReady','MissingDifficultyRule','EmptyPool',
                                            'NoEligibleDrops'), pMobId, 'UnknownMob');
    END CASE;

    SELECT pMobId AS MobId,
        CASE pMobId WHEN 'KrakenMother' THEN 'Kraken Mother' WHEN 'CoarsieNorsi' THEN 'Norsi'
            WHEN '002_Spider' THEN 'Spider' WHEN '008GBBoardaSinna' THEN 'Sinna' END AS MobName,
        IF(stateName='UnknownMob',NULL,IF(pMobId='KrakenMother',50,5)) AS MobLevel,
        IF(stateName='UnknownMob',NULL,IF(pMobId='KrakenMother','RaidBoss','GroupBoss')) AS Difficulty,
        IF(stateName='UnknownMob',NULL,IF(pMobId='KrakenMother','Kraken','Animal')) AS ProfileCode,
        stateName AS OverviewStatus,
        IF(stateName IN ('UnknownMob','Ambiguous'),stateName,'Unique') AS ResolutionStatus,
        pMobId='Guaranteed' AS HasZoneAliases,
        IF(stateName='UnknownMob',NULL,100.00) AS ConfiguredEquipmentChance,
        IF(stateName='UnknownMob',NULL,IF(pMobId='KrakenMother',4,2)) AS ConfiguredDropCount,
        IF(stateName='UnknownMob',NULL,IF(pMobId='KrakenMother',100.00,50.10)) AS ConfiguredResourceChance,
        CASE WHEN stateName <> 'OK' THEN NULL
             WHEN pMobId='002_Spider' THEN ELT(n,'L1SilkRareResource','L1LeatherResource','L1SilkResource')
             ELSE ELT(n,'Axe_FleshRipper','Rifle_Starant','C','D','E','F','G','H') END AS ItemId,
        IF(n=1,'The Flesh Ripper','Starant') AS ItemName,
        IF(pMobId='002_Spider','Resource','Weapon') AS ItemType,
        IF(pMobId='002_Spider',NULL,'Hyper') AS Quality,
        CASE WHEN pMobId='002_Spider' THEN 'Common' WHEN n<=2 THEN 'Exclusive' ELSE 'Restricted' END AS Distribution,
        CASE WHEN pMobId='002_Spider' THEN IF(n=1,35.78571429,7.15714286)
             WHEN pMobId='HighPrecision' THEN 0.12345678901234567890
             WHEN pMobId='Guaranteed' THEN 100.00 ELSE 50.00 END AS DropChance,
        CASE pMobId WHEN '002_Spider' THEN 'ExactWeighted' WHEN 'HighPrecision' THEN 'Estimated4096'
            ELSE 'Exact' END AS ProbabilityMethod,
        1 AS MinAmount, 1 AS MaxAmount,
        IF(pMobId='Guaranteed',9223372036854775807,100) AS Weight,
        pMobId='Guaranteed' AS IsGuaranteed
    FROM JSON_TABLE('[1,2,3,4,5,6,7,8]', '$[*]' COLUMNS(n INT PATH '$')) ids
    WHERE n <= itemCount ORDER BY n;
END//
DELIMITER ;
