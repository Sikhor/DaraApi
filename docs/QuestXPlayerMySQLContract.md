# QuestX Player MySQL contract

Windows owns deployment. This is the interface for the Linux API and the private test doubles.
Each procedure name is prefixed with `sp_QuestXPlayer`. Parameters are IN, in the order shown.
All timestamps are UTC. Procedures must use UTC timestamps and explicitly convert any data stored in another time zone, independent of the connection time zone.

| Symbol | MySQL |
|---|---|
| V, Vn | VARCHAR(255), VARCHAR(n) utf8mb4 |
| UUID | CHAR(36) |
| L, l | BIGINT UNSIGNED, BIGINT |
| U, i | INT UNSIGNED, INT |
| B | BOOLEAN (0 or 1) |
| T | DATETIME(6) |
| J | JSON |
| d | DOUBLE |
| a, g | JSON arrays of strings, unsigned 32-bit integers respectively |
| ? | SQL NULL allowed |

## Procedures

Each line lists the operation, ordered result set IDs, then input parameters. The API supplies ServerId from the verified JWT subject. No session data is required.

```text
Bootstrap MDSAPRFCTGX CharacterName:V ServerId:V128
GetNPCAvailability NV CharacterName:V ServerId:V128 ZoneId:V
GetForQuestGiver MQRF CharacterName:V ServerId:V128 QuestGiver:V ZoneId:V IncludeLocked:B
Start MDSAPRFXT CharacterName:V ServerId:V128 CommandId:UUID Sequence:L ExpectedRevision:L QuestId:V OfferedVersion:U QuestGiver:V ZoneId:V
ApplyEvent MOXCTGI CharacterName:V ServerId:V128 EventId:UUID Sequence:L ExpectedRevision:L OccurredAt:T Action:V32 TargetId:V ReceiverId:V Quantity:U ZoneId:V AreaId:V SourceTransactionId:V Candidates:J
Abandon MXT CharacterName:V ServerId:V128 CommandId:UUID Sequence:L ExpectedRevision:L AttemptId:L QuestId:V QuestVersion:U
Fail MXT CharacterName:V ServerId:V128 CommandId:UUID Sequence:L ExpectedRevision:L AttemptId:L QuestId:V QuestVersion:U Reason:V64 TargetId:V ZoneId:V
ClaimReward MG CharacterName:V ServerId:V128 CommandId:UUID Sequence:L ExpectedRevision:L AttemptId:L GrantId:UUID SelectedRewardId:V
ReconcileTimers MXT CharacterName:V ServerId:V128 CommandId:UUID Sequence:L ExpectedRevision:L
GetCompleted ML CharacterName:V ServerId:V128 PageSize:U AfterCompletedAt:T? AfterQuestId:V? SnapshotRevision:L? SnapshotTime:T? Search:V? QuestType:V? ZoneId:V? RepeatAvailable:B?
GetHistory MH CharacterName:V ServerId:V128 PageSize:U AfterFinishedAt:T? AfterAttemptId:L? SnapshotHistoryId:L? QuestId:V? Result:V16?
```

## Result sets

[Quest banner handoff](QuestXBannerHandoff.md) covers the appended `QuestImageId` column in D and Q. Older procedures can omit this column. The API returns an empty string for an omitted, NULL or empty image ID.

Always emit the indicated row sets including empty sets, with exactly one header row (N for GetNPCAvailability, M otherwise). Additional columns are ignored. Labels are case sensitive. No diagnostic SELECTs.
For an expected rejection return the header with ResultCode and remaining sets empty. Roll back unexpected errors and propagate an exception.

