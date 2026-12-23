# QuestX Player API and Unreal server handoff

Linux tests Bootstrap, GetForQuestGiver, GetNPCAvailability, Start, Abandon and ApplyEvent against Windows procedures on disposable MySQL 8. Five other routes use isolated doubles. The [availability and Abandon verification report](QuestXAvailabilityAbandon.md) includes the separate mock regressions, measured concurrency, captured responses and restart instructions. See the [Dungeon integration report and examples](QuestXNPCIntegration.md). See the [integration results and private HTTPS setup](QuestXPlayerBenchmark.md) and [Windows SQL handoff](QuestXPlayerMySQLContract.md). Keep gameplay writes disabled.

## Deployment and trust boundary

Keep this namespace private to dedicated servers over HTTPS. Forward Authorization through the reverse proxy. DaraApi uses the existing loopback listener and database account. When enabled it creates a dedicated queue with DARA_QUEST_PLAYER_WORKERS (default 8, range 1–64) and DARA_QUEST_PLAYER_QUEUE_LIMIT (default 128, range 1–1024). Budget up to one additional persistent connection per player worker per API process. Work waiting more than three seconds is rejected before SQL execution. Grant EXECUTE only on the procedures being tested. Validate UTC conversion, transactions, grants and recovery on disposable data before enabling the routes.

Configure a separate random secret of at least 32 bytes as `DARA_QUEST_SERVER_JWT_SECRET` on the issuer and DaraApi. It must differ from `DARA_API_JWT_SECRET`. An unset or empty server secret leaves the player routes disabled (404). Rotation invalidates outstanding cursors. Keep both keys out of logs, clients and source control.

Use exactly one `Authorization: Bearer <JWT>` header. Required server JWT claims are:

| Field | Value |
|---|---|
| algorithm | HS256 |
| iss | dara-server-auth |
| aud | dara-api-questx-player or an array containing it |
| sub | Trusted server ID, 1–128 ASCII letters, digits or `._:-` |
| roles | Array of strings including `quest_game_server` |
| tokenType | game_server |
| iat, exp | Integer Unix seconds, exp later than iat |
| nbf | Optional integer Unix seconds |

Use short-lived credentials. Verification permits 30 seconds of skew. The dedicated server validates character ownership and gameplay and prevents overlapping writers during transfer. Any authorized server can act for any character. There is no separate player token, session record, lease or ownership query. Never forward the game-server credential or hidden objectives to player clients.

## Wire contract

POST JSON to the exact paths below without query parameters. Use UTF-8, Content-Type application/json, at most 65,536 body bytes. Reject unknown or duplicate keys. Text fields are at most 255 characters unless stated otherwise. All operations require `characterName`, a nonblank string preserved exactly. The API obtains serverId from the token. All responses are JSON with Cache-Control no-store.

All BIGINT values, including attempt IDs, event sequence numbers, revisions, counts and signed reward amounts, use canonical base-10 JSON strings. Parse directly to uint64 or int64 in Unreal. Do not pass through floating point. INT fields are JSON integers. Flags are booleans. Dates are UTC `YYYY-MM-DDTHH:MM:SS.ffffffZ`. Nullable fields are JSON null. Lists are always arrays. UUIDs are lowercase nonzero 8-4-4-4-12 hex strings. Keep `questType` unchanged, map null to the empty string, and select artwork locally.

Bootstrap definitions, GetForQuestGiver offers and the Start definition each include `questImageId`. The string preserves the exact configured asset name. An empty string means no explicit banner is available. See the [Windows and Unreal banner handoff](QuestXBannerHandoff.md).

Success is HTTP 200 with `success:true`, `serverTime`, and `revision`. Bootstrap and commands add `nextSequence` and nullable `nextExpirationAt`. Commands require `commandId`, positive `sequence` and `expectedRevision` (zero allowed). ApplyEvent uses `eventId` instead of commandId. Command results also return that ID, sequence, previousRevision and replayed.

