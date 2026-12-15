# QuestXAdmin API

Remote clients must use HTTPS through Apache. DaraApi accepts HTTP only on loopback.

The six read endpoints accept GET requests with UTF-8 URL-encoded query parameters and no body.
All nine endpoints require `Authorization: Bearer <JWT>` with the signed
`quest_admin` role and `dara-api` audience. See [token requirements](../README.md#bearer-tokens).
Prefix paths below with `https://gameinfo.daraempire.com/api/v001/daraapi`.
Missing or invalid credentials return HTTP 401 with `WWW-Authenticate: Bearer`.
A valid token without that role returns HTTP 403. Both use the error envelope below.

Audit records use the server setting
`DARA_QUEST_ADMIN_ACTOR` (default `DaraApi`). It identifies the service only. Responses use JSON and `Cache-Control: no-store`.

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

## GET /api/QuestXAdmin/GetQuestTree

Send a GET request with no query parameters or body. HTTP 200 returns the
complete current catalog, including disabled quests. Each quest appears once.
An empty catalog returns `{"success":true,"quests":[]}`. Filters and pagination
parameters return HTTP 400 with `INVALID_QUERY_PARAMETERS`.

```json
{
  "success": true,
  "quests": [
    {
      "questId": "Q0001",
      "questName": "Welcome to Dara",
      "questLevel": 1,
      "questOrder": 1,
      "questZoneId": "Station",
      "questGiver": "Commander",
      "questCategory": "Story",
      "questVersion": 1,
      "isEnabled": true,
      "dependencies": []
    },
    {
      "questId": "Q0002",
      "questName": "First Steps",
      "questLevel": 2,
      "questOrder": null,
      "questZoneId": "Station",
      "questGiver": "Engineer",
      "questCategory": "Story",
      "questVersion": 3,
      "isEnabled": false,
      "dependencies": [
        {"questId": "Q0001", "group": 0, "type": "QuestCompleted", "amount": 1}
      ]
    }
  ]
}
```

Quests are ordered by level, then order (null last within each level), then ID.
Build the tree locally by matching each dependency's `questId` to a catalog
entry. Imported references may point to a missing quest. Independent quests
have an empty `dependencies` array.

Only enabled `QuestCompleted` rules appear here. Group zero represents the
legacy `questReqId`. Entries within a group are alternatives. Read `amount`
as a signed 64-bit integer without converting through floating point.
Use GetQuest for the full set of rules when evaluating eligibility.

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

## GET /api/QuestXAdmin/GetVersions

Supply a single `questId` of up to 255 characters. For example,
`/api/QuestXAdmin/GetVersions?questId=__TEST_J` returns HTTP 200 with
publications ordered by descending version. The newest entry supplies
`currentVersion`. Dates are UTC. Imported publications can have null attribution
and comments. A missing current quest returns HTTP 404 with `QUEST_NOT_FOUND`.

```json
{
  "success": true,
  "questId": "__TEST_J",
  "currentVersion": 2,
  "versions": [
    {
      "questVersion": 2,
      "publishedBy": "DaraApi",
      "publishedAt": "2026-12-14T12:30:00Z",
      "changeComment": "Updated objectives"
    },
    {
      "questVersion": 1,
      "publishedBy": null,
      "publishedAt": "2026-12-14T12:00:00Z",
      "changeComment": null
    }
  ]
}
```

## GET /api/QuestXAdmin/GetVersion

Example request `/api/QuestXAdmin/GetVersion?questId=__TEST_J&version=1`.
Supply the quest ID and a decimal integer from 1 to 2147483647, the range
accepted by the stored procedure's signed INT parameter. Invalid or missing
versions return HTTP 400. An absent snapshot returns HTTP 404 with
`QUEST_VERSION_NOT_FOUND`.

HTTP 200 returns `success: true` and the complete `quest` object shown under
GetQuest, omitting `isEnabled`, `createdBy`, `modifiedBy` and `modifiedAt`.
The definition, steps, requirements, three reward collections and publication
fields all belong to the requested version. Legacy group zero appears only in
`questReqId`. Disabled requirements and rewards are included.

Snapshots are read-only. To republish historical content, review it and submit
the snapshot's `quest` to SaveQuest with the current published version as
`expectedVersion` and a new outer `changeComment`. This creates one new version
and preserves the quest's current enabled state.

## Write requests

Send POST with `Content-Type: application/json`, no query string, and at most
1 MiB of UTF-8 JSON. For validation and saving, use the complete `quest` from
GetQuest. Include all nested settings and all collections, even empty ones.
This example builds the request from an existing quest and validates it through Apache
against the running API. Replace the ID with one in your database.

```bash
base=https://gameinfo.daraempire.com/api/v001/daraapi/api/QuestXAdmin
auth_header() { printf 'Authorization: Bearer %s\n' "$DARA_API_TOKEN"; }
auth_header | curl -H @- -fsSG "$base/GetQuest" --data-urlencode 'questId=__TEST_J' |
  jq -e 'select(.success) | {expectedVersion:.quest.questVersion,changeComment:"Review",quest:.quest}' > quest-request.json
auth_header | curl -H @- -sS -H 'Content-Type: application/json' --data-binary @quest-request.json "$base/ValidateQuest"
```

## POST /api/QuestXAdmin/ValidateQuest

Only `quest` is required. Validation rolls back changes and checks no expected
version. It may advance database counters. A completed check returns HTTP 200
even for invalid configurations. The first database issue appears in `errors`.
Warnings identify faction configuration that lacks runtime support.

```json
{"success":true,"valid":false,"errors":[{"code":"INVALID_QUEST_SETTINGS","message":"Check objectives, reset settings and prerequisites."}],"warnings":[{"code":"FACTION_RUNTIME_UNAVAILABLE","field":"requirements[0]","message":"Faction reputation is currently configuration only."}]}
```

## POST /api/QuestXAdmin/SaveQuest

Use the same envelope as validation. Supply `expectedVersion` as an unsigned
32-bit integer. Use 0 for creation (HTTP 201) or the loaded version for updates
(HTTP 200). Optional outer `changeComment` accepts null or up to 2048 characters.
Client identity, nested publication comments and audit fields are ignored.
Each successful save replaces the full definition and publishes once. Keep
the exact ID spelling. Existing quests retain their enabled state. New quests
default to enabled. Active attempts remain on the accepted version.

```json
{"success":true,"questId":"__TEST_J","questVersion":2,"created":false,"modifiedBy":"DaraApi","modifiedAt":"2026-12-14T12:30:00Z"}
```

On HTTP 409, reload and reconcile edits before resubmitting. The current version
and modifier come from a separate read and may be absent if that read fails.
After an ambiguous connection failure, check the current state before retrying.

```json
{"success":false,"errorCode":"QUEST_VERSION_CONFLICT","message":"The quest has changed. Reload before saving.","expectedVersion":1,"currentVersion":2,"modifiedBy":"DaraApi"}
```

## POST /api/QuestXAdmin/SetEnabled

Send a quest ID and a JSON boolean. Repeating the setting is safe. Disabling
blocks new offers and leaves active attempts and publication history intact.

```json
{"questId":"__TEST_J","isEnabled":false}
```

HTTP 200 reports the current state from a read after the change.

```json
{"success":true,"questId":"__TEST_J","isEnabled":false,"questVersion":2}
```

## Errors

Use `errorCode` for localization. For example, an unknown quest returns HTTP 404.

```json
{"success":false,"errorCode":"QUEST_NOT_FOUND","message":"The requested quest does not exist."}
```

| Status | Codes |
|---|---|
| 400 | INVALID_QUERY_PARAMETERS (including duplicate or unknown keys), INVALID_LIST_PARAMETERS, QUEST_ID_REQUIRED, INVALID_QUEST_VERSION, INVALID_REQUEST, EXPECTED_VERSION_REQUIRED, INVALID_CHANGE_COMMENT |
| 401 | UNAUTHORIZED |
| 403 | FORBIDDEN |
| 404 | QUEST_NOT_FOUND, QUEST_VERSION_NOT_FOUND |
| 405 | METHOD_NOT_ALLOWED (Allow header specifies GET or POST) |
| 409 | QUEST_ALREADY_EXISTS, QUEST_ID_RESERVED, QUEST_ID_MISMATCH, QUEST_VERSION_CONFLICT |
| 413 | PAYLOAD_TOO_LARGE |
| 415 | UNSUPPORTED_MEDIA_TYPE |
| 422 | INVALID_QUEST_CONFIGURATION, INVALID_QUEST_DEFINITION, INVALID_QUEST_STEP, INVALID_QUEST_SETTINGS, INVALID_FIELD_VALUE, DUPLICATE_QUEST_ENTRY, CIRCULAR_QUEST_REQUIREMENT, UNKNOWN_OR_INACTIVE_FACTION, INVALID_FACTION_REWARD, INVALID_REWARD_LIST, INVALID_REQUIREMENT |
| 500 | INTERNAL_ERROR |
| 503 | DATABASE_BUSY, DATABASE_UNAVAILABLE |
