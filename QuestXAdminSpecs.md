# Dara Empire — QuestXAdmin REST API Implementation

## 1. Project context

Dara Empire is an Unreal Engine 5.8 multiplayer MMORPG.

The game uses a REST backend connected to a MySQL 8.4 database.

An existing quest system is already operational. We are gradually replacing its REST and Unreal interfaces with an extended quest system called QuestX.

The database implementation of the extended quest system has already been completed and tested separately.

Your task is to implement the new QuestXAdmin REST API in this repository.

The API will later be consumed by an Unreal Engine administration widget that allows authorized game moderators to create, edit, validate and manage quests directly inside the game.

## 2. Working instructions

Work in REVIEW-FIRST mode.

Before modifying files:

1. Analyze the existing REST project.
2. Identify the programming language, framework and architecture.
3. Identify existing quest-related endpoints.
4. Identify existing authentication and moderator authorization mechanisms.
5. Identify database access conventions.
6. Review the supplied SQL scripts and stored procedures.
7. Explain the proposed implementation.
8. List all files that would be modified or created.
9. Wait for explicit approval.

After approval, implement changes in small, reviewable steps.

Do not perform unrelated refactoring.

Do not modify existing REST endpoints or change their behavior.

Do not modify the supplied SQL scripts without discussing the required database changes first.

Do not run destructive database operations.

Do not commit, push or deploy changes automatically.

Follow any existing repository-specific development instructions.

## 3. Naming convention

All new quest administration REST endpoints must use:

QuestXAdmin

All future player-facing quest endpoints will use:

QuestX

Examples:

/api/QuestXAdmin/GetQuests
/api/QuestXAdmin/GetQuest
/api/QuestXAdmin/SaveQuest

Future gameplay endpoints:

/api/QuestX/GetQuest
/api/QuestX/StartQuest
/api/QuestX/UpdateQuestStep

The existing quest REST endpoints must remain operational during migration.

Use QuestXAdmin as the prefix for new controllers, services, repositories and administration-specific DTOs where appropriate.

Use QuestX for shared quest definition DTOs that may later also be used by the gameplay API.

Adapt the implementation to the existing project's naming conventions while preserving these identifiers.

## 4. Database references

The following SQL files are supplied as the authoritative database implementation.

- MySQLCreateFactions.sql
- MySQLCreateQuests.sql
- MySQLTestQuestPersistence.sql

Read these files carefully before implementing the REST API.

MySQLCreateFactions.sql is a prerequisite for MySQLCreateQuests.sql.

The database uses MySQL 8.4 and InnoDB.

The quest SQL module supports:

- Installation on an empty database
- Installation over an existing database
- Repeated installation
- Versioned quest definitions
- Character quest lifecycle
- Advanced quest objectives
- Quest requirements
- Faction requirements
- Multiple reward choices
- Guaranteed rewards
- Faction reputation rewards
- Quest availability settings
- Group quest configuration
- Failure conditions
- Administration metadata
- Atomic administration saves
- Concurrent modification protection

The database implementation through Change 2J has passed 166 regression assertions twice, including tests with different session time zones.

Additional tests have verified simultaneous moderator saves and migration of populated databases.

The SQL scripts are reference material for this implementation.

Do not independently redesign the database architecture.

## 5. Administration workflow

The administration workflow should remain simple.

Approximately two moderators are expected to work on quests.

The intended workflow is:

1. Open the Quest Administration Widget.
2. Search or select an existing quest.
3. Load the complete quest configuration.
4. Edit quest properties, objectives, requirements and rewards.
5. Optionally validate the configuration.
6. Save the quest.
7. The new quest version immediately becomes the current published version.

There is no requirement for:

- Draft tables
- Approval workflows
- Separate publishing actions
- Editing locks
- Check-out or check-in mechanisms
- Complicated moderation pipelines

A simple expected-version check prevents accidental concurrent overwrites.

Existing characters who accepted an earlier quest version continue using their original version.

## 6. Database architecture

### Current quest configuration

| Table | Purpose |
|---|---|
| Quests | Current quest configuration and administration metadata |
| QuestSteps | Current quest objectives |
| QuestTimeline | Quest timeline assignment |
| Timeline | Available timelines |

### Published quest definitions

| Table | Purpose |
|---|---|
| QuestVersions | Published quest definitions |
| QuestStepVersions | Published quest objectives |
| QuestRequirements | Version-specific requirements |
| QuestRewardChoices | Guaranteed and selectable rewards |
| QuestFactionRewards | Faction reputation rewards |

### Reference data

| Table | Purpose |
|---|---|
| Factions | Available factions |

### Character state

| Table | Purpose |
|---|---|
| CharacterQuests | Character quest attempts |
| CharacterQuestSteps | Character objective progress |
| CharacterQuestHistory | Historical quest attempts |

The QuestXAdmin REST API must never directly modify character quest progress.

Historical quest versions must remain immutable through this API.

## 7. Available administration stored procedures

Change 2J introduced a dedicated database interface for the new administration REST API.

These procedures should be used wherever applicable.

### 7.1 List quests

```sql
CALL sp_QuestAdminList(
    pSearch,
    pZoneId,
    pGiver,
    pCategory,
    pEnabled,
    pPage,
    pPageSize
);
```