| POST path | Extra inputs | Extra result fields |
|---|---|---|
| /api/QuestXPlayer/Bootstrap | None | characterName, definitions, attempts, completionFacts, cooldowns, pendingRewards, expiredAttempts |
| /api/QuestXPlayer/GetNPCAvailability | zoneId | zoneId, nextRefreshAt, questGivers |
| /api/QuestXPlayer/GetForQuestGiver | questGiver, zoneId, includeLocked (boolean) | questGiver, zoneId, quests |
| /api/QuestXPlayer/Start | Command, questId, offeredVersion, questGiver, zoneId | definition, attempt, expiredAttempts, cooldowns |
| /api/QuestXPlayer/ApplyEvent | Command with eventId, occurredAt, action, targetId, receiverId, quantity, zoneId, areaId, sourceTransactionId, candidates | outcome, objectiveChanges, attemptChanges, completionChanges, cooldowns, rewardChanges, ignoredCandidates |
| /api/QuestXPlayer/Abandon | Command, attemptId, questId, questVersion | attemptChanges, cooldowns |
| /api/QuestXPlayer/Fail | Command, attemptId, questId, questVersion, reason, targetId, zoneId | attemptChanges, cooldowns |
| /api/QuestXPlayer/ClaimReward | Command, attemptId, grantId, selectedRewardId | rewardChanges |
| /api/QuestXPlayer/ReconcileTimers | Command | attemptChanges, cooldowns |
| /api/QuestXPlayer/GetCompleted | Optional pageSize, cursor, search, questType, zoneId, repeatAvailable (boolean) | items, nextCursor, hasMore |
| /api/QuestXPlayer/GetHistory | Optional pageSize, cursor, questId, result | items, nextCursor, hasMore |

For Fail use CharacterDeath, NPCDeath, LeftArea, GroupLeave, ObjectiveFailed or ScriptedFailure. Target may be empty except for NPCDeath. Versions and step IDs are positive integers.

Fail accepts CharacterDeath, NPCDeath, LeftArea, GroupLeave, ObjectiveFailed or ScriptedFailure. Supply targetId for NPCDeath and an empty string when inapplicable. The accepted quest policy remains authoritative.

### NPC availability

POST `/api/QuestXPlayer/GetNPCAvailability` with the game-server bearer and only these two nonblank strings.

```json
{"characterName":"ExampleCharacter","zoneId":"Dungeon"}
```

The read uses the verified subject for ServerId and calls `sp_QuestXPlayerGetNPCAvailability` once for the whole zone. It consumes no sequence, takes no command ID and reports the existing revision. HTTP 200 returns the following shape.

```json
{
  "success": true,
  "serverTime": "2026-12-19T14:30:00.000000Z",
  "revision": "1042",
  "zoneId": "Dungeon",
  "nextRefreshAt": null,
  "questGivers": [
    {"questGiver":"Dungina","availableCount":3,"repeatableCount":1,"minQuestLevel":5,"minRepeatableLevel":10},
    {"questGiver":"Dungona","availableCount":1,"repeatableCount":1,"minQuestLevel":null,"minRepeatableLevel":1}
  ]
}
```

The API preserves names and row order. An empty zone returns `questGivers: []`. Counts and levels are JSON integers. availableCount includes repeatableCount. minQuestLevel covers nonrepeatables and minRepeatableLevel covers repeatables. Each minimum is null when that group is empty. nextRefreshAt is a UTC timestamp with six fractional digits or null.

