# QuestX admin migration contract

Both routes use the [QuestXAdmin](QuestXAdmin.md) JSON envelope, 1 MiB body
limit, no query parameters, `Cache-Control: no-store`, and signed `quest_admin`
role. Only the Linux handlers are implemented here. The two Windows procedures
are pending. No runtime fallback exists.

## Save flow

On Save for an existing quest, preview the complete draft. With zero active
attempts, Unreal can publish immediately with `FutureAttemptsOnly`. Otherwise
offer the three choices below, respecting the returned flags. Cancel sends no
publication. Creation continues via `SaveQuest` with `expectedVersion:0`.

| Policy | SQL responsibility |
| --- | --- |
| FutureAttemptsOnly | Publish for future starts. Preserve accepted versions, progress and character revisions. |
| UpdateActive | Migrate compatible active attempts. Reject incompatible updates as a whole. Apply the selected target progress rule. |
| ResetActive | Reset all eligible active attempts to the new initial state with fresh activation revisions. |

SQL owns validation, historical version comparisons, token generation and
checking, transaction boundaries, history and idempotent receipts. Include
online and offline characters with active, unexpired attempts. Recheck under
lock at publication. Commit publication and all migrations atomically.
The API binds parameters on a UTC session and consumes one row in one result
set and trailing procedure status. It makes no per-character calls.

## POST /api/QuestXAdmin/PreviewSaveImpact

