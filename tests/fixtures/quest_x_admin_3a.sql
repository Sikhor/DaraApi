-- Only for an empty isolated test database with the supplied modules installed.
SET SESSION time_zone='+00:00';
SET @doc='{
  "questId": "__TEST_J",
  "questName": "Repair",
  "questDescription": "",
  "shortDescription": "",
  "successMsg": "",
  "completionDescription": "",
  "failureMessage": "",
  "questGiver": "Bob",
  "questZoneId": "Station",
  "questOrder": 1,
  "questType": "",
  "questCategory": "Story",
  "questDifficulty": "Normal",
  "questPriority": 1,
  "questLevel": 1,
  "questXP": 1,
  "questDevStatus": "Ready",
  "restrictedClass": "",
  "questReqId": "",
  "questIconId": "",
  "questImageId": "",
  "journal": {
    "showInJournal": false,
    "canAbandon": false,
    "autoTrack": false
  },
  "repeat": {
    "repeatType": "Never",
    "repeatCooldownSeconds": 1,
    "resetTimeUTC": "04:00:00",
    "resetWeekday": 1
  },
  "timing": {
    "timeLimitSeconds": 0,
    "allowRetry": false,
    "retryCooldownSeconds": 1
  },
  "availability": {
    "availabilityType": "DateRange",
    "availableFrom": "2020-01-01T00:00:00.123456Z",
    "availableUntil": "2099-01-01T00:00:00Z",
    "expireOnAvailabilityEnd": false
  },
  "group": {
    "recommendedPlayers": 1,
    "requiredGroupSize": 1,
    "canShare": false,
    "creditPolicy": "Individual",
    "creditRadius": 0,
    "requireContribution": false
  },
  "failure": {
    "failOnDeath": false,
    "failOnGroupLeave": false,
    "failOnZoneLeave": false,
    "failOnTargetDeath": false,
    "failureTargetId": "",
    "failureZoneId": ""
  },
  "steps": [
    {
      "questStepId": 1,
      "questStepOrder": 1,
      "questStepName": "Collect",
      "questStepDescription": "",
      "questStepSuccessMsg": "",
      "action": "",
      "itemName": "Widget",
      "actionReceiver": "",
      "neededItems": 2,
      "questStepZoneId": "Warehouse",
      "questStepArea": "",
      "objectiveGroup": 0,
      "isOptional": false,
      "isHidden": false,
      "isBonus": false,
      "bonusXP": 0,
      "bonusRewardId": ""
    },
    {
      "questStepId": 2,
      "questStepOrder": 1,
      "questStepName": "Collect",
      "questStepDescription": "",
      "questStepSuccessMsg": "",
      "action": "",
      "itemName": "Widget",
      "actionReceiver": "",
      "neededItems": 2,
      "questStepZoneId": "Warehouse",
      "questStepArea": "",
      "objectiveGroup": 0,
      "isOptional": true,
      "isHidden": true,
      "isBonus": true,
      "bonusXP": 10,
      "bonusRewardId": ""
    }
  ],
  "timelineId": "Test",
  "requirements": [
    {
      "group": 1,
      "type": "FactionMinimum",
      "factionId": "DaraEmpire",
      "amount": 5000,
      "enabled": false
    }
  ],
  "rewards": {
    "guaranteed": [
      {
        "rewardId": "Money",
        "order": 1
      }
    ],
    "selectable": [
      {
        "rewardId": "A",
        "order": 1
      },
      {
        "rewardId": "B",
        "order": 2,
        "enabled": false,
        "adminComment": "Reserved"
      }
    ],
    "factionRewards": [
      {
        "factionId": "DaraEmpire",
        "reputationChange": -250
      }
    ]
  },
  "isEnabled": false
}';
CALL sp_QuestAdminSave(@doc,0,'Tester','Initial');
SET @other=JSON_SET(@doc,'$.questId','Second','$.questName','Other','$.questZoneId','Elsewhere',
    '$.questGiver','Joe','$.questCategory','Other','$.isEnabled',TRUE,'$.timelineId',NULL,
    '$.requirements',JSON_ARRAY(),'$.rewards.guaranteed',JSON_ARRAY(),
    '$.rewards.selectable',JSON_ARRAY(),'$.rewards.factionRewards',JSON_ARRAY());
CALL sp_QuestAdminSave(@other,0,'Tester','Initial');
CALL sp_FactionCreateOrUpdate('Old','Old','','Test',FALSE);