Parameters:

| Parameter | Type | Description |
|---|---|---|
| pSearch | VARCHAR(255) | Search QuestId or QuestName |
| pZoneId | VARCHAR(255) | Filter by QuestZoneId |
| pGiver | VARCHAR(255) | Filter by QuestGiver |
| pCategory | VARCHAR(64) | Filter by QuestCategory |
| pEnabled | BOOLEAN | Filter enabled or disabled quests |
| pPage | INT | Page number starting at 1 |
| pPageSize | INT | Page size between 1 and 200 |

NULL means no filter.

Default page is 1.

Default page size is 50.

Example:

```sql
CALL sp_QuestAdminList(
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    1,
    50
);
```

The procedure returns two result sets.

Result set 1:

- Total

Result set 2:

- QuestId
- QuestName
- QuestGiver
- QuestZoneId
- QuestCategory
- QuestDifficulty
- QuestLevel
- QuestVersion
- IsEnabled
- QuestDevStatus
- CreatedBy
- ModifiedBy
- ModifiedAt
- StepCount

The total must remain available when the requested page is empty.

### 7.2 Get complete quest configuration

```sql
CALL sp_QuestAdminGet(pId);
```

Example:

```sql
CALL sp_QuestAdminGet('RestorePower');
```

This procedure returns six result sets in the following order.

1. Published quest definition and administration metadata
2. Published quest steps
3. Advanced quest requirements
4. Guaranteed rewards
5. Selectable rewards
6. Faction reputation rewards

The REST API must combine these six result sets into one nested JSON quest definition.

The third result set excludes requirement group zero.

Group zero is represented separately by QuestReqId in the quest definition.

The procedure includes disabled requirements and rewards.

The procedure raises QUEST_NOT_FOUND when the requested quest does not exist.

### 7.3 Save a complete quest

```sql
CALL sp_QuestAdminSave(
    pQuest,
    pExpectedVersion,
    pModerator,
    pChangeComment
);
```

Parameter types:

- pQuest JSON
- pExpectedVersion INT UNSIGNED
- pModerator VARCHAR(255)
- pChangeComment VARCHAR(2048)

Example for a new quest:

```sql
CALL sp_QuestAdminSave(
    @questJson,
    0,
    'Admin',
    'Initial creation'
);
```

Example for updating version 3:

```sql
CALL sp_QuestAdminSave(
    @questJson,
    3,
    'Admin',
    'Adjusted objectives and rewards'
);
```

The pQuest parameter contains the complete quest configuration JSON object described later in this document.

The procedure performs an atomic transaction covering:

- Quest definition
- Quest steps
- Timeline assignment
- Quest requirements
- Guaranteed rewards
- Selectable rewards
- Faction rewards
- Validation
- Expected-version checking
- Publication of exactly one new version
- Administration metadata

The procedure returns one result row containing:

- QuestId
- QuestVersion
- Created
- ModifiedBy
- ModifiedAt

Important behavior:

- Expected version 0 creates a new quest.
- Existing quests require their current published version.
- Existing quest IDs cannot be renamed.
- QuestId spelling and case must be preserved.
- Updating an existing quest preserves its current IsEnabled setting.
- Creating a quest defaults IsEnabled to true when omitted.
- Failed saves roll back all configuration changes.
- Existing character progress remains unchanged.
- Historical quest versions remain unchanged.
- QuestDevStatus Void cannot be submitted through this procedure.

The REST API must use this procedure directly.

Do not implement quest saving through several independent SQL calls.

Do not call sp_QuestAdminPublish after sp_QuestAdminSave.

The save procedure already publishes the new version.

### 7.4 Validate a quest

```sql
CALL sp_QuestAdminValidate(pQuest);
```

Example:

```sql
CALL sp_QuestAdminValidate(@questJson);
```

The procedure uses the same internal configuration and publication validation logic as the save procedure.

It rolls back all configuration changes.

It returns one result row:

- Valid
- Issue

Example valid result:

```json
{
  "valid": true,
  "issue": null
}
```

Example invalid result:

```json
{
  "valid": false,
  "issue": "INVALID_QUEST_CONFIGURATION"
}
```

The procedure currently returns the first database validation failure.

The REST layer can provide additional field-specific validation errors.

Validation does not reserve a quest ID or guarantee that a later save will succeed.

Expected-version checking occurs during SaveQuest.

Database validation can advance auto-increment counters without persisting quest configuration changes. This is expected.

### 7.5 Enable or disable a quest

```sql
CALL sp_QuestAdminSetEnabled(
    pId,
    pEnabled,
    pModerator
);
```

Example:

```sql
CALL sp_QuestAdminSetEnabled(
    'RestorePower',
    FALSE,
    'Admin'
);
```

Behavior:

- Disabled quests disappear from new quest offers.
- New characters cannot accept disabled quests.
- Existing active attempts remain playable.
- Enabling or disabling does not publish a new version.
- Repeating the same setting is harmless.
- The authenticated moderator is recorded when the setting changes.

The procedure does not provide a complete quest response.

If response metadata is required, retrieve the current quest information after the procedure completes.