```text
M Metadata
    ResultCode:V64 CharacterName:V ServerTime:T PreviousRevision:L Revision:L
    NextSequence:L CommandId:UUID? Sequence:L? Replayed:B Outcome:V32
    NextExpirationAt:T? SnapshotRevision:L? SnapshotHistoryId:L? SnapshotTime:T?
N NPC availability header
    ResultCode:V64 CharacterName:V ZoneId:V ServerTime:T Revision:L NextRefreshAt:T?
V NPC availability by giver
    QuestGiver:V AvailableCount:U RepeatableCount:U MinQuestLevel:i? MinRepeatableLevel:i?
D Definitions
    QuestId:V QuestVersion:U QuestName:V QuestType:V QuestCategory:V64
    QuestLevel:i QuestDifficulty:V32 QuestPriority:i QuestOrder:i? QuestGiver:V
    QuestZoneId:V TimelineId:V? RestrictedClass:V QuestDescription:V1023 ShortDescription:V512
    SuccessMsg:V CompletionDescription:V2048 FailureMessage:V1024 QuestXP:i ShowInJournal:B
    CanAbandon:B AutoTrack:B RepeatType:V16 RepeatCooldownSeconds:U ResetTimeUTC:TIME
    ResetWeekday:U TimeLimitSeconds:U AllowRetry:B RetryCooldownSeconds:U AvailabilityType:V32
    AvailableFrom:T? AvailableUntil:T? ExpireOnAvailabilityEnd:B RecommendedPlayers:U RequiredGroupSize:U
    CanShare:B CreditPolicy:V32 CreditRadius:d RequireContribution:B FailOnDeath:B
    FailOnGroupLeave:B FailOnZoneLeave:B FailOnTargetDeath:B FailureTargetId:V FailureZoneId:V QuestImageId:V?
S Objective definitions
    QuestId:V QuestVersion:U QuestStepId:i Stage:i ObjectiveGroup:U
    QuestStepName:V QuestStepDescription:V QuestStepSuccessMsg:V Action:V32 TargetId:V
    ReceiverId:V ZoneId:V AreaId:V RequiredAmount:i IsOptional:B
    IsBonus:B IsHidden:B BonusXP:U BonusRewardId:V
A Attempts
    AttemptId:L QuestId:V QuestVersion:U Status:V32 AcceptedAt:T
    UpdatedAt:T ExpiresAt:T? ActiveStage:i?
P Progress
    AttemptId:L QuestStepId:i ObjectiveStatus:V16 RequiredAmount:i CurrentAmount:i
    ActivationRevision:L? CompletedAt:T?
R Rewards
    QuestId:V QuestVersion:U RewardType:V16 RewardId:V RewardOrder:U
F Faction rewards
    QuestId:V QuestVersion:U FactionId:V ReputationChange:l
C Completion facts
    QuestId:V CompletionCount:L LastCompletedAt:T
T Cooldowns
    QuestId:V AttemptId:L Reason:V16 AvailableAt:T?
O Objective changes
    AttemptId:L QuestId:V QuestVersion:U QuestStepId:i PreviousAmount:i
    CurrentAmount:i RequiredAmount:i PreviousStatus:V16 ObjectiveStatus:V16 ActivationRevision:L?
    CompletedAt:T?
X Attempt changes
    AttemptId:L QuestId:V QuestVersion:U Status:V32 ActiveStage:i?
    UpdatedAt:T FinishedAt:T? ExpiresAt:T? FailureReason:V64? RepeatAvailableAt:T?
G Grants
    GrantId:UUID AttemptId:L QuestId:V QuestVersion:U GrantKind:V32
    RewardId:V Amount:l GrantStatus:V32 ChoiceIds:a
I Ignored candidates
    AttemptId:L QuestStepId:i ReasonCode:V64
Q Offers
    QuestId:V QuestVersion:U QuestName:V QuestType:V QuestCategory:V64
    QuestLevel:i ShortDescription:V512 Status:V32 CanStart:B ReasonCode:V64
    RepeatAvailableAt:T? MissingRequirementGroups:g QuestXP:i QuestImageId:V?
L Completed
    QuestId:V QuestName:V QuestVersion:U QuestType:V QuestCategory:V64
    ZoneId:V FirstCompletedAt:T LastCompletedAt:T CompletionCount:L RepeatType:V16
    RepeatAvailable:B RepeatAvailableAt:T? ActiveAttemptId:L?
H History
    AttemptId:L QuestId:V QuestName:V QuestVersion:U QuestType:V
    ZoneId:V Result:V16 AcceptedAt:T FinishedAt:T FailureReason:V64?
```

