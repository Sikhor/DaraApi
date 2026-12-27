# QuestXAdmin API

See [PreviewQuestReset and ResetQuestProgress](QuestXReset.md) for completed progress resets using the signed moderator character.

See [PreviewSaveImpact and SaveQuestWithMigration](QuestXMigration.md) for the two migration POST contracts and Windows SQL dependencies.

Remote clients must use HTTPS through Apache. DaraApi accepts HTTP only on loopback.

The eight read endpoints accept GET requests with UTF-8 URL-encoded query parameters and no body.
All QuestXAdmin endpoints require `Authorization: Bearer <JWT>` with the signed
`quest_admin` role and `dara-api` audience. See [token requirements](../README.md#bearer-tokens).
Use integer Unix seconds with `1 <= exp - iat <= 300`. As with DaraAdmin, the
API accepts `iat` up to 30 seconds ahead. It rejects expired tokens immediately
and requires `nbf <= now` when `nbf` is present. Renew tokens before expiration.
Prefix paths below with `https://gameinfo.daraempire.com/api/v001/daraapi`.
Missing or invalid credentials return HTTP 401 with `WWW-Authenticate: Bearer`.
A valid token without that role returns HTTP 403. Both use the error envelope below.

For [POST /api/QuestXAdmin/AdminSyncMobCatalog](MobCatalog.md), send a complete mob snapshot.
The API logs the authenticated character and allows 10 MiB by default.

Quest definition audit records use the server setting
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
Each summary includes `questType` as stored in MySQL, including case and whitespace.
Empty or null values return `""`. The `category` filter still uses `questCategory`.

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
      "questType": "Armor Mission",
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
Every node includes the same `questType` string as in the list contract. The client
maps this value to artwork. Dependency objects are unchanged.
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
      "questType": "",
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
      "questType": "Weapon Mission",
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

## Loot system status and refresh

Both Data Sync operations require a signed `quest_admin` token. Use HTTPS
through Apache and send no query parameters.

| Method and route | Input | MySQL procedure |
| --- | --- | --- |
| `GET /api/QuestXAdmin/GetLootSystemStatus` | No body | `sp_GetLootSystemStatus()` |
| `POST /api/QuestXAdmin/AdminRefreshLootSystem` | `Content-Type: application/json` and `{}` | `sp_RefreshLootSystem()` |

Refresh requires the trusted HTTPS proxy to overwrite `X-Forwarded-Proto` with
`https`. It runs once per accepted request. GET never initiates a refresh.
The procedure manages locking, commit and rollback. Catalog sync continues to
import with retirement disabled. MySQL classifies profiles during import.
Only the explicit refresh action runs the full refresh.

Both endpoints return HTTP 200 with the following fields on success.

```json
{
  "success": true,
  "catalogChanged": false,
  "profilesChanged": false,
  "itemsChanged": false,
  "refreshRequired": false,
  "runId": 4,
  "issueCount": 495,
  "activeMobs": 442,
  "readyMobs": 288,
  "poolEntries": 1871
}
```

All change flags and `refreshRequired` are booleans supplied by MySQL.
The other five fields are nonnegative integers. `runId` can be zero before
the first full refresh. Warnings contribute to `issueCount` and do not turn
a successful operation into a failure. The API omits `CompletedAt`.

The database read timeouts are 15 seconds for status and 30 seconds for
refresh. The HTTP deadlines including queue time are 17 and 32 seconds,
respectively, below Unreal's 20 and 35 seconds. If the client loses the
response or receives `LOOT_REFRESH_OUTCOME_UNKNOWN`, refresh may have committed
or may still be running. Call `GetLootSystemStatus` and inspect `runId` and
`refreshRequired` before deciding to retry. Do not retry POST automatically.

Errors use the standard `success`, `errorCode` and `message` envelope.

| HTTP | Meaning |
| --- | --- |
| 400 | Invalid parameters or refresh body |
| 401 / 403 | Missing or invalid token, insufficient role, or HTTPS required for refresh |
| 405 | Wrong method, with the allowed method in `Allow` |
| 409 | `CATALOG_BUSY` when the catalog lock is busy |
| 413 / 415 | Refresh body over 1 MiB or unsupported media type |
| 500 | Database failure, missing or malformed status row, or unconfirmed refresh |
| 503 | Database unavailable, worker queue full or connection lost |
| 504 | `LOOT_STATUS_TIMEOUT` or `LOOT_REFRESH_OUTCOME_UNKNOWN` |

The API account needs EXECUTE on both procedures. The isolated test uses
only those two grants. Run `python3 -B tests/test_loot_system.py build/DaraApi`
to exercise the routes and real timeouts in a temporary MySQL instance.

## GET /api/QuestXAdmin/GetMobLootOverview

Inspect possible drops for one Unreal DaraMobDataTable row. Send exactly one
`mobId` query parameter containing 1–255 UTF-8 characters, including at least
one non-whitespace character. The API URL-decodes it without trimming or
changing case. Encode a literal plus sign as `%2B`.

```bash
curl --fail-with-body --get \
  -H "Authorization: Bearer ${DARA_API_TOKEN}" \
  --data-urlencode "mobId=KrakenMother" \
  https://gameinfo.daraempire.com/api/v001/daraapi/api/QuestXAdmin/GetMobLootOverview
```

The account needs EXECUTE on `dara.sp_GetMobLootOverview` (SQL SECURITY DEFINER).
The API uses a prepared binding for the single input on the worker connection,
drains procedure results, and clears the binding before reuse. This read only
inspects loot. It never calls `sp_GetLoot` or records an encounter.

### Reading the response

HTTP 200 means the lookup succeeded. Read `overviewStatus` for the business
result. The API passes through MySQL values such as `OK`, `UnknownMob`,
`ProfileNotReady`, `MissingDifficultyRule`, `EmptyPool`, `Ambiguous` and
`NoEligibleDrops`. The independent `resolutionStatus` describes how MySQL
resolved the runtime identity, for example `Unique` or `IdenticalCommon`.
Preserve the distinction between absent metadata (JSON null) and a zero or false value.

These two HTTP 200 responses were observed against the installed procedure.
Status and loot depend on the database snapshot.

```json
{
  "success": true,
  "mobId": "KrakenMother",
  "mobName": "Kraken Mother",
  "mobLevel": 50,
  "difficulty": "RaidBoss",
  "profileCode": "Kraken",
  "overviewStatus": "ProfileNotReady",
  "resolutionStatus": "Unique",
  "hasZoneAliases": false,
  "configuredEquipmentChance": 100.00,
  "configuredDropCount": 4,
  "configuredResourceChance": 100.00,
  "items": []
}
```

```json
{
  "success": true,
  "mobId": "UnknownMob12345",
  "mobName": null,
  "mobLevel": null,
  "difficulty": null,
  "profileCode": null,
  "overviewStatus": "UnknownMob",
  "resolutionStatus": "UnknownMob",
  "hasZoneAliases": false,
  "configuredEquipmentChance": null,
  "configuredDropCount": null,
  "configuredResourceChance": null,
  "items": []
}
```

`items` always contains an array in MySQL order. The API returns all items
without pagination and skips rows with SQL NULL `ItemId`. Each entry has
the following shape, taken from the populated KrakenMother test fixture.

```json
{
  "itemId": "Axe_FleshRipper",
  "itemName": "The Flesh Ripper",
  "itemType": "Weapon",
  "quality": "Hyper",
  "distribution": "Exclusive",
  "dropChance": 50.00000000000000000000,
  "probabilityMethod": "Exact",
  "minAmount": 1,
  "maxAmount": 1,
  "weight": 100,
  "isGuaranteed": false
}
```

All chances are unrounded numeric percentages. A value of 50 means 50%.
Keep `weight` separate from `dropChance`. The formula and the meaning of
`probabilityMethod` come from MySQL. The client can display `Exact`,
`ExactWeighted` or `Estimated4096` as supplied. Item metadata such as
`quality` may be null. `isGuaranteed` and available `hasZoneAliases`
are booleans. Levels, counts and amounts are integers.

Errors use `{"success":false,"errorCode":"...","message":"..."}`.

| HTTP | Meaning |
| --- | --- |
| 400 | INVALID_QUERY_PARAMETERS for missing, invalid, repeated or extra parameters |
| 401 | UNAUTHORIZED for a missing or invalid token |
| 403 | FORBIDDEN without the signed quest_admin role |
| 405 | METHOD_NOT_ALLOWED for methods other than GET |
| 500 | INTERNAL_ERROR for a failed query, malformed result or no result rows |
| 503 | DATABASE_BUSY or DATABASE_UNAVAILABLE |

## GET /api/QuestXAdmin/GetReferenceData

Takes no parameters. HTTP 200 returns the following fields. Dynamic arrays are
shortened here. Display inactive factions for existing data and disable them
for new selections. Timelines come from the Timeline table. Other game catalogs
such as actions, classes, zones and reward IDs have no authoritative list here.

`exclusiveQuestRewards` lists current exclusive assignments only. Each request
reads `sp_QuestAdminGetExclusiveRewards()` and returns the original spelling of
both IDs. No assignments yields `[]`. Repeated identical pairs appear once.
Conflicting owners for one exact item ID or missing IDs produce HTTP 500
(`INTERNAL_ERROR`). A failed lookup fails the request (500 or 503).
Refresh after publication. An existing quest can keep its own reward.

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
  ],
  "exclusiveQuestRewards": [
    {
      "itemId": "BordgerShield000",
      "questId": "MS_DetailedCheckNewArrivals"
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

## Quest write requests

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

### Reward acquisition errors

MySQL enforces acquisition rules. `QUEST_REWARD_NOT_ALLOWED` means the item's
acquisition type disallows quest rewards. `QUEST_REWARD_RESERVED` means a
different quest owns the exclusive reward. For either code, `ValidateQuest`
returns HTTP 200 with `success: true`, `valid: false`, the issue in
`errors[0].code` and `errors[0].message`, and the usual `warnings` array.

The following POST routes return HTTP 422 for either rejection.

- `/api/QuestXAdmin/SaveQuest` (includes publication)
- `/api/QuestXAdmin/PreviewSaveImpact`
- `/api/QuestXAdmin/SaveQuestWithMigration`

```json
{"success":false,"errorCode":"QUEST_REWARD_RESERVED","message":"BordgerShield000 is already assigned to MS_DetailedCheckNewArrivals."}
```

Branch on the code. Display messages may omit identifiers if the database
diagnostic cannot be safely formatted.

### Phase 4 deployment

1. Verify the prepared Phase 4 validation, publication and migration procedures
   are installed. Confirm the API database account can execute
   `CALL sp_QuestAdminGetExclusiveRewards();` and gets `ItemId` and `QuestId`.
   The integration fixtures are for disposable databases only.
2. Run `make build`. Replace the running API using the existing service manager
   or stop the previous background process and run `make StartServerBackground`.
3. Run `make CheckServer` and check `GET /ready`. Through the HTTPS proxy,
   use a moderator token to verify `GET /api/QuestXAdmin/GetReferenceData`
   against the procedure output and exercise `POST /api/QuestXAdmin/ValidateQuest`
   with a known reserved reward on another quest.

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