### 7.6 Get published versions

```sql
CALL sp_QuestGetVersions(pId);
```

Returns published quest versions in descending version order.

### 7.7 Get a historical version

```sql
CALL sp_QuestGetVersion(
    pId,
    pVersion
);
```

Returns three result sets:

1. Quest version
2. Quest step versions
3. Requirements

This procedure also includes legacy requirement group zero.

Map group zero to questReqId and exclude it from the editable advanced requirements array.

Additionally call:

```sql
CALL sp_QuestGetRewards(
    pId,
    pVersion
);
```

This returns three additional result sets:

1. Guaranteed rewards
2. Selectable rewards
3. Faction reputation rewards

Always supply the explicitly requested historical version to both procedures.

Historical versions are read-only.

### 7.8 Get factions

```sql
CALL sp_FactionGetAll();
```

Use this procedure to retrieve faction reference data dynamically.

### 7.9 Internal procedures

Do not expose or directly call internal quest administration procedures from the REST API.

In particular:

- sp_QuestAdminApplyInternal
- sp_QuestSnapshotInternal

These are database implementation details.

### 7.10 Transaction handling

The administration stored procedures manage their own transactions.

Call them outside application-managed database transactions.

Review any existing automatic transaction middleware in the REST project and ensure it does not interfere with these procedures.

Use UTC database sessions.

Make sure the database driver supports multiple result sets and consumes all result sets before returning a connection to the connection pool.

Use parameterized database commands.

Never construct stored procedure calls through string concatenation.

## 8. Required REST endpoints

Implement the following endpoints.

| Method | Endpoint | Purpose |
|---|---|---|
| GET | /api/QuestXAdmin/GetQuests | List and search quests |
| GET | /api/QuestXAdmin/GetQuest | Load a complete quest configuration |
| GET | /api/QuestXAdmin/GetReferenceData | Load configuration reference data |
| POST | /api/QuestXAdmin/ValidateQuest | Validate a quest configuration |
| POST | /api/QuestXAdmin/SaveQuest | Create or update a quest |
| POST | /api/QuestXAdmin/SetEnabled | Enable or disable a quest |
| GET | /api/QuestXAdmin/GetVersions | List historical quest versions |
| GET | /api/QuestXAdmin/GetVersion | Load a historical version |

Do not implement a delete endpoint.

Disabling quests is sufficient for normal administration.

Do not implement player gameplay endpoints as part of this task.

## 9. GET GetQuests

```http
GET /api/QuestXAdmin/GetQuests
```

Optional query parameters:

| Parameter | Type | Default |
|---|---|---|
| search | string | null |
| zoneId | string | null |
| questGiver | string | null |
| category | string | null |
| enabled | boolean | null |
| page | integer | 1 |
| pageSize | integer | 50 |

Example:

```http
GET /api/QuestXAdmin/GetQuests?search=Power&page=1&pageSize=50
```

Database procedure:

```sql
CALL sp_QuestAdminList(
    pSearch,
    pZoneId,
    pGiver,
    pCategory,
    pEnabled,
    pPage,
    pPageSize
);
```

Example response:

```json
{
  "success": true,
  "total": 123,
  "page": 1,
  "pageSize": 50,
  "quests": [
    {
      "questId": "RestorePower",
      "questName": "Restore the Power",
      "questGiver": "EngineerJackson",
      "questZoneId": "MiningStation",
      "questCategory": "Story",
      "questDifficulty": "Normal",
      "questLevel": 5,
      "questVersion": 3,
      "isEnabled": true,
      "questDevStatus": "Ready",
      "stepCount": 2,
      "createdBy": "Admin",
      "modifiedBy": "Moderator1",
      "modifiedAt": "2026-12-14T12:30:00Z"
    }
  ]
}
```

The endpoint must return a lightweight quest list.

Do not load all quest objectives and rewards for every quest in this endpoint.

Disabled quests must be visible to administrators.

## 10. GET GetQuest

```http
GET /api/QuestXAdmin/GetQuest?questId=RestorePower
```

Database procedure:

```sql
CALL sp_QuestAdminGet('RestorePower');
```

Return the complete quest definition.

The returned quest object must also be suitable for submission to SaveQuest after editing.

### Complete quest JSON structure