Use the [SaveQuest body](QuestXAdmin.md#post-apiquestxadminsavequest) unchanged.
Call `sp_QuestAdminPreviewSaveImpact(pQuest,pExpectedVersion,pModerator,pChangeComment)`.
Preview commits no changes. Both routes use these first four bindings in order.

| SQL input | Source |
| --- | --- |
| pQuest JSON | Complete editable `quest` serialized as for SaveQuest, removing publication and audit metadata |
| pExpectedVersion INT UNSIGNED | `expectedVersion` JSON integer |
| pModerator VARCHAR(255) | Authenticated admin operation's server-configured `DARA_QUEST_ADMIN_ACTOR`, default `DaraApi` |
| pChangeComment VARCHAR(2048) | Optional outer `changeComment`, SQL NULL when absent or null |

HTTP 200 includes `success:true` and the following fields in corresponding order.

| SQL columns | JSON fields | Type |
| --- | --- | --- |
| QuestId, ImpactToken | questId, impactToken | string |
| CurrentVersion, ProposedVersion | currentVersion, proposedVersion | integer |
| ActiveCharacterCount, ActiveAttemptCount | activeCharacterCount, activeAttemptCount | integer |
| CompatibleAttemptCount, IncompatibleAttemptCount, AffectedProgressCount | compatibleAttemptCount, incompatibleAttemptCount, affectedProgressCount | integer |
| CanUpdateActive, CanResetActive | canUpdateActive, canResetActive | boolean |
| Versions, Changes, Warnings | versions, changes, warnings | JSON arrays decoded once from text or bytes |

Each `versions` object contains integer `questVersion`, integer
`activeAttemptCount` and boolean `compatible`. Each `changes` object contains
integers `questStepId`, `sourceVersion`, `affectedAttemptCount`, strings
`changeType`, `oldTargetId`, `newTargetId`, and boolean `canPreserveProgress`.
Change types are extensible and target IDs can be empty. SQL flags 0 and 1
become JSON booleans. Warnings are strings. SQL must omit character names,
including from warning text. Unexpected nested fields fail the request.

## POST /api/QuestXAdmin/SaveQuestWithMigration

Resubmit the same draft, comment and positive expected version. Call
`sp_QuestAdminSaveWithMigration(pQuest,pExpectedVersion,pModerator,pChangeComment,pMigrationPolicy,pChangedTargetProgress,pImpactToken,pRequestId)`.
The remaining bindings are as follows.

| SQL input | JSON field and constraint |
| --- | --- |
| pMigrationPolicy VARCHAR(32) | `migrationPolicy` required, exact policy spelling above |
| pChangedTargetProgress VARCHAR(16) | `changedTargetProgress` defaults to `Reset`. Only `UpdateActive` permits `Preserve`. |
| pImpactToken VARCHAR(255) | `impactToken` opaque string of 1–255 characters |
| pRequestId CHAR(36) | `requestId` nonzero lowercase hex UUID with 8-4-4-4-12 hyphenation |

HTTP 200 includes `success:true` and these fields. There is no `changeId`.

| SQL columns | JSON fields | Type |
| --- | --- | --- |
| QuestId, QuestVersion, Created | questId, questVersion, created | string, integer, false |
| ModifiedBy, ModifiedAt | modifiedBy, modifiedAt | string, SaveQuest UTC timestamp with trailing Z |
| RequestId, MigrationPolicy | requestId, migrationPolicy | strings |
| ActiveAttemptCount, UpdatedAttemptCount, ResetAttemptCount | activeAttemptCount, updatedAttemptCount, resetAttemptCount | integers |
| UnchangedAttemptCount, ResetObjectiveCount | unchangedAttemptCount, resetObjectiveCount | integers |

Persist the complete publication request before sending. A timeout, broken
connection or invalid result can follow a commit. Retry only the identical
request including UUID and token. SQL must replay the receipt before checking
current version or impact and reject changed payloads or moderators for that
UUID. The API never retries, previews again or substitutes policies on its own.

## Errors and contract differences

Errors use `success:false`, `errorCode` and `message`. SQL business errors
must signal SQLSTATE `45000` with the exact code as message text. No raw
diagnostic is forwarded. Existing [admin errors](QuestXAdmin.md#errors) apply.

| HTTP | Codes |
| --- | --- |
| 400 | INVALID_REQUEST (including malformed UUID or missing/oversize token), EXPECTED_VERSION_REQUIRED, INVALID_CHANGE_COMMENT, INVALID_QUERY_PARAMETERS |
| 401 / 403 | Existing bearer authentication and role failures. MIGRATION_PERMISSION_DENIED maps to 403. |
| 404 | QUEST_NOT_FOUND |
| 405 / 413 / 415 | Existing method, size and content type checks |
| 409 | QUEST_VERSION_CONFLICT, IMPACT_CHANGED, IMPACT_TOKEN_INVALID, MIGRATION_INCOMPATIBLE, REQUEST_ID_CONFLICT |
| 422 | MIGRATION_POLICY_INVALID, MIGRATION_TOO_LARGE, existing definition validation codes |
| 500 / 503 | INTERNAL_ERROR for malformed results or unknown SQL failures, DATABASE_BUSY or DATABASE_UNAVAILABLE for existing transient cases |

Version conflicts retain `expectedVersion` and the existing best-effort
`currentVersion` and `modifiedBy` lookup. The supplied examples omit the
standard success flag. The API keeps it. SaveQuest uses a shared service actor,
so distinct JWT holders using that label are indistinguishable to SQL.
Body-supplied moderators are ignored. No additional destructive role exists.
Use a separately agreed identity contract if per-person attribution is required.

## Player consistency

Online caches may stay unchanged until login, zone snapshot reload, existing
refresh or revision recovery. No push or polling is added. New loot credit
before refresh is not guaranteed. SQL must advance `CharacterQuestState.Revision`
for changed characters, preserve `NextSequence`, receipts and deduplication
records, and protect new activations with fresh `ActivationRevision` values.
Bootstrap must read the accepted definitions, objectives and progress together.

## Existing event queue recovery

- For an uncertain result, retry the exact submitted command. An existing
  receipt can replay a pre-publication result. Never roll back local state
  or reapply credit from that replay.
- A definitive HTTP 409 `REVISION_CONFLICT` preserves `success:false`,
  `errorCode`, `message`, decimal strings `currentRevision` and `nextSequence`,
  `retryable:true` and `recovery:"Bootstrap"`. It consumes no sequence.
  Use normal Bootstrap recovery and reconcile the queue against its sequence.
- If the rejected event still owns the next sequence, retry with the refreshed
  expected revision. Preserve its ID, sequence, occurrence data and original
  candidates. Never substitute a newer attempt, version, step or activation.
  Evaluate each candidate independently. Stale candidates receive
  `STALE_CANDIDATE`. Valid candidates can still earn credit.
- An all-stale event returns HTTP 200 `NoMatch` with a receipt and advances
  the sequence once. Retire that event and deliver the next one. Keep existing
  gap and identity conflict handling. Never skip an unresolved sequence.

## Verification and Windows handoff

Run the disposable suites locally with MySQL 8 and a non-root account.

```sh
cmake -S . -B build -DQUEST_X_ADMIN_INTEGRATION=ON -DQUEST_X_PLAYER_INTEGRATION=ON
make build
ctest --test-dir build -R QuestX --output-on-failure
```

[Admin HTTP tests](../tests/test_quest_x_admin.py) load
[test-only doubles](../tests/fixtures/quest_x_migration_mock.sql) on a fresh
socket-only server. They cover permissions, draft binding, UTC, response types,
policy selection, stale inputs, concurrent submissions and timeout replay.
[Player HTTP tests](../tests/test_quest_x_player.py) simulate committed player
rows and exercise existing Bootstrap and ApplyEvent procedures. The test drives
queue recovery. Unreal behavior and the Windows migration transaction still
need independent verification.

### Follow-up prompt once the Windows procedures are installed

> Use only the designated independent QuestX integration database and isolated
> test API. Verify the database identity and procedure signatures first. Do
> not load the migration doubles or connect to production. Create disposable
> quest fixtures via SaveQuest. Test preview with zero and twenty active
> attempts across accepted versions, offline characters and excluded expired
> attempts. Compare row snapshots before and after preview. Publish all three
> policies with both valid target progress choices. Compare API counts with
> persisted versions, steps, history, receipts and character revisions. Race
> concurrent saves and gameplay writes. Exercise changed impact, incompatible
> edits, rollback on failure, lost replies and conflicting payloads and actors.
> Verify Bootstrap, stale event recovery, no duplicate rewards and subsequent
> event delivery over HTTP. Report mismatches and clean up only test fixtures.
