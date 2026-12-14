# QuestXAdmin read API

All three endpoints accept GET requests with UTF-8 URL-encoded query parameters and no body.
Access is controlled by the deployment network. Anyone who can reach the API can read
disabled quests and staff metadata. Responses use JSON and `Cache-Control: no-store`.

## GET /api/QuestXAdmin/GetQuests

Example request `/api/QuestXAdmin/GetQuests?search=Repair&enabled=false&page=1&pageSize=50`.

| Optional parameter | Values |
|---|---|
| search | Substring of quest ID or name, up to 255 characters |
| zoneId, questGiver | Exact filters, up to 255 characters each |
| category | Exact filter, up to 64 characters |
| enabled | true or false. Omit to include both |
| page | Positive signed 32-bit integer, default 1 |
| pageSize | 1 through 200, default 50 |

Omit unused filters. HTTP 200 returns quest summaries ordered by ID.
The total counts all matches before pagination, including when the page is empty.

```json
{
  "success": true,
  "total": 1,
  "page": 1,
  "pageSize": 50,
  "quests": [
    {
      "questId": "__TEST_J",
      "questName": "Repair",
      "questGiver": "Bob",
      "questZoneId": "Station",
      "questCategory": "Story",
      "questDifficulty": "Normal",
      "questLevel": 1,
      "questVersion": 1,
      "isEnabled": false,
      "questDevStatus": "Ready",
      "createdBy": "Tester",
      "modifiedBy": "Tester",
      "modifiedAt": "2026-12-14T12:00:00Z",
      "stepCount": 2
    }
  ]
}
```

## GET /api/QuestXAdmin/GetQuest

Supply one required `questId` of up to 255 characters, for example
`/api/QuestXAdmin/GetQuest?questId=__TEST_J`. HTTP 200 returns the current
published configuration with operational and publication metadata.

```json
{
  "success": true,
  "quest": {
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
        "enabled": false,
        "adminComment": ""
      }
    ],
    "rewards": {
      "guaranteed": [
        {
          "rewardId": "Money",
          "order": 1,
          "enabled": true,
          "adminComment": ""
        }
      ],
      "selectable": [
        {
          "rewardId": "A",
          "order": 1,
          "enabled": true,
          "adminComment": ""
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
          "reputationChange": -250,
          "enabled": true,
          "adminComment": ""
        }
      ]
    },
    "isEnabled": false,
    "questVersion": 1,
    "createdBy": "Tester",
    "modifiedBy": "Tester",
    "publishedBy": "Tester",
    "modifiedAt": "2026-12-14T12:00:00Z",
    "publishedAt": "2026-12-14T12:00:00Z",
    "changeComment": "Initial"
  }
}
```

Preserve ID spelling and JSON key capitalization. The example uses test data.
`questOrder`, `questStepOrder`, `timelineId`, availability dates and staff
metadata may be null. UTC timestamps end in Z with up to six fractional digits.
`resetTimeUTC` is a time of day. Legacy null strings required by the edit
schema are returned as empty strings. Arrays are always present.

Steps are ordered by stage and step ID. Step zones may differ from the main zone.
Group zero appears only in `questReqId`. Advanced requirements use `questId`
for quest references and `factionId` for reputation references. Conditions within
one group use OR and groups combine with AND. Preserve disabled entries and comments.
Read `amount` and `reputationChange` as signed 64-bit integers without passing
through double precision. Configurable faction rules do not imply gameplay support.

## GET /api/QuestXAdmin/GetReferenceData

Takes no parameters. HTTP 200 returns the following fields. Dynamic arrays are
shortened here. Display inactive factions for existing data and disable them
for new selections. Timelines come from the Timeline table. Other game catalogs
such as actions, classes, zones and reward IDs have no authoritative list here.

```json
{
  "success": true,
  "repeatTypes": [
    "Never",
    "Immediate",
    "Cooldown",
    "Daily",
    "Weekly"
  ],
  "availabilityTypes": [
    "Always",
    "FromDate",
    "UntilDate",
    "DateRange"
  ],
  "creditPolicies": [
    "Individual",
    "GroupNearby",
    "GroupZone",
    "Contribution",
    "Alliance"
  ],
  "requirementTypes": [
    "QuestCompleted",
    "QuestNotCompleted",
    "QuestActive",
    "QuestInactive",
    "FactionMinimum",
    "FactionMaximum"
  ],
  "factions": [
    {
      "factionId": "DaraEmpire",
      "factionName": "Dara Empire",
      "isActive": true
    }
  ],
  "timelines": [
    {
      "timelineId": "Command Center",
      "timeline": "Destroy their Command Line"
    }
  ]
}
```

## Errors

Use `errorCode` for localization. For example, an unknown quest returns HTTP 404.

```json
{"success":false,"errorCode":"QUEST_NOT_FOUND","message":"The requested quest does not exist."}
```

| Status | Codes |
|---|---|
| 400 | INVALID_QUERY_PARAMETERS (including duplicate or unknown keys), INVALID_LIST_PARAMETERS, QUEST_ID_REQUIRED |
| 404 | QUEST_NOT_FOUND |
| 405 | METHOD_NOT_ALLOWED (Allow header specifies GET) |
| 500 | INTERNAL_ERROR |
| 503 | DATABASE_BUSY, DATABASE_UNAVAILABLE |