```json
{
  "success": true,
  "quest": {
    "questId": "RestorePower",
    "questVersion": 3,
    "questName": "Restore the Power",
    "questDescription": "Repair the power supply.",
    "shortDescription": "Restore station power.",
    "successMsg": "Power has been restored.",
    "completionDescription": "The station is operational again.",
    "failureMessage": "The repair failed.",

    "questGiver": "EngineerJackson",
    "questZoneId": "MiningStation",
    "questOrder": 10,
    "questType": "Mission",
    "questCategory": "Story",
    "questDifficulty": "Normal",
    "questPriority": 1,
    "questLevel": 5,
    "questXP": 1000,
    "questDevStatus": "Ready",
    "restrictedClass": "",
    "timelineId": "",
    "questReqId": "",

    "questIconId": "IconRepair",
    "questImageId": "ImagePowerStation",

    "isEnabled": true,

    "journal": {
      "showInJournal": true,
      "canAbandon": true,
      "autoTrack": true
    },

    "repeat": {
      "repeatType": "Cooldown",
      "repeatCooldownSeconds": 1800,
      "resetTimeUTC": "04:00:00",
      "resetWeekday": 0
    },

    "timing": {
      "timeLimitSeconds": 3600,
      "allowRetry": true,
      "retryCooldownSeconds": 300
    },

    "availability": {
      "availabilityType": "Always",
      "availableFrom": null,
      "availableUntil": null,
      "expireOnAvailabilityEnd": false
    },

    "group": {
      "recommendedPlayers": 2,
      "requiredGroupSize": 1,
      "canShare": true,
      "creditPolicy": "GroupNearby",
      "creditRadius": 2000,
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
        "questStepName": "Collect power cables",
        "questStepDescription": "Collect five power cables.",
        "questStepSuccessMsg": "All cables collected.",
        "action": "Loot",
        "itemName": "PowerCable",
        "actionReceiver": "",
        "neededItems": 5,
        "questStepZoneId": "MiningStation",
        "questStepArea": "Warehouse",
        "objectiveGroup": 0,
        "isOptional": false,
        "isHidden": false,
        "isBonus": false,
        "bonusXP": 0,
        "bonusRewardId": ""
      },
      {
        "questStepId": 2,
        "questStepOrder": 2,
        "questStepName": "Repair the generator",
        "questStepDescription": "Repair the main generator.",
        "questStepSuccessMsg": "Generator repaired.",
        "action": "Interact",
        "itemName": "",
        "actionReceiver": "MainGenerator",
        "neededItems": 1,
        "questStepZoneId": "ReactorZone",
        "questStepArea": "GeneratorRoom",
        "objectiveGroup": 0,
        "isOptional": false,
        "isHidden": false,
        "isBonus": false,
        "bonusXP": 0,
        "bonusRewardId": ""
      }
    ],

    "requirements": [
      {
        "group": 1,
        "type": "QuestCompleted",
        "questId": "WelcomeToStation",
        "amount": 1,
        "enabled": true,
        "adminComment": ""
      },
      {
        "group": 2,
        "type": "FactionMinimum",
        "factionId": "DaraEmpire",
        "amount": 5000,
        "enabled": false,
        "adminComment": "Future reputation requirement"
      }
    ],

    "rewards": {
      "guaranteed": [
        {
          "rewardId": "Credits1000",
          "order": 1,
          "enabled": true,
          "adminComment": ""
        }
      ],
      "selectable": [
        {
          "rewardId": "RepairTool",
          "order": 1,
          "enabled": true,
          "adminComment": ""
        },
        {
          "rewardId": "EnergyShield",
          "order": 2,
          "enabled": true,
          "adminComment": ""
        }
      ],
      "factionRewards": [
        {
          "factionId": "DaraEmpire",
          "reputationChange": 250,
          "enabled": true,
          "adminComment": ""
        }
      ]
    },

    "createdBy": "Admin",
    "modifiedBy": "Moderator1",
    "modifiedAt": "2026-12-14T12:30:00Z",
    "publishedBy": "Moderator1",
    "publishedAt": "2026-12-14T12:30:00Z",
    "changeComment": "Added a second objective."
  }
}
```

The example identifiers and action values are illustrative.

Use actual identifiers supported by Dara Empire.

## 11. JSON mapping requirements

The JSON property names are important because sp_QuestAdminSave and sp_QuestAdminValidate consume this JSON structure directly.

Review the JSON_SCHEMA_VALID definition inside sp_QuestAdminApplyInternal in MySQLCreateQuests.sql.

Use MySQLTestQuestPersistence.sql section 2J as a working example of a complete accepted JSON configuration.

### Naming

Use camelCase JSON property names.

Pay particular attention to:

- questXP
- bonusXP
- resetTimeUTC
- questStepId
- questStepZoneId
- factionId
- reputationChange

Do not accidentally serialize questXP as questXp or resetTimeUTC as resetTimeUtc.

Use explicit JSON property annotations where necessary.

### Nested objects

Map database fields into the appropriate nested objects:

- journal
- repeat
- timing
- availability
- group
- failure
- rewards

These objects must be present in complete save requests.

### Boolean values

Return and submit real JSON boolean values.

Correct:

```json
{
  "isEnabled": true
}
```

Incorrect:

```json
{
  "isEnabled": 1
}
```

The MySQL JSON schema distinguishes boolean values from numeric values.

### Collections

Always return arrays.

Use empty arrays when a collection is empty.

A quest without rewards must still contain:

```json
{
  "rewards": {
    "guaranteed": [],
    "selectable": [],
    "factionRewards": []
  }
}
```

The requirements array must also be present.

Do not omit disabled requirements or rewards.

Preserve administrator comments and ordering.

### Date and time values

Use UTC ISO 8601 timestamps.

Examples:

```json
{
  "availableFrom": "2026-12-01T00:00:00Z",
  "availableUntil": "2027-01-01T00:00:00Z"
}
```

The SQL save interface accepts UTC timestamps ending in Z with up to six fractional digits.

Use JSON null for unset availability dates.

ResetTimeUTC uses a time-only string.