The [standard errors](#errors) apply. Both input and procedure INVALID_REQUEST return HTTP 400 with success, errorCode and message. Authentication failure returns 401. An unavailable procedure, malformed result or database failure returns 503 DATABASE_UNAVAILABLE. Never send a sequence on retry.

Before enabling this path, install the Windows routine in development, grant the API account EXECUTE on it, build and start the updated development API, and add this exact POST path to the private HTTPS allowlist. Preserve Authorization and the existing proxy prefix. Check an empty zone and a populated zone against known characters before enabling Unreal calls. Roll back by removing this path from the allowlist and restoring the previous API build and grants.

### Abandon

POST `/api/QuestXPlayer/Abandon` with characterName, commandId, sequence, expectedRevision, attemptId, questId and questVersion. Use the accepted attempt and version from Bootstrap or Start. SQL checks the character and exact active, unexpired attempt under lock and reads CanAbandon from its accepted version.

HTTP 200 includes the command envelope, one Abandoned entry in attemptChanges and an empty cooldowns array. Remove the attempt and its objectives. The server records history, advances revision and sequence once, and returns the next remaining expiration. Abandonment imposes no retry or repeat delay. Refresh offers before starting again.

A missing or foreign attempt returns 404 ATTEMPT_NOT_FOUND. A mismatched quest or version, inactive attempt or expired attempt returns 409 ATTEMPT_STALE. A prohibited abandonment returns 422 QUEST_CANNOT_ABANDON. Rejections preserve revision and sequence. Retry an uncertain result with the identical command. A matching receipt replays the original response even after reacceptance.

### Login

```json
{"characterName":"ExampleCharacter"}
```

Example empty snapshot:

```json
{
  "success": true,
  "characterName": "ExampleCharacter",
  "serverTime": "2026-12-19T14:30:00.000000Z",
  "revision": "0",
  "nextSequence": "1",
  "nextExpirationAt": null,
  "definitions": [],
  "attempts": [],
  "completionFacts": [],
  "cooldowns": [],
  "pendingRewards": [],
  "expiredAttempts": []
}
```

Use one Bootstrap per login. Join attempts to definitions by questId and accepted questVersion. Join each progress row to an objective by questStepId within its attempt. Keep every step, including Completed, Pending, Skipped and Missed. Index only Active objectives by action, target and receiver. Filter visibility and hidden objectives before replication. Schedule one reconciliation at the earliest deadline using the difference between serverTime and nextExpirationAt. Recompute the timer after commands. A local countdown is for display only.

### ApplyEvent

The authenticated dedicated server validates inventory and consumes Bring items before reporting delivery. DaraApi passes the event to MySQL for quest matching and progress updates. Send every field, using empty strings for unused identifiers.

| Action | targetId | receiverId | quantity |
|---|---|---|---|
| Loot, Kill | Item or enemy | Empty | Count |
| Discover | Discovery target | Empty | 1 |
| Interact | Interaction target | NPC if configured | 1 |
| Dance, Interview | Empty | NPC | 1 |
| Return | Empty or configured target | NPC | 1 |
| Bring | Item | NPC | Units delivered |
| Show | Item | NPC | Currently confirmed units held |

For Loot and Bring, set `sourceTransactionId` to the durable server-generated event UUID. Keep the payload unchanged on retry. An identical retry returns the saved response with `replayed=true`. An empty source returns HTTP 400. A malformed Loot UUID or a Bring source that differs from `eventId` returns HTTP 422 `INVALID_SOURCE_TRANSACTION`. Loot also detects a previously credited pickup UUID on a new command for the same objective.

Bring allocates each delivered unit once across matching objectives. Show advances progress only when the confirmed holding exceeds previous credit, capped at the requirement. For example, showing 3, then 2, then 4 units leaves 4 credited toward a requirement of 5.

HTTP 200 can include ignored candidates alongside applied changes or with `outcome=NoMatch`. Each entry in `ignoredCandidates` contains `attemptId`, `questStepId` and `reasonCode`. Reasons are `EXPIRED`, `STALE_CANDIDATE`, `TARGET_MISMATCH` (including action or receiver), `LOCATION_MISMATCH`, `DUPLICATE_SOURCE` (Loot), `ALTERNATIVE_SKIPPED`, `DELIVERY_ALLOCATED` (Bring) and `ALREADY_CREDITED` (Show).

```json
{
  "characterName":"ExampleCharacter",
  "eventId":"87a32410-e6e3-4948-af84-97182b324c58",
  "sequence":"301",
  "expectedRevision":"1042",
  "occurredAt":"2026-12-19T14:32:00.000000Z",
  "action":"Kill",
  "targetId":"Spider",
  "receiverId":"",
  "quantity":1,
  "zoneId":"Station",
  "areaId":"",
  "sourceTransactionId":"",
  "candidates":[
    {"attemptId":"87001","questId":"Armor001","questVersion":3,"questStepId":2,"activationRevision":"1035"}
  ]
}
```

Send one request per relevant character event, containing 1–256 unique (attemptId, questStepId) references. Skip irrelevant events. Keep published content within the candidate and body limits. Never split one event into multiple increments. Quantity is 1–2147483647 for Kill, Loot, Bring and Show, exactly 1 for Interview, Return, Interact, Discover and Dance.

```json
{
  "success":true,
  "eventId":"87a32410-e6e3-4948-af84-97182b324c58",
  "sequence":"301",
  "previousRevision":"1042",
  "revision":"1043",
  "nextSequence":"302",
  "serverTime":"2026-12-19T14:32:00.100000Z",
  "nextExpirationAt":null,
  "replayed":false,
  "outcome":"Applied",
  "objectiveChanges":[
    {"attemptId":"87001","questId":"Armor001","questVersion":3,"questStepId":2,
     "previousAmount":1,"currentAmount":2,"requiredAmount":3,"previousStatus":"Active",
     "status":"Active","activationRevision":"1035","completedAt":null}
  ],
  "attemptChanges":[],
  "completionChanges":[],
  "cooldowns":[],
  "rewardChanges":[],
  "ignoredCandidates":[]
}
```

Persist gameplay facts before acknowledging recoverable credit. Maintain one ordered per-character queue across all commands. Preserve candidate eligibility at occurrence, including attempt and activation boundaries. When resolving a queued event after a preceding command, never apply it to a quest accepted after that event. Persist the exact submitted command until its outcome is known. After a timeout, retry with the same ID and sequence. A replay already reflected in the local revision must not roll the journal back. If previousRevision does not match local state, recover via Bootstrap and reconcile outstanding commands before continuing. Apply authoritative amounts by replacement. Remove ended attempts, update the active index, display pending grants and never award currency or items locally.

### DTO mapping

The [result-set dictionary](QuestXPlayerMySQLContract.md#result-sets) gives all field types and nullability. Lowercase the first letter of each column name, retaining the rest (QuestXP becomes questXP). The following mappings define nested structures.

* D becomes definition. Move ShowInJournal through AutoTrack to journal, RepeatType through ResetWeekday to repeat, TimeLimitSeconds through RetryCooldownSeconds to timing, AvailabilityType through ExpireOnAvailabilityEnd to availability, RecommendedPlayers through RequireContribution to group, and FailOnDeath through FailureZoneId to failure.
* D and Q include rewards with questXP, guaranteed and selectable arrays of {rewardId,order} from R, and factionRewards containing {factionId,reputationChange} from F. Match by questId and questVersion. Q supplies the remaining offer fields.
* D.objectives contains S without questId and questVersion. Rename QuestStepName, QuestStepDescription and QuestStepSuccessMsg to name, description and successMsg. A.objectives contains P without attemptId.
* P and O expose ObjectiveStatus as status. O becomes objectiveChanges. X becomes attemptChanges or expiredAttempts. C becomes completionFacts or completionChanges. T becomes cooldowns, where null availableAt clears an entry.
* G becomes pendingRewards or rewardChanges, renaming GrantKind and GrantStatus to kind and status. I becomes ignoredCandidates. L and H become items.
* Request pages lazily. Use pageSize 1–100 (default 50). Omit unused filters or send null. History result is Completed, Abandoned, Failed or Expired. Treat nextCursor as opaque. Pass it unchanged with the same route, character and filters while hasMore is true. Restart on CURSOR_STALE or INVALID_CURSOR.

## Errors

Errors include success=false, errorCode and message. Except for GetNPCAvailability, expected database rejections also include currentRevision, nextSequence, retryable and recovery. No database exception text is returned.

| HTTP | Codes |
|---|---|
| 400 | INVALID_REQUEST, INVALID_ACTION, INVALID_QUANTITY, INVALID_CURSOR, INVALID_QUERY_PARAMETERS |
| 401 | UNAUTHORIZED (missing, invalid or unauthorized game-server credential) |
| 404 | NOT_FOUND (disabled or unknown operation), QUEST_NOT_FOUND, ATTEMPT_NOT_FOUND, REWARD_NOT_FOUND |
| 405 | METHOD_NOT_ALLOWED |
| 409 | REVISION_CONFLICT, SEQUENCE_GAP, SEQUENCE_CONFLICT, IDEMPOTENCY_CONFLICT, ATTEMPT_STALE, OFFER_VERSION_CHANGED, QUEST_ALREADY_ACTIVE, QUEST_ALREADY_COMPLETED, QUEST_COOLDOWN_ACTIVE, REWARD_ALREADY_SELECTED, CURSOR_STALE |
| 413 | PAYLOAD_TOO_LARGE |
| 415 | UNSUPPORTED_MEDIA_TYPE |
| 422 | QUEST_DISABLED, QUEST_REQUIREMENTS_MISSING, QUEST_CANNOT_ABANDON, QUEST_NOT_AVAILABLE, QUEST_OUTSIDE_AVAILABILITY, QUEST_RETRY_NOT_ALLOWED, INVALID_FAILURE_REASON, INVENTORY_INSUFFICIENT, INVALID_REWARD_SELECTION, INVALID_SOURCE_TRANSACTION, INVALID_ACTION, INVALID_TARGET, INVALID_RECEIVER, INVALID_QUANTITY |
| 503 | DATABASE_BUSY, DATABASE_UNAVAILABLE, RESULT_UNKNOWN |

Recovery is Bootstrap for revision or attempt conflicts, DeliverPredecessor for gaps, RestartPage for stale cursors and None otherwise. Stop automatic delivery on identity conflicts. A 503 or lost reply never proves rollback. Retry with bounded backoff and the same command identity.

See the [isolated benchmark](QuestXPlayerBenchmark.md) for reproduction steps, results and limits.