## Database responsibilities

* GetNPCAvailability is a single read. Echo CharacterName and ZoneId exactly. Return OK or INVALID_REQUEST. Include repeatables in AvailableCount. MinQuestLevel covers only nonrepeatables and MinRepeatableLevel only repeatables. Each minimum is NULL when its group is empty. Do not advance revision or sequence.
* Resolve the exact character identity from CharacterName. The authenticated server already checked ownership. ServerId is for attribution. Do not authorize using a value supplied by the client. No player session, lease or epoch lookup.
* Every command procedure owns its InnoDB transaction. Acquire the per-character state lock before the accepted attempt and objective locks, in ascending ID order. Use the same lock order across commands and participating economy operations. Internal helpers must never start or commit their own transaction.
* Validate a durable receipt before checking the next sequence and expected revision. Uniqueness is scoped to character plus command ID and character plus sequence, across all mutation types and server restarts. Store the immutable command identity and committed response atomically. Reject reuse with different semantic data. On replay return the original result with Replayed=1. M.CommandId echoes EventId for ApplyEvent. Return ResultCode=OK for success.
* A rejection consumes no sequence. A committed NoMatch consumes one sequence. Increment revision once when persistent quest state changes. Serialize all writers, including timer transitions and reward delivery updates. Acquire authoritative UTC time after locking. Never return mutable rows re-read after releasing the command lock.
* Bootstrap processes expiration once and returns a consistent snapshot, including the earliest active deadline or NULL. Only return accepted QuestId and QuestVersion pairs. Include every objective status. S and P must match one to one with positive required amounts. Order by quest, stage and step ID. Pending objectives have NULL activation until activated. X lists newly expired attempts on Bootstrap and Start. T lists cooldowns, with NULL AvailableAt removing a cooldown in a delta.
* Read offers from valid enabled publications with current availability and personalized class, level, prerequisite, faction and cooldown checks. Start repeats the checks under lock and verifies OfferedVersion and giver. Return a fresh attempt ID and the accepted version. Abandon checks the accepted version’s CanAbandon, records history and deletes the attempt and its steps. It returns one Abandoned X row and an empty T set. Fail verifies the accepted failure policy. All terminal transitions record one history row per attempt.
* ApplyEvent verifies character, attempt, version, step ID, activation revision, action, target, receiver, location and quantity against the accepted quest state. Freeze eligible active objectives before changing progress. Expiration takes precedence at database decision time. Cap progress at the required amount. Process all matching quests in one transaction. Group 0 objectives are independent. For a positive group within a stage, complete one winning alternative and skip the others. Resolve ties by ascending step ID. Activate the next stage only after resolving the original set. Optional steps never block progress. Unfinished optional steps become Missed at completion. Emit O for every changed objective including activation and skip transitions. X includes all changed attempts. I identifies ignored candidates and preserves each ReasonCode. M.Outcome is Applied or NoMatch.
* The authenticated dedicated server attests to all [nine gameplay actions](QuestXPlayer.md#applyevent) and handles inventory validation and consumption. Loot and Bring carry the durable server event UUID in SourceTransactionId. QuestXLootCredits deduplicates by source UUID, attempt and step. Bring requires exact equality with EventId and allocates delivered units once across candidates. Show reports confirmed holdings and credits only increases. No inventory calls are required.
* Prevent duplicate grants with one entitlement per attempt, source and kind. Include guaranteed, choice, earned bonus, XP, currency and faction effects from the accepted version. Never grant a second time from a summary field. ClaimReward locks an earned choice and verifies the selected ID. Persist pending delivery with an outbox if external, require idempotent downstream delivery keyed by GrantId, and retain pending grants across reconnects. Delivery status must reflect committed effects.
* G.GrantKind is Guaranteed, Choice, Bonus, XP, Currency or Faction. GrantStatus is AwaitingChoice, PendingDelivery, Granted or DeliveryFailed. ChoiceIds is an array, empty when irrelevant. R returns enabled Guaranteed or Selectable rows ordered by RewardOrder. F returns enabled faction rewards. Keep administrative data out of all sets.
* GetCompleted returns one row per completed QuestId with metadata from its last completion. Use LastCompletedAt DESC then QuestId ASC. GetHistory orders FinishedAt DESC then AttemptId DESC. Return at most PageSize+1 rows, strictly after the cursor tuple. First call uses NULL cursor fields. Echo a stable SnapshotRevision and SnapshotTime for completion pages, reject stale revisions including changes to active attempt state. For history echo a SnapshotHistoryId upper bound on **history insertion order**. Later pages exclude newer insertions. Read operations do not mutate progress.
* Use compact completion aggregates in C. Never load the entire attempt history on Bootstrap. Resolve definitions, progress and rewards in sets, with no CALL loop per quest.

## Acceptance checks for the Windows implementation

Run against disposable data with two independent connections. Verify competing increments and deadlock rollback, duplicate delivery after lost acknowledgment, command ID reuse with altered data, sequence gaps, stale attempts after restart, group ties, simultaneous stage transitions, expiration at the exact deadline, disabled offers, old published versions, and retries of every grant type. Interrupt inventory and reward delivery before and after each commit and verify recovery. Compare UTC results under different session time zones. Linux tests Bootstrap, GetForQuestGiver, GetNPCAvailability, Start, Abandon and ApplyEvent against the supplied Windows procedures. The remaining five SELECT doubles cannot establish these transaction guarantees.

## Phase 3 Windows work

The [six player procedures](QuestXNPCIntegration.md) passed Linux integration. Supply the following procedures with the parameter order and result IDs above. The Linux doubles exercise authentication, argument validation, success DTOs, command replay flags, rejection and recovery fields, and malformed results. They cannot establish durable replay or transaction behavior.

| Missing procedure suffix after sp_QuestXPlayer | Windows implementation and verification |
|---|---|
| Fail | Check accepted failure policy, reason, target and location, then record history and cooldown. |
| ClaimReward | Lock the earned choice, validate the selected ID, persist it once and return the grant state. |
| ReconcileTimers | Serialize deadline transitions and return authoritative changes and next deadline. |
| GetCompleted | Supply revision/time snapshot, filters and stable keyset pagination. |
| GetHistory | Supply insertion high-water mark, filters and stable keyset pagination. |

Reuse QuestXCommandReceipts from ApplyEvent, Start and Abandon for the remaining three commands, preserving uniqueness by character plus ID and by character plus sequence. Include semantic payload comparison, committed reply and replay tests. Provide disposable fixtures for rollback, restart, conflicting reuse and competing writers. Keep the dedicated server's per-character queue durable through handover.

### Decisions before inventory or grant implementation

The supplied SQL contains QuestRewardGrants with a GrantId primary key and unique (AttemptId,SourceId,GrantKind). Bootstrap only selects outstanding grants. The supplied files expose no inventory transaction lookup, consumption protocol, downstream grant receipt or online delivery feed. The Windows inventory and economy implementation was unavailable for inspection.

1. Keep inventory checks and Bring consumption on the dedicated server. Retry the original event without consuming items again.
2. Persist an outbox entry with each deliverable entitlement. The economy service must accept GrantId as its idempotency key and atomically store the receipt with the effect. Return the original receipt on retry, reject changed payloads, and support status lookup after lost acknowledgments. Record Granted and advance character revision only after confirmed delivery. Test crashes on both sides of each commit. Never infer delivery from an HTTP success or credit a summary twice.
3. An online server cannot positively identify a completed asynchronous grant from disappearance on Bootstrap. ReconcileTimers has no G set. Agree on an additive authenticated read such as GetGrantChanges before implementation. Define character-scoped commit order, opaque cursor, bounded pages, revision and G rows including terminal Granted, retention and stale-cursor recovery. Establish a race-free starting watermark through a versioned snapshot or replay from a durable checkpoint with overlap deduplication. Persist the checkpoint only after processing, refresh authoritative inventory on confirmation and resync on revision gaps. A push can wake the reader. No new operation or field is active.