Example:

```json
{
  "resetTimeUTC": "04:00:00"
}
```

### Nullable fields

Preserve nullable database values where supported.

Examples:

- questOrder
- questStepOrder
- timelineId
- availableFrom
- availableUntil
- createdBy
- modifiedBy
- modifiedAt
- publishedBy
- changeComment

Legacy imported quests may have unknown administration metadata.

### Quest requirements mapping

Database fields:

- RequirementGroup
- RequirementType
- RequiredId
- RequiredAmount
- IsEnabled
- AdminComment

Map these into:

- group
- type
- questId or factionId
- amount
- enabled
- adminComment

Use factionId for FactionMinimum and FactionMaximum.

Use questId for quest-based requirements.

Do not submit database row IDs as editable configuration fields.

### Reward mapping

Database fields:

- RewardId
- RewardOrder
- IsEnabled
- AdminComment

Map these into:

- rewardId
- order
- enabled
- adminComment

Use the result set to determine whether the reward belongs in guaranteed or selectable.

Do not include additional database fields in individual reward JSON objects.

The SQL reward schema rejects additional properties.

### Faction reward mapping

Database fields:

- FactionId
- ReputationChange
- IsEnabled
- AdminComment

Map these into:

- factionId
- reputationChange
- enabled
- adminComment

### Numeric precision

Preserve signed 64-bit reputation values and requirement amounts.

Review the existing framework's handling of large JSON integers.

Avoid silently converting integer identifiers and amounts through floating-point representations.

### Legacy fields

QuestRepeatable is derived from repeat.repeatType.

RewardId is derived from the first enabled selectable reward.

The new configuration should use the structured repeat and rewards objects.

QuestReqId remains supported as the legacy prerequisite.

Avoid maintaining conflicting copies of derived fields.

## 12. POST SaveQuest

```http
POST /api/QuestXAdmin/SaveQuest
Content-Type: application/json
```

Request structure:

```json
{
  "expectedVersion": 3,
  "changeComment": "Adjusted objectives and rewards.",
  "quest": {
    "questId": "RestorePower"
  }
}
```

The quest object above is abbreviated.

The actual request must contain the complete quest configuration described in section 10.

The API extracts the quest object and passes it as pQuest.

Do not pass the entire REST request envelope as pQuest.

Database call:

```sql
CALL sp_QuestAdminSave(
    pQuest,
    pExpectedVersion,
    pModerator,
    pChangeComment
);
```

Parameter mapping:

| Database parameter | Source |
|---|---|
| pQuest | Request quest object |
| pExpectedVersion | Request expectedVersion |
| pModerator | Authenticated moderator identity |
| pChangeComment | Request changeComment |

The moderator must never be supplied by the client as an authoritative identity.

### New quests

Use:

```json
{
  "expectedVersion": 0,
  "changeComment": "Initial creation"
}
```

A successful creation returns HTTP 201.

### Existing quests

Use the current published version returned by GetQuest.

A successful update returns HTTP 200.

### Successful response

```json
{
  "success": true,
  "questId": "RestorePower",
  "questVersion": 4,
  "created": false,
  "modifiedBy": "Moderator1",
  "modifiedAt": "2026-12-14T13:00:00Z"
}
```

### Concurrent modification

The database checks the expected version inside the save transaction.

When a different moderator has already changed the quest, return HTTP 409.

Example:

```json
{
  "success": false,
  "errorCode": "QUEST_VERSION_CONFLICT",
  "message": "The quest has been modified by another moderator.",
  "expectedVersion": 3,
  "currentVersion": 4,
  "modifiedBy": "Moderator2"
}
```

The current version and moderator can be retrieved through a separate read after the failed save when necessary.

Do not automatically retry with the newest version.

The moderator must decide whether to reload the latest configuration.

### Full replacement behavior

SaveQuest is a complete definition replacement.

The client must submit all editable configuration fields.

Do not silently populate missing required collections with empty arrays on update.

Doing so could accidentally erase existing rewards or requirements.

The SQL procedure already rejects missing required collections.

Preserve this protection in the REST layer.

### Read-only fields

The following fields are server-controlled:

- questVersion
- createdBy
- modifiedBy
- modifiedAt
- publishedBy
- publishedAt

These fields may be present in a configuration returned by GetQuest.

Do not trust client-supplied values for them.

The change comment for a new publication comes from the outer request.

### Enabled status

For existing quests, changing isEnabled through SaveQuest must have no effect.

Use SetEnabled for operational enable and disable changes.

This behavior is already implemented in the SQL procedure.

## 13. POST ValidateQuest

```http
POST /api/QuestXAdmin/ValidateQuest
Content-Type: application/json
```

Accept the same request envelope as SaveQuest.

Pass its quest object to:

```sql
CALL sp_QuestAdminValidate(pQuest);
```

Validation must not publish or persist quest changes.

Example response:

```json
{
  "success": true,
  "valid": false,
  "errors": [
    {
      "code": "INVALID_NEEDED_ITEMS",
      "field": "steps[0].neededItems",
      "message": "Needed items must be greater than zero."
    }
  ],
  "warnings": [
    {
      "code": "FACTION_RUNTIME_UNAVAILABLE",
      "field": "requirements[1]",
      "message": "Faction reputation requirements are currently configuration only."
    }
  ]
}
```

A completed validation request returns HTTP 200 even when the submitted configuration is invalid.

Malformed JSON and authorization failures use the appropriate HTTP errors.

The database currently reports the first validation failure.

Translate database validation failures into appropriate safe API messages.

Additional REST validation can provide more precise field paths.

If the field cannot be reliably determined, use a general validation error.

Do not invent a field path.

SaveQuest must independently enforce validation even if ValidateQuest was previously called.

## 14. POST SetEnabled

```http
POST /api/QuestXAdmin/SetEnabled
Content-Type: application/json
```

Request:

```json
{
  "questId": "RestorePower",
  "isEnabled": false
}
```

Database procedure:

```sql
CALL sp_QuestAdminSetEnabled(
    pId,
    pEnabled,
    pModerator
);
```

Response:

```json
{
  "success": true,
  "questId": "RestorePower",
  "isEnabled": false,
  "questVersion": 4
}
```

Retrieve current metadata after the operation if required by the response contract.

The endpoint must not create another quest version.

Do not cancel existing character attempts.

Do not delete character progress.

## 15. GET GetReferenceData

```http
GET /api/QuestXAdmin/GetReferenceData
```

This endpoint provides available configuration values for selection controls in Unreal Engine.

Example response:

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
  ]
}
```

Use the stored procedure:

```sql
CALL sp_FactionGetAll();
```

Return factions dynamically.

Inactive factions should remain identifiable when displaying existing configurations.

Prevent moderators from selecting unsupported inactive factions for new requirements.

Additionally investigate whether the existing backend provides authoritative reference data for:

- Quest categories
- Quest difficulties
- Quest development statuses
- Quest types
- Quest actions
- Character classes
- Quest giver IDs
- Zone IDs
- Reward IDs
- Timelines

Reuse existing data sources where available.

Some reference data may currently be maintained exclusively inside Unreal Engine.

Do not invent database tables or configuration values for these.

Report unavailable reference data during the review.

## 16. GET GetVersions

```http
GET /api/QuestXAdmin/GetVersions?questId=RestorePower
```

Database call:

```sql
CALL sp_QuestGetVersions('RestorePower');
```

Response:

```json
{
  "success": true,
  "questId": "RestorePower",
  "currentVersion": 3,
  "versions": [
    {
      "questVersion": 3,
      "publishedBy": "Moderator1",
      "publishedAt": "2026-12-14T12:30:00Z",
      "changeComment": "Adjusted rewards."
    },
    {
      "questVersion": 2,
      "publishedBy": "Admin",
      "publishedAt": "2026-12-13T10:00:00Z",
      "changeComment": "Added second objective."
    },
    {
      "questVersion": 1,
      "publishedBy": "Admin",
      "publishedAt": "2026-12-12T09:00:00Z",
      "changeComment": "Initial creation."
    }
  ]
}
```

Return historical versions in descending version order.

Preserve null administration metadata for imported versions.

Return HTTP 404 when the requested quest does not exist.

## 17. GET GetVersion

```http
GET /api/QuestXAdmin/GetVersion?questId=RestorePower&version=2
```

Database calls:

```sql
CALL sp_QuestGetVersion('RestorePower', 2);
CALL sp_QuestGetRewards('RestorePower', 2);
```

Combine the result sets into the same quest definition structure used by GetQuest.

Map legacy requirement group zero consistently.

Return the requested historical definition.

Current operational metadata such as IsEnabled is not part of a historical snapshot.

If current operational metadata is included, clearly distinguish it from historical version data.

Do not present current metadata as historical information.

Historical versions are read-only.

A future Unreal widget may allow the moderator to load an old configuration and save its content as a new version.

A dedicated rollback endpoint is unnecessary.

## 18. Quest requirement semantics

The existing requirement system uses grouped conditions.

Requirements inside the same group use OR.

Different groups use AND.

Example:

| Group | Type | Target | Amount |
|---|---|---|---|
| 1 | QuestCompleted | QuestA | 1 |
| 1 | QuestCompleted | QuestB | 1 |
| 2 | QuestCompleted | QuestC | 1 |
| 3 | FactionMinimum | DaraEmpire | 5000 |

Intended configuration:

```text
(QuestA OR QuestB)
AND QuestC
AND DaraEmpire reputation >= 5000
```

Supported requirement types:

- QuestCompleted
- QuestNotCompleted
- QuestActive
- QuestInactive
- FactionMinimum
- FactionMaximum

Rules:

- Group zero is reserved for the legacy QuestReqId.
- Advanced requirement groups start at 1.
- QuestCompleted supports a required completion count.
- Other quest-state requirements use an amount of 1.
- Faction requirements require an explicit reputation amount.
- Disabled requirements must remain editable and preserved.
- Circular quest requirements must be rejected.
- Referenced quests and factions must be validated.

Character faction reputation runtime support has not yet been implemented.

Faction requirements are currently configuration-only.

Allow moderators to configure them without claiming that the current gameplay server already evaluates them.

## 19. Quest objective configuration

The database supports extended quest objectives.

Properties include:

- questStepId
- questStepOrder
- questStepName
- questStepDescription
- questStepSuccessMsg
- action
- itemName
- actionReceiver
- neededItems
- questStepZoneId
- questStepArea
- objectiveGroup
- isOptional
- isHidden
- isBonus
- bonusXP
- bonusRewardId

Preserve the following semantics:

- QuestStepId identifies an objective within a quest.
- QuestStepOrder determines objective stages.
- Multiple objectives can share the same order.
- ObjectiveGroup supports grouped objectives.
- Optional objectives are supported.
- Hidden objectives are supported.
- Bonus objectives are supported.
- Bonus objectives are optional.
- Every quest requires at least one required objective.
- NeededItems must be positive.
- QuestStepIds must be unique within a quest.

Use the existing stored procedure validation as the authoritative implementation.

QuestZoneId and QuestStepZoneId are informational fields for the UI.

A quest can have objectives located in different zones.

Do not enforce that all objectives must use the quest's main zone.

Do not introduce gameplay zone enforcement in the REST API.

## 20. Reward configuration

The quest system supports three reward categories.

### Guaranteed rewards

All enabled guaranteed rewards are intended to be granted.

### Selectable rewards

The character will eventually choose one enabled reward from the available choices.

### Faction reputation rewards

A quest can increase or decrease reputation with one or more factions.

Additionally, bonus objectives support:

- BonusXP
- BonusRewardId

The administration API manages configuration only.

Do not grant rewards through this administration API.

Do not modify character currency, inventory, experience or faction reputation.

The existing gameplay interface continues using the first enabled selectable reward for backward compatibility until the new gameplay API is implemented.

The administration API must always load and save the complete reward configuration.

## 21. Configuration-only features

Some database functionality is already prepared for future Unreal gameplay implementation.

This includes features such as:

- Character faction reputation requirements
- Faction reputation rewards
- Multiple selectable rewards
- Advanced group credit policies
- Certain advanced objective behaviors
- Additional failure conditions

The administration API must support storing and retrieving these configurations.

Do not assume that every configurable feature is already implemented by the existing Unreal gameplay server.

Do not implement gameplay logic in the administration REST API.

## 22. Authentication and authorization

All QuestXAdmin endpoints require authenticated moderator or administrator access.

This includes read-only endpoints.

Review and reuse the project's existing authentication and authorization mechanisms.

Requirements:

- Authenticate the request.
- Verify moderator or administrator permissions server-side.
- Derive the moderator identity from the authenticated user.
- Never trust a client-supplied moderator name.
- Never trust client-supplied administration metadata.
- Never expose database credentials.
- Never expose raw database exceptions to clients.
- Use parameterized database commands.
- Use the existing application's secure logging conventions.

The Unreal widget is a client interface.

Authorization must be enforced by the REST backend.

If the existing authentication system cannot identify moderators securely, explain the problem during review before implementing an alternative.

## 23. Error handling

Recommended HTTP status codes:

| HTTP status | Meaning |
|---|---|
| 200 | Successful operation |
| 201 | Quest created |
| 400 | Malformed request or invalid query parameters |
| 401 | Authentication required |
| 403 | Insufficient permissions |
| 404 | Quest or version does not exist |
| 409 | Duplicate quest ID or version conflict |
| 422 | Invalid quest configuration during save |
| 500 | Unexpected internal error |

Use a consistent error response.

Example:

```json
{
  "success": false,
  "errorCode": "QUEST_NOT_FOUND",
  "message": "The requested quest does not exist."
}
```

Known database errors include:

| Database error | Recommended HTTP status |
|---|---|
| QUEST_NOT_FOUND | 404 |
| QUEST_ALREADY_EXISTS | 409 |
| QUEST_VERSION_CONFLICT | 409 |
| QUEST_ID_RESERVED | 409 |
| QUEST_ID_MISMATCH | 409 |
| EXPECTED_VERSION_REQUIRED | 400 |
| INVALID_LIST_PARAMETERS | 400 |
| INVALID_QUEST_CONFIGURATION | 422 |
| INVALID_QUEST_DEFINITION | 422 |
| INVALID_QUEST_STEP | 422 |
| INVALID_FIELD_VALUE | 422 |
| DUPLICATE_QUEST_ENTRY | 422 |
| CIRCULAR_QUEST_REQUIREMENT | 422 |
| UNKNOWN_OR_INACTIVE_FACTION | 422 |

The SQL implementation also contains descriptive validation messages.

Review actual stored procedure errors and translate recognized validation failures to stable API error codes.

For example, the database message:

"Invalid objectives, reset policy or prerequisite"

could be translated into:

```json
{
  "success": false,
  "errorCode": "INVALID_QUEST_SETTINGS",
  "message": "The quest contains invalid objectives, reset settings or requirements."
}
```

The SQL procedures use SQLSTATE 45000 for multiple business validation failures.

Do not treat every SQLSTATE 45000 as the same error.

Unexpected SQL errors must be logged internally and returned as generic server errors.

Machine-readable error codes are important because the Unreal client will use them for localized messages.

## 24. Performance and implementation considerations

- Use the existing database connection management.
- Support multiple stored procedure result sets.
- Consume all result sets before releasing connections.
- Avoid N+1 queries when loading quest lists.
- Use the paging implemented by sp_QuestAdminList.
- Do not cache editable quest configurations in a way that returns stale administration data.
- Reference data may be cached when appropriate.
- Preserve database ordering of objectives and rewards.
- Use asynchronous database operations where supported by the existing architecture.
- Respect existing request cancellation and timeout conventions.
- Do not introduce unnecessary external dependencies.

The expected administration workload is very small.

Prefer a straightforward maintainable implementation.

## 25. Required tests

Implement appropriate automated tests using the repository's existing testing framework.

Use an isolated test database.

Do not run integration tests against production data.

### Authentication tests

- Reject unauthenticated access.
- Reject non-moderator access.
- Accept authorized moderator access.
- Ignore forged moderator identity fields.

### Query tests

- Retrieve a paginated quest list.
- Retrieve an empty page with the correct total.
- Search by quest name.
- Search by quest ID.
- Filter by zone.
- Filter by quest giver.
- Filter by enabled status.
- Load an existing quest.
- Return 404 for an unknown quest.
- Correctly consume six GetQuest result sets.

### Creation and save tests

- Create a new quest using expectedVersion 0.
- Reject creation with an existing quest ID.
- Save an existing quest.
- Publish exactly one new version.
- Reject a stale expectedVersion.
- Reject attempts to change quest ID spelling.
- Reject a missing required collection.
- Reject an invalid objective.
- Reject duplicate reward ordering.
- Reject invalid availability dates.
- Reject circular prerequisites.
- Roll back the complete save when validation fails.

### Round-trip tests

Load an existing quest through GetQuest.

Send the complete quest configuration back through SaveQuest.

Load the new version again.

Verify preservation of:

- Quest text
- Quest settings
- Quest steps
- Quest step IDs
- Objective ordering
- Different quest step zones
- Optional objectives
- Bonus objectives
- Hidden objectives
- Requirements
- Disabled requirements
- Guaranteed rewards
- Selectable rewards
- Disabled rewards
- Faction rewards
- Administrator comments
- Timeline assignment
- Repeat settings
- Availability settings
- Group settings
- Failure settings

Exclude server-controlled publication metadata from direct equality comparison.

This round-trip test is particularly important.

The Unreal administration widget will rely on complete configuration preservation.

### Lifecycle compatibility tests

- Preserve active character progress when editing a quest.
- Preserve previously published versions.
- Preserve a disabled quest when its definition is edited.
- Enable and disable a quest without publishing a version.
- Confirm that validation does not persist configuration changes.

### Concurrency tests

Simulate two moderators loading the same quest version.

The first moderator saves successfully.

The second moderator submits the original expectedVersion.

The second request must receive HTTP 409.

Verify that only one new version was published.

### Existing API compatibility tests

Verify that existing quest REST endpoints continue operating as before.

Do not require existing Unreal clients to migrate immediately.

## 26. API documentation

If the existing REST project supports Swagger or OpenAPI, document all new endpoints.

Include:

- Request DTOs
- Response DTOs
- Query parameters
- Authentication requirements
- Example payloads
- Validation errors
- Version conflict responses
- Available enumeration values
- Nullable properties

The documentation will later be used to implement the Unreal Engine QuestXAdmin C++ interface.

## 27. Recommended implementation order

Implement the work in the following separate changes.

### Change 3A — QuestXAdmin read interface

- Shared QuestX definition DTOs
- QuestXAdmin controller
- Administration service and database access
- Authentication and moderator authorization
- GetQuests
- GetQuest
- GetReferenceData
- Multiple result set mapping
- Read endpoint tests

### Change 3B — QuestXAdmin write interface

- ValidateQuest
- SaveQuest
- SetEnabled
- Complete JSON serialization
- Expected-version handling
- Administration identity handling
- Database error translation
- Save and round-trip tests
- Concurrent modification tests

### Change 3C — QuestXAdmin version history

- GetVersions
- GetVersion
- Historical configuration mapping
- Historical version tests

Review and request approval separately for each change.

## 28. Explicitly excluded from this task

Do not implement:

- Unreal Engine C++ changes
- Unreal Blueprint changes
- Administration widgets
- Player-facing QuestX gameplay endpoints
- Reward distribution
- Character faction reputation processing
- Gameplay objective processing
- Quest deletion
- Draft workflows
- Approval workflows
- Automatic rollback of quest versions
- Database schema redesign
- Migration or removal of existing quest REST endpoints

These will be addressed separately.

## 29. First task

Start with the review for Change 3A only.

Inspect the existing REST project and the supplied SQL files.

Provide:

1. Current REST architecture.
2. Existing quest endpoints.
3. Existing authentication and moderator authorization.
4. Existing database access implementation.
5. Support for stored procedures with multiple result sets.
6. Proposed QuestXAdmin architecture.
7. Proposed DTO structure.
8. Proposed endpoint routes.
9. Exact files to modify or create.
10. Potential compatibility issues.
11. Missing database or reference data functionality.
12. Proposed testing strategy.

Do not modify files until I explicitly approve Change 3A.

