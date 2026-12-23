"""Loopback HTTP tests with six Windows procedures and five disposable MySQL doubles. No game configuration."""
import argparse
import http.client
import json
import math
import os
import secrets
import socket
import subprocess
import tempfile
import threading
import re
import time
import uuid
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager

import quest_x_npc_integration as npc
from test_quest_x_admin import ROOT, SECRET, bearer, private_mysql, process

KEY = secrets.token_hex(32)
PREFIX = '/api/QuestXPlayer/'
ID = '87a32410-e6e3-4948-af84-97182b324c58'
BIG = '18446744073709551614'
NOW = "'2026-12-19 14:30:00.123456'"


def token(**claims):
    config = dict(iss='dara-server-auth', aud='dara-api-questx-player', sub='world-1',
                  tokenType='game_server', roles=['quest_game_server'])
    config.update(claims)
    return bearer(key=KEY, **config)


def mysql_type(t):
    t = t.rstrip('?')
    if t.startswith('V'):
        return 'VARCHAR(' + (t[1:] or '255') + ')'
    return dict(UUID='CHAR(36)', L='BIGINT UNSIGNED', U='INT UNSIGNED', T='DATETIME(6)',
                B='BOOLEAN', J='JSON')[t]


def mock_sql(schema, operations):
    # Build SELECT-only procedure stubs from the handoff contract, never from application code.
    sections = (ROOT / 'docs/QuestXPlayerMySQLContract.md').read_text().split('```text\n')
    columns = {}
    for line in sections[2].split('```')[0].splitlines():
        if line.startswith(' '):
            fields.extend(f.split(':') for f in line.split())
        else:
            fields = columns[line[0]] = []
    yield 'CREATE TABLE nums (n INT PRIMARY KEY); INSERT INTO nums VALUES ' + ','.join(
        f'({i})' for i in range(1, 16)) + ';'
    yield 'DELIMITER //'
    for line in sections[1].split('```')[0].splitlines():
        name, sets, *args = line.split()
        if name not in operations:
            continue
        params = dict(a.split(':') for a in args)
        declarations = ','.join(f'p{k} {mysql_type(t)}' for k, t in params.items())
        yield f'CREATE PROCEDURE sp_QuestXPlayer{name}({declarations}) BEGIN'
        yield "IF pServerId <> 'world-1' THEN SIGNAL SQLSTATE '45000'; END IF;"
        # Check positional arguments independently of the result projection.
        checks = {
            'Abandon': f"pAttemptId={BIG} AND pQuestId='Q1' AND pQuestVersion=3",
            'GetNPCAvailability': "pCharacterName <> 'DatabaseFailure'",
            'Fail': f"pAttemptId={BIG} AND pQuestId='Q1' AND pQuestVersion=3 AND pZoneId='Station' "
                    "AND ((pReason='NPCDeath' AND pTargetId='Commander') OR (pReason='CharacterDeath' AND pTargetId=''))",
            'ClaimReward': f"pAttemptId={BIG} AND pGrantId='{ID}' AND pSelectedRewardId='Blue'",
            'GetCompleted': f"pAfterQuestId IS NULL OR (pAfterQuestId='Q1' AND pAfterCompletedAt={NOW} "
                            f"AND pSnapshotTime={NOW} AND pSnapshotRevision=42)",
            'GetHistory': f"pAfterAttemptId IS NULL OR (pAfterAttemptId={BIG} AND pAfterFinishedAt={NOW} "
                          "AND pSnapshotHistoryId=73)",
        }
        if name in checks:
            yield f"IF NOT COALESCE(({checks[name]}),FALSE) THEN SIGNAL SQLSTATE '45000'; END IF;"
        if 'Sequence' in params:
            yield "IF pSequence<>301 OR pExpectedRevision<>1042 THEN SIGNAL SQLSTATE '45000'; END IF;"
        for key in sets:
            values = dict(ResultCode="CASE WHEN pCharacterName LIKE 'Reject:%' THEN SUBSTRING(pCharacterName,8) ELSE 'OK' END",
                          CharacterName='pCharacterName', CommandId='pCommandId' if 'CommandId' in params else 'NULL',
                          Sequence='pSequence' if 'Sequence' in params else 'NULL',
                          QuestId="CONCAT('Q',q.n)", QuestVersion='3', QuestStepId='s.n',
                          AttemptId=f'({BIG}-q.n+1)', QuestName="'Recover armor'",
                          QuestType="IF(q.n=1,' Armor Mission ','Weapon Mission')",
                          QuestImageId="CASE pCharacterName WHEN 'Empty' THEN '' WHEN 'NullImage' THEN NULL "
                                       "WHEN 'Exact' THEN ' MiXeD_雪 ' ELSE 'T_QuestX_MS_Litter' END",
                          QuestCategory="'Story'", RequiredAmount='3', CurrentAmount='2',
                          ObjectiveStatus="IF(s.n=1,'Completed','Active')",
                          Status="'Active'", IsHidden='1', RewardType="'Guaranteed'",
                          ResetTimeUTC="'04:00:00'", GrantId=f"'{ID}'", GrantKind="'Faction'",
                          GrantStatus="IF(pCharacterName='BadGrant','Unknown','PendingDelivery')", Amount='-9007199254740993',
                          ReputationChange='-9223372036854775808', Revision=BIG,
                          Replayed="pCharacterName='Replay'", Outcome="'Applied'",
                          SnapshotRevision='42', SnapshotHistoryId='73', SnapshotTime=NOW,
                          Action="'Kill'", TargetId="'Spider'", QuestXP='1000',
                          Result="'Completed'", ReasonCode="'OK'", ActivationRevision='3')
            if key == 'N':
                values.update(CharacterName="IF(pCharacterName='WrongCharacter','Other',pCharacterName)",
                              ZoneId="IF(pCharacterName='WrongZone','Other',pZoneId)",
                              ServerTime="CAST('2026-12-31 23:59:59.999999' AS DATETIME(6))",
                              NextRefreshAt="IF(pZoneId='Empty',NULL,CAST('2027-01-01' AS DATETIME(6)))")
            if key == 'V':
                values.update(QuestGiver="ELT(q.n,'Dungina','Dungona',' O''Brien, Jr.! ')",
                              AvailableCount='CASE q.n WHEN 1 THEN 3 WHEN 2 THEN 1 ELSE 2 END', RepeatableCount='q.n<3',
                              MinQuestLevel='CASE q.n WHEN 1 THEN 5 WHEN 3 THEN 7 END',
                              MinRepeatableLevel='CASE q.n WHEN 1 THEN 10 WHEN 2 THEN 1 END')
            if key == 'P':
                values['CurrentAmount'] = 'IF(s.n=1,3,2)'
            if key == 'X':
                values['Status'] = dict(Fail="'Failed'",Abandon="'Abandoned'").get(name,"'Expired'")
            defaults = dict(T=NOW, a="JSON_ARRAY('Blue','Red')", g='JSON_ARRAY(2)', B='0')
            def expr(k, t):
                default = 'NULL' if t.endswith('?') else defaults.get(t, "''" if t.startswith('V') else '1')
                return f"{values.get(k,default)} AS `{k}`"
            select = ','.join(expr(k,t) for k,t in columns[key])
            nq = '1'
            if key == 'V':
                nq = "IF(pZoneId='Empty',0,3)"
            if key in 'HL':
                nq = 'IF(pAfterAttemptId IS NULL,2,1)' if key=='H' else 'IF(pAfterQuestId IS NULL,2,1)'
            ns = '2' if key in 'SP' else '1'
            where = '' if key in 'MN' else " AND pCharacterName NOT LIKE 'Reject:%'"
            yield (f'SELECT {select} FROM nums q CROSS JOIN nums s '
                   f'WHERE q.n<={nq} AND s.n<={ns}{where} ORDER BY q.n,s.n;')
        yield 'END //'
        yield f"GRANT EXECUTE ON PROCEDURE {schema}.sp_QuestXPlayer{name} TO 'qx_player'@'localhost' //"
    yield 'DELIMITER ;'


def request(port, route, payload, auth, expected=200, method='POST', media='application/json'):
    conn = http.client.HTTPConnection('127.0.0.1', port, timeout=15)
    try:
        headers = {'Content-Type': media}
        if auth:
            headers['Authorization'] = auth
        conn.request(method, PREFIX+route, json.dumps(payload) if isinstance(payload,dict) else payload, headers)
        res = conn.getresponse()
        raw = res.read()
        assert not res.getheader('Location')
        assert res.status in (expected if isinstance(expected,tuple) else (expected,)), (route,res.status,raw[:200])
        assert res.getheader('Cache-Control') == 'no-store'
        return raw
    finally:
        conn.close()


def keys(row, names):
    assert set(row)==set(names.split()), set(row)^set(names.split())


def check_snapshot(send):
    base = dict(characterName='Bench000')
    d = send('Bootstrap',base)
    keys(d, 'success characterName serverTime revision nextSequence nextExpirationAt definitions '
            'attempts completionFacts cooldowns pendingRewards expiredAttempts')
    assert re.fullmatch(r'\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{6}Z',d['serverTime'])
    assert d['revision']=='9007199254740994' and d['nextSequence']=='9007199254740993'
    definition, = d['definitions']
    keys(definition,'questId questVersion questName questType questImageId questCategory questLevel shortDescription '
         'questDifficulty questPriority questOrder questGiver questZoneId timelineId restrictedClass '
         'questDescription successMsg completionDescription failureMessage journal repeat timing '
         'availability group failure objectives rewards')
    assert definition['questImageId'] == ''
    assert (definition['questId'],definition['questVersion'],definition['questName'])==('Journal',1,'Accepted')
    keys(definition['journal'],'showInJournal canAbandon autoTrack')
    keys(definition['repeat'],'repeatType repeatCooldownSeconds resetTimeUTC resetWeekday')
    keys(definition['timing'],'timeLimitSeconds allowRetry retryCooldownSeconds')
    keys(definition['availability'],'availabilityType availableFrom availableUntil expireOnAvailabilityEnd')
    keys(definition['group'],'recommendedPlayers requiredGroupSize canShare creditPolicy creditRadius requireContribution')
    keys(definition['failure'],'failOnDeath failOnGroupLeave failOnZoneLeave failOnTargetDeath failureTargetId failureZoneId')
    assert definition['repeat']['resetTimeUTC']=='04:00:00'
    steps = definition['objectives']
    for step in steps:
        keys(step,'questStepId stage objectiveGroup name description successMsg action targetId receiverId '
             'zoneId areaId requiredAmount isOptional isBonus isHidden bonusXP bonusRewardId')
    assert steps[0]['targetId']=='Spider' and steps[0]['requiredAmount']==2
    assert next(s for s in steps if s['questStepId']==2)['isHidden'] is True
    rewards = definition['rewards']
    keys(rewards,'questXP guaranteed selectable factionRewards')
    assert rewards['guaranteed']==[dict(rewardId='Ore',order=1)]
    assert rewards['selectable']==[dict(rewardId='Blue',order=2)]
    assert rewards['factionRewards']==[dict(factionId='SolarEmpire',reputationChange='-9007199254740993')]
    attempt, = d['attempts']
    keys(attempt,'questId questVersion attemptId status acceptedAt updatedAt expiresAt activeStage objectives')
    assert attempt['acceptedAt']=='2025-01-02T03:04:05.123456Z'
    assert attempt['expiresAt']==d['nextExpirationAt']=='2037-01-01T00:00:00.654321Z'
    assert attempt['attemptId']=='9007199254740993' and attempt['questVersion']==1
    progress = attempt['objectives']
    assert [s['questStepId'] for s in progress]==[s['questStepId'] for s in steps]
    for step in progress:
        keys(step,'questStepId status requiredAmount currentAmount activationRevision completedAt')
    by_id = sorted(progress,key=lambda s:s['questStepId'])
    assert [s['status'] for s in by_id]==['Completed','Active','Pending','Skipped','Missed']
    assert by_id[1]['activationRevision']==attempt['attemptId'] and by_id[2]['activationRevision'] is None
    fact, = d['completionFacts']
    keys(fact,'questId completionCount lastCompletedAt')
    assert fact['completionCount']=='1' and fact['questId']=='Done'
    timer, = d['cooldowns']
    keys(timer,'questId attemptId reason availableAt')
    expired, = d['expiredAttempts']
    keys(expired,'attemptId questId questVersion status activeStage updatedAt finishedAt expiresAt failureReason repeatAvailableAt')
    assert expired['attemptId']==timer['attemptId']=='9007199254740994'
    assert expired['finishedAt']==expired['expiresAt'] and expired['failureReason']=='TimeExpired'
    assert expired['status']==timer['reason']=='Expired' and expired['repeatAvailableAt']==timer['availableAt']
    grants = d['pendingRewards']
    assert sorted(g['status'] for g in grants)==['AwaitingChoice','DeliveryFailed','PendingDelivery']
    for grant in grants:
        keys(grant,'grantId attemptId questId questVersion kind rewardId amount status choiceIds')
        assert grant['amount']=='9007199254740993' and grant['attemptId']=='9007199254740995'
        assert grant['choiceIds']==(['A','B'] if grant['kind']=='Choice' else [])
    repeat = send('Bootstrap',base)
    assert repeat==dict(d,serverTime=repeat['serverTime'],expiredAttempts=[])


def check_events(send, port):
    pilot = dict(characterName='Pilot')
    snapshot = send('Bootstrap',pilot)
    revision = int(snapshot['revision'])
    assert snapshot['nextSequence']=='1' and revision==9007199254740993
    trial = '9007199254741993'
    side = '9007199254741994'

    def candidate(step, activation=revision, other=False):
        return dict(attemptId=side if other else trial,questStepId=step,
                    questId='Side' if other else 'Trial',questVersion=1,activationRevision=str(activation))

    def event(sequence, previous, action, target, candidates, quantity=1, receiver=""):
        uid = str(uuid.uuid4())
        return dict(pilot,eventId=uid,sequence=str(sequence),expectedRevision=str(previous),
                    action=action,quantity=quantity,targetId=target,receiverId=receiver,zoneId='Station',areaId='Mine',
                    occurredAt=snapshot['serverTime'],sourceTransactionId=uid if action in ('Loot','Bring') else '',
                    candidates=candidates)

    def rejected(payload,code,seq,rev,status=409,recovery='None'):
        error = send('ApplyEvent',payload,status)
        keys(error,'success errorCode message currentRevision nextSequence retryable recovery')
        assert error['errorCode']==code and error['recovery']==recovery, error
        assert error['currentRevision']==str(rev) and error['nextSequence']==str(seq), error

    arrays = ('objectiveChanges','attemptChanges','completionChanges','cooldowns','rewardChanges','ignoredCandidates')

    def apply(payload):
        result = send('ApplyEvent',payload)
        keys(result,'success serverTime revision previousRevision sequence nextSequence nextExpirationAt '
             'eventId replayed outcome '+' '.join(arrays))
        assert result['eventId']==payload['eventId'] and result['sequence']==payload['sequence']
        assert result['previousRevision']==payload['expectedRevision']
        assert result['nextSequence']==str(int(payload['sequence'])+1)
        assert all(isinstance(result[name],list) for name in arrays)
        assert re.fullmatch(r'\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{6}Z',result['serverTime'])
        return result

    loot = event(1,revision,'Loot','Ore',[candidate(1),candidate(1,other=True)])
    send('ApplyEvent',loot,401,auth=None)
    rejected(dict(loot,sequence='2'),'SEQUENCE_GAP',1,revision,recovery='DeliverPredecessor')
    rejected(dict(loot,expectedRevision='0'),'REVISION_CONFLICT',1,revision,recovery='Bootstrap')
    rejected(dict(loot,sourceTransactionId='not-a-uuid'),'INVALID_SOURCE_TRANSACTION',1,revision,422)
    rejected(dict(loot,action='Dance',receiverId='Guide'),'INVALID_TARGET',1,revision,422)
    rejected(dict(loot,receiverId='Guide'),'INVALID_RECEIVER',1,revision,422)
    rejected(dict(loot,action='Bring',receiverId='Guide',sourceTransactionId=str(uuid.uuid4())),
             'INVALID_SOURCE_TRANSACTION',1,revision,422)

    # Concurrent identical submissions must yield one durable effect across both attempts.
    with ThreadPoolExecutor(max_workers=4) as pool:
        replies = list(pool.map(apply,[loot]*4))
    first, = [r for r in replies if not r['replayed']]
    assert all(r==dict(first,replayed=r['replayed']) for r in replies)
    assert first['outcome']=='Applied' and first['revision']==str(revision+1)
    assert [(o['attemptId'],o['previousAmount'],o['currentAmount']) for o in first['objectiveChanges']]==[
        (trial,0,1),(side,0,1)]
    assert [a['attemptId'] for a in first['attemptChanges']]==[trial,side]
    assert all(first[k]==[] for k in arrays[2:])
    rejected(dict(loot,quantity=2),'IDEMPOTENCY_CONFLICT',2,revision+1)
    rejected(dict(loot,eventId=str(uuid.uuid4())),'SEQUENCE_CONFLICT',2,revision+1)
    rejected(dict(loot,eventId=str(uuid.uuid4()),sequence='2'),'REVISION_CONFLICT',2,revision+1,recovery='Bootstrap')

    # A new command reporting the same source cannot credit either objective twice.
    duplicate = dict(loot,eventId=str(uuid.uuid4()),sequence='2',expectedRevision=str(revision+1))
    ignored = apply(duplicate)
    assert ignored['outcome']=='NoMatch' and ignored['revision']==first['revision']
    assert all(ignored[k]==[] for k in arrays[:-1])
    assert ignored['ignoredCandidates']==[dict(attemptId=aid,questStepId=1,reasonCode='DUPLICATE_SOURCE')
                                          for aid in (trial,side)]
    assert apply(duplicate)==dict(ignored,replayed=True)

    finish_loot = event(3,revision+1,'Loot','Ore',[candidate(1)],quantity=9)
    advanced = apply(finish_loot)
    assert [(o['questStepId'],o['status'],o['currentAmount']) for o in advanced['objectiveChanges']]==[
        (1,'Completed',3),(2,'Active',0),(3,'Active',0)]
    assert advanced['revision']==str(revision+2)
    kill = event(4,revision+2,'Kill','Spider',[candidate(i,revision+2) for i in (3,2,4)])
    killed = apply(kill)
    assert [(o['questStepId'],o['previousStatus'],o['status']) for o in killed['objectiveChanges']]==[
        (2,'Active','Completed'),(3,'Active','Skipped'),(4,'Pending','Active')]
    assert killed['ignoredCandidates']==[dict(attemptId=trial,questStepId=i,reasonCode=reason)
                                         for i,reason in [(3,'ALTERNATIVE_SKIPPED'),(4,'STALE_CANDIDATE')]]
    discover = event(5,revision+3,'Discover','Gate',[candidate(4,revision+3)])
    discovered = apply(discover)
    assert discovered['attemptChanges'][0]['activeStage']==4
    assert discovered['objectiveChanges'][1]['activationRevision']==str(revision+4)

    # One response with every result set populated, including a stale candidate.
    interact = event(6,revision+4,'Interact','Switch',[candidate(5,revision+4),candidate(2,revision+2)])
    done = apply(interact)
    assert done['revision']==str(revision+5) and done['outcome']=='Applied' and not done['replayed']
    assert done['nextExpirationAt'] is None
    assert [(o['questStepId'],o['status']) for o in done['objectiveChanges']]==[(5,'Completed'),(6,'Missed')]
    for o in done['objectiveChanges']:
        keys(o,'attemptId questId questVersion questStepId previousAmount currentAmount requiredAmount '
             'previousStatus status activationRevision completedAt')
    assert done['objectiveChanges'][0]['completedAt']==done['serverTime']
    attempt, = done['attemptChanges']
    keys(attempt,'attemptId questId questVersion status activeStage updatedAt finishedAt expiresAt failureReason repeatAvailableAt')
    assert attempt['status']=='Completed' and attempt['finishedAt']==done['serverTime']
    assert attempt['activeStage'] is None and attempt['repeatAvailableAt']
    assert done['completionChanges']==[dict(questId='Trial',completionCount='1',lastCompletedAt=done['serverTime'])]
    assert done['cooldowns']==[dict(questId='Trial',attemptId=trial,reason='Completed',availableAt=attempt['repeatAvailableAt'])]
    assert done['ignoredCandidates']==[dict(attemptId=trial,questStepId=2,reasonCode='STALE_CANDIDATE')]
    grants = done['rewardChanges']
    assert len({g['grantId'] for g in grants})==len(grants)==4
    for g in grants:
        keys(g,'grantId attemptId questId questVersion kind rewardId amount status choiceIds')
        assert g['attemptId']==trial and g['questVersion']==1 and g['questId']=='Trial'
        assert g['status']==('AwaitingChoice' if g['kind']=='Choice' else 'PendingDelivery')
        assert g['choiceIds']==(['Blue','Red'] if g['kind']=='Choice' else [])
    assert {g['kind']:(g['rewardId'],g['amount']) for g in grants}=={
        'Choice':('','1'),'Guaranteed':('Copper','1'),'XP':('','100'),'Faction':('SolarEmpire','-9007199254740993')}
    assert apply(interact)==dict(done,replayed=True)
    assert apply(loot)==dict(first,replayed=True)
    after = send('Bootstrap',pilot)
    assert after['revision']==done['revision'] and after['nextSequence']=='7'
    assert after['completionFacts']==done['completionChanges'] and after['pendingRewards']==grants
    remaining, = after['attempts']
    assert remaining['attemptId']==side and remaining['objectives'][0]['currentAmount']==1

    # Distinct IDs competing for the same sequence must serialize even on separate workers.
    competing = [event(7,revision+5,'Loot','Ore',[candidate(1,other=True)]) for _ in range(2)]
    barrier = threading.Barrier(2,timeout=10)
    auth = token()
    def compete(payload):
        barrier.wait()
        return json.loads(request(port,'ApplyEvent',payload,auth,expected=(200,409)))
    with ThreadPoolExecutor(max_workers=2) as pool:
        results = list(pool.map(compete,competing))
    winner, = [r for r in results if r['success']]
    loser, = [r for r in results if not r['success']]
    assert winner['revision']==str(revision+6) and winner['nextSequence']=='8'
    assert winner['objectiveChanges'][0]['currentAmount']==2
    assert loser['errorCode']=='SEQUENCE_CONFLICT' and loser['nextSequence']=='8'
    assert loser['currentRevision']==winner['revision']
    # Original completion and its grant IDs must survive a later revision.
    assert apply(interact)==dict(done,replayed=True)

    def npc_event(seq, rev, action, steps, quantity=1):
        target = 'Ore' if action in ('Bring','Show') else ''
        return event(seq,revision+rev,action,target,[candidate(i,other=True) for i in steps],quantity,'Guide')

    def check_ignored(payload, step, reason):
        result = apply(payload)
        assert result['outcome']=='NoMatch' and result['revision']==payload['expectedRevision']
        assert result['objectiveChanges']==[]
        assert result['ignoredCandidates']==[dict(attemptId=side,questStepId=step,reasonCode=reason)]

    dance = npc_event(8,6,'Dance',[2])
    for action in ('Dance','Interview'):
        rejected(dict(dance,action=action,receiverId=''),'INVALID_RECEIVER',8,revision+6,422)
    for action in ('Loot','Kill','Discover','Interact','Bring','Show'):
        send('ApplyEvent',dict(npc_event(8,6,action,[2]),targetId=''),400)
    check_ignored(dict(dance,receiverId='Other'),2,'TARGET_MISMATCH')
    check_ignored(dict(npc_event(9,6,'Dance',[2]),areaId='Port'),2,'LOCATION_MISMATCH')
    for i, action in enumerate(('Dance','Interview','Return')):
        result = apply(npc_event(10+i,6+i,action,[2+i]))
        change, = result['objectiveChanges']
        assert change['questStepId']==2+i and change['status']=='Completed'

    bring = npc_event(13,9,'Bring',[6,5],2)
    delivered = apply(bring)
    change, = delivered['objectiveChanges']
    assert change['questStepId']==5 and change['currentAmount']==2
    assert delivered['ignoredCandidates']==[dict(attemptId=side,questStepId=6,reasonCode='DELIVERY_ALLOCATED')]
    assert apply(bring)==dict(delivered,replayed=True)

    shown, = apply(npc_event(14,10,'Show',[7],3))['objectiveChanges']
    assert shown['currentAmount']==3
    check_ignored(npc_event(15,11,'Show',[7],3),7,'ALREADY_CREDITED')
    check_ignored(npc_event(16,11,'Show',[7],2),7,'ALREADY_CREDITED')
    increased, = apply(npc_event(17,11,'Show',[7],4))['objectiveChanges']
    assert (increased['previousAmount'],increased['currentAmount'])==(3,4)

    overdue = dict(candidate(2,1,other=True),attemptId='9007199254741995')
    expired = apply(dict(event(1,1,'Dance','',[overdue],receiver='Guide'),characterName='Late'))
    assert expired['ignoredCandidates']==[dict(attemptId=overdue['attemptId'],questStepId=2,reasonCode='EXPIRED')]


def check_migration_recovery(port, sql):
    """Simulate committed admin changes, exercising real Bootstrap and ApplyEvent."""
    auth = token()

    def send(route, payload, status=200):
        return json.loads(request(port, route, payload, auth, status))

    def snapshot(name, version, revision, sequence, amount, activation):
        data = send('Bootstrap', dict(characterName=name))
        assert (data['revision'], data['nextSequence']) == (str(revision), str(sequence))
        definition, = data['definitions']
        attempt, = data['attempts']
        for row in (definition, attempt):
            assert (row['questId'], row['questVersion']) == ('Migration', version)
        assert definition['questName'] == f'Hunt {version}'
        objective, = definition['objectives']
        progress, = attempt['objectives']
        assert objective['name'] == f'Hunt spiders {version}'
        assert objective['targetId'] == 'Spider' and objective['action'] == 'Kill'
        assert objective['questStepId'] == progress['questStepId'] == 1
        assert objective['requiredAmount'] == progress['requiredAmount'] == 5
        assert progress['status'] == 'Active' and progress['currentAmount'] == amount
        assert progress['activationRevision'] == str(activation)
        candidate = dict(attemptId=attempt['attemptId'], questId=attempt['questId'],
                         questVersion=version, questStepId=1, activationRevision=str(activation))
        return dict(characterName=name, eventId=str(uuid.uuid4()), sequence=data['nextSequence'],
                    expectedRevision=data['revision'], action='Kill', targetId='Spider', quantity=1,
                    receiverId='', zoneId='Station', areaId='Mine', occurredAt=data['serverTime'],
                    sourceTransactionId='', candidates=[candidate])

    sql("""
        INSERT INTO Quests(QuestId,QuestVersion,QuestName,QuestDescription,SuccessMsg,QuestReqId,
            QuestGiver,QuestZoneId,RestrictedClass,QuestDevStatus)
        VALUES ('Migration',1,'Hunt 1','','','','NPC','Station','','Ready');
        INSERT INTO QuestVersions(QuestId,QuestVersion,QuestName,SuccessMsg,QuestReqId,QuestGiver,
            QuestZoneId,RestrictedClass,QuestDevStatus,RepeatType,RepeatCooldownSeconds,ResetTimeUTC,
            ResetWeekday,TimeLimitSeconds,AllowRetry,RetryCooldownSeconds,QuestXP)
        SELECT 'Migration',v,CONCAT('Hunt ',v),'','','NPC','Station','','Ready','Cooldown',3600,
            '04:00:00',0,0,1,600,100 FROM (SELECT 1 v UNION ALL SELECT 2) versions;
        INSERT INTO QuestStepVersions(QuestId,QuestVersion,QuestStepId,QuestStepOrder,QuestStepName,Action,ItemName,
            NeededItems,QuestStepZoneId,QuestStepArea)
        SELECT QuestId,QuestVersion,1,1,CONCAT('Hunt spiders ',QuestVersion),'Kill','Spider',5,'Station','Mine'
        FROM QuestVersions WHERE QuestId='Migration';
        INSERT INTO CharacterQuestState(CharacterName,Revision,NextSequence)
        VALUES ('Pinned',10,1),('Updated',10,1),('Reset',10,1);
        INSERT INTO CharacterQuests(CharacterName,QuestId,QuestVersion,Status,AcceptedAt)
        SELECT CharacterName,'Migration',1,'Active','2025-01-01' FROM CharacterQuestState
        WHERE CharacterName IN ('Pinned','Updated','Reset');
        INSERT INTO CharacterQuestSteps(CharacterQuestId,QuestStepId,RequiredAmount,CurrentAmount,
            ObjectiveStatus,ActivationRevision)
        SELECT Id,1,5,0,'Active',10 FROM CharacterQuests WHERE QuestId='Migration';
    """)
    cached = {}
    for name in ('Pinned', 'Updated', 'Reset'):
        first = snapshot(name, 1, 10, 1, 0, 10)
        receipt = send('ApplyEvent', first)
        assert receipt['outcome'] == 'Applied' and not receipt['replayed']
        cached[name] = first, receipt, snapshot(name, 1, 11, 2, 1, 10)

    # Model the three player-visible outcomes. Reuse the step ID and target so
    # only identity checks can prevent a stale Kill from earning credit.
    sql("""
        START TRANSACTION;
        UPDATE Quests SET QuestVersion=2, QuestName='Hunt 2' WHERE QuestId='Migration';
        UPDATE CharacterQuestState SET Revision=Revision+1 WHERE CharacterName IN ('Updated','Reset');
        UPDATE CharacterQuests c JOIN CharacterQuestSteps p ON p.CharacterQuestId=c.Id
        SET c.QuestVersion=2, p.CurrentAmount=IF(c.CharacterName='Reset',0,p.CurrentAmount),
            p.ActivationRevision=IF(c.CharacterName='Reset',12,p.ActivationRevision)
        WHERE c.QuestId='Migration' AND c.CharacterName IN ('Updated','Reset');
        COMMIT;
    """)
    snapshot('Pinned', 1, 11, 2, 1, 10)
    assert send('ApplyEvent', cached['Pinned'][2])['outcome'] == 'Applied'
    for name, amount, activation in [('Updated', 1, 10), ('Reset', 0, 12)]:
        first, receipt, queued = cached[name]
        assert send('ApplyEvent', first) == dict(receipt, replayed=True)
        conflict = send('ApplyEvent', queued, 409)
        keys(conflict, 'success errorCode message currentRevision nextSequence retryable recovery')
        assert conflict['success'] is False and conflict['errorCode'] == 'REVISION_CONFLICT'
        assert conflict['retryable'] is True and conflict['recovery'] == 'Bootstrap'
        assert (conflict['currentRevision'], conflict['nextSequence']) == ('12', '2')
        refreshed = snapshot(name, 2, 12, 2, amount, activation)
        # A definitive rejection left no receipt. Keep the original candidates.
        retry = dict(queued, expectedRevision=refreshed['expectedRevision'])
        stale = send('ApplyEvent', retry)
        assert stale['outcome'] == 'NoMatch' and stale['revision'] == '12'
        assert stale['nextSequence'] == '3' and not stale['objectiveChanges']
        assert stale['ignoredCandidates'] == [dict(attemptId=queued['candidates'][0]['attemptId'],
                                                   questStepId=1, reasonCode='STALE_CANDIDATE')]
        assert send('ApplyEvent', retry) == dict(stale, replayed=True)
        fresh = snapshot(name, 2, 12, 3, amount, activation)
        if name == 'Reset':
            # Isolate the activation guard even with a matching version.
            old = dict(fresh['candidates'][0], activationRevision='10')
            ignored = send('ApplyEvent', dict(fresh, candidates=[old]))
            assert ignored['ignoredCandidates'][0]['reasonCode'] == 'STALE_CANDIDATE'
            fresh = snapshot(name, 2, 12, 4, amount, activation)
        applied = send('ApplyEvent', fresh)
        assert applied['outcome'] == 'Applied' and applied['revision'] == '13'
        snapshot(name, 2, 13, int(fresh['sequence'])+1, amount+1, activation)


def check(port, log):
    auth = token()
    def send(op, data, status=200, **kw):
        raw = request(port, op, data, kw.pop('auth',auth),status,**kw)
        doc = json.loads(raw)
        assert doc['success'] == (status==200)
        return doc
    base = dict(characterName="Éva'\\雪")
    for bad in [None, 'Bearer invalid', token(iss='wrong'), bearer(roles=['quest_admin']), token(roles=[]), token(aud='dara-api'),
                token(exp=1), token(tokenType='player'), token(sub='')]:
        send('Bootstrap',base,401,auth=bad)
    send('Bootstrap',base,405,method='GET')
    send('Bootstrap',base,415,media='text/plain')
    send('Bootstrap?x=1',base,400)
    send('Bootstrap','a'*65537,413)
    for invalid in ['{}', '{', '{}{}', dict(base, sessionId='bad'),dict(base,serverId='bad')]:
        send('Bootstrap',invalid,400)
    def player_logs():
        return [line for line in os.pread(log.fileno(), log.tell(), 0).decode().splitlines()
                if 'QuestXPlayer queue_us=' in line]

    assert not player_logs()
    assert send('Bootstrap',dict(characterName='Bench020'),503)['errorCode']=='DATABASE_UNAVAILABLE'
    empty = send('Bootstrap',dict(characterName='Empty'))
    assert empty==dict(success=True,characterName='Empty',revision='0',nextSequence='1',
                       serverTime=empty['serverTime'],nextExpirationAt=None,definitions=[],attempts=[],
                       completionFacts=[],pendingRewards=[],cooldowns=[],expiredAttempts=[])
    doc = send('Bootstrap',base)
    assert doc['characterName']==base['characterName'] and doc['revision']=='0'
    send('Unknown',base,404)
    send('Bootstrap',base,auth=token(aud=['other','dara-api-questx-player'],sub='dev:world-01'))
    assert send('Bootstrap',dict(characterName='empty'),400)['errorCode']=='INVALID_REQUEST'
    lines = player_logs()
    assert len(lines) == 5
    name = json.dumps(base['characterName'], ensure_ascii=False)
    assert f'operation=Bootstrap character={name} server=dev:world-01 status=200 duration_ms=' in lines[3]
    assert ['quests loaded' in line for line in lines] == [False, True, True, True, False]
    check_snapshot(send)
    cmd = dict(base,commandId=ID,sequence='301',expectedRevision='1042')
    target = dict(questId='Q1',questVersion=3,attemptId=BIG)
    send('Fail',dict(cmd,**target,reason='NPCDeath',targetId='Commander',zoneId='Station'))
    event = dict(cmd,action='Kill',quantity=1,targetId='Spider',receiverId='Commander',
                 zoneId='Station',areaId='',occurredAt=doc['serverTime'],sourceTransactionId='',
                 candidates=[dict(target,questStepId=2,activationRevision='10')])
    event['eventId']=event.pop('commandId')
    fail = dict(cmd,**target,reason='CharacterDeath',targetId='',zoneId='Station')
    claim = dict(cmd,attemptId=BIG,grantId=ID,selectedRewardId='Blue')
    for op, payload, bad, code, status, recovery in [
        ('Fail',fail,dict(reason='NPCDeath'),'INVALID_FAILURE_REASON',422,'None'),
        ('ClaimReward',claim,dict(grantId='invalid'),'INVALID_REWARD_SELECTION',422,'None'),
        ('ReconcileTimers',cmd,dict(sequence='0'),'SEQUENCE_GAP',409,'DeliverPredecessor'),
        ('GetHistory',base,dict(result='Active'),'CURSOR_STALE',409,'RestartPage'),
        ('GetCompleted',base,dict(repeatAvailable=1),'CURSOR_STALE',409,'RestartPage')]:
        send(op,payload,401,auth=None)
        send(op,dict(payload,**bad),400)
        send(op,dict(payload,unknown=True),400)
        rejected = send(op,dict(payload,characterName='Reject:'+code),status)
        keys(rejected,'success errorCode message currentRevision nextSequence retryable recovery')
        assert rejected['errorCode']==code and rejected['recovery']==recovery
        assert rejected['currentRevision']==BIG and rejected['nextSequence']=='1'
        result = send(op,payload)
        if 'sequence' in payload:
            assert result['sequence']=='301' and result['replayed'] is False
            assert result['commandId']==ID
            assert send(op,dict(payload,characterName='Replay'))['replayed'] is True
        if op in ('Fail','ReconcileTimers'):
            assert result['attemptChanges'][0]['status']==dict(
                Fail='Failed',ReconcileTimers='Expired')[op]
            assert result['cooldowns'][0]['availableAt'] is None
        if op=='ClaimReward':
            assert result['rewardChanges'][0]['grantId']==ID
        if op=='GetHistory':
            keys(result['items'][0],'questId questVersion questName questType zoneId attemptId acceptedAt finishedAt result failureReason')
        if op=='GetCompleted':
            keys(result['items'][0],'questId questVersion questName questType zoneId questCategory firstCompletedAt '
                 'lastCompletedAt completionCount repeatType repeatAvailable repeatAvailableAt activeAttemptId')
    assert send("ClaimReward",dict(claim,characterName="BadGrant"),503)["errorCode"]=="RESULT_UNKNOWN"
    for change in (dict(action='Hack'),dict(quantity=0),dict(quantity=-1),dict(quantity=1.5),
                   dict(currentAmount=50),dict(action='Bring',receiverId=''),dict(targetId=''),
                   dict(sequence=7),dict(sequence=str(2**64)),dict(eventId=''),
                   dict(occurredAt='2026-02-31T12:00:00.000000Z'),dict(candidates=[]),
                   dict(candidates=event['candidates']*2),dict(action='Loot',sourceTransactionId='')):
        send('ApplyEvent',dict(event,**change),400)
    for op in ('GetCompleted','GetHistory'):
        page = send(op,dict(base,pageSize=1))
        assert page['hasMore'] and len(page['items'])==1
        cursor = page['nextCursor']
        assert not send(op,dict(base,pageSize=1,cursor=cursor))['hasMore']
        send(op,dict(base,cursor=cursor+'x'),400)
        send(op,dict(characterName='SomeoneElse',cursor=cursor),400)
        send(op,dict(base,**({'result':'Failed'} if op=='GetHistory' else {'search':'new'}),cursor=cursor),400)
    with ThreadPoolExecutor(max_workers=20) as pool:
        names = [f'Bench{i:03}' for i in range(20)]
        replies = list(pool.map(lambda n: send('Bootstrap',dict(characterName=n)), names))
        assert [doc['characterName'] for doc in replies]==names
        for i,reply in enumerate(replies):
            aid = 9007199254740993+10*i
            assert reply['attempts'][0]['attemptId']==str(aid)
            assert reply['revision']==str(aid+1) and len(reply['expiredAttempts'])==int(i!=0)
    check_events(send, port)
    print('Bootstrap, ApplyEvent and existing HTTP doubles passed')


def benchmark(port, sql, samples, log):
    auth = token()
    clients = 20
    barrier = threading.Barrier(clients,timeout=30)
    def run(i):
        barrier.wait()
        start = time.perf_counter()
        try:
            raw = request(port,'Bootstrap',dict(characterName=f'Bench{i:03}'),auth)
            elapsed = (time.perf_counter()-start)*1000
            assert json.loads(raw)['attempts'][0]['attemptId']==str(9007199254740993+10*i)
            return elapsed,len(raw)
        except Exception:
            return None
    def calls():
        # Sum per-thread CALL counters, avoiding contention on the global program summary.
        return [int(sql("SELECT SUM(e.COUNT_STAR) FROM performance_schema.events_statements_summary_by_thread_by_event_name e "
                        "JOIN performance_schema.threads t USING(THREAD_ID) "
                        "WHERE t.PROCESSLIST_USER='qx_player' AND e.EVENT_NAME LIKE 'statement/sql/call%'")),
                int(sql("SELECT VARIABLE_VALUE FROM performance_schema.status_by_user "
                        "WHERE USER='qx_player' AND VARIABLE_NAME='Questions'"))]
    with ThreadPoolExecutor(max_workers=clients) as workers:
        assert all(list(workers.map(run,range(clients))))
        before = calls()
        offset = log.tell()
        results = [r for _ in range(math.ceil(samples / clients)) for r in workers.map(run,range(clients))]
        count, commands = [a-b for a,b in zip(calls(),before)]
        connections = sql("SELECT CURRENT_CONNECTIONS FROM performance_schema.users WHERE USER='qx_player'")
    times = sorted(r[0] for r in results if r)
    pct = [round(times[math.ceil(len(times)*p/100)-1],2) for p in (50,95,99)] if times else []
    waits = sorted(int(t)/1000 for t in re.findall(rb'QuestXPlayer queue_us=(\d+)',os.pread(
        log.fileno(),log.tell()-offset,offset)))
    queue = [waits[math.ceil(len(waits)*p/100)-1] for p in (50,95,99)] if waits else []
    sizes = [r[1] for r in results if r] or [0]
    print(dict(queue_p50_p95_p99_ms=queue,clients=clients,requests=len(results),errors=results.count(None),p50_p95_p99_ms=pct,
               calls=count,commands=commands,connections=connections,bytes_range=[min(sizes),max(sizes)]),flush=True)
    assert len(times)==len(results)==count==len(waits)


def check_banner_images(port):
    """Appended Windows column. The unmodified procedure suite covers missing columns."""
    auth = token()
    for name, image in [('Banner', 'T_QuestX_MS_Litter'), ('Exact', ' MiXeD_雪 '),
                        ('Empty', ''), ('NullImage', '')]:
        base = dict(characterName=name)
        npc_args = dict(base, questGiver='Guide', zoneId='Station')
        command = dict(npc_args, commandId=str(uuid.uuid4()), sequence='301',
                       expectedRevision='1042', questId='Q1', offeredVersion=3)
        bootstrap = json.loads(request(port, 'Bootstrap', base, auth))
        offers = json.loads(request(port, 'GetForQuestGiver', dict(npc_args, includeLocked=True), auth))
        start = json.loads(request(port, 'Start', command, auth))
        definition, = bootstrap['definitions']
        offer, = offers['quests']
        for row in (definition, offer, start['definition']):
            assert row['questImageId'] == image, row
        assert 'questImageId' not in start['attempt']


def check_npc_doubles(port):
    """Keep canned edge cases in a separate schema and process from real gameplay."""
    auth = token()
    base = dict(characterName="Éva's Scout",zoneId=" Dungeon: East! ")

    def send(payload, status=200):
        return npc.strict_json(request(port,'GetNPCAvailability',payload,auth,status))

    header = dict(success=True,serverTime='2026-12-31T23:59:59.999999Z',revision=BIG,
                  zoneId=base['zoneId'],nextRefreshAt='2027-01-01T00:00:00.000000Z')
    rows = [dict(questGiver='Dungina',availableCount=3,repeatableCount=1,minQuestLevel=5,minRepeatableLevel=10),
            dict(questGiver='Dungona',availableCount=1,repeatableCount=1,minQuestLevel=None,minRepeatableLevel=1),
            dict(questGiver=" O'Brien, Jr.! ",availableCount=2,repeatableCount=0,minQuestLevel=7,minRepeatableLevel=None)]
    assert send(base)==dict(header,questGivers=rows)
    assert send(dict(base,zoneId='Empty'))==dict(header,zoneId='Empty',nextRefreshAt=None,questGivers=[])
    invalid = send(dict(base,characterName='Reject:INVALID_REQUEST'),400)
    keys(invalid,'success errorCode message')
    assert invalid['success'] is False and invalid['errorCode']=='INVALID_REQUEST'
    for name in ('Reject:PRIVATE_DETAIL','WrongCharacter','WrongZone','DatabaseFailure'):
        doc = send(dict(base,characterName=name),503)
        assert doc==dict(success=False,errorCode='DATABASE_UNAVAILABLE',message='Journal unavailable.')
    cmd = dict(characterName='Mock',commandId=ID,sequence='301',expectedRevision='1042',
               questId='Q1',questVersion=3,attemptId=BIG)
    request(port,'Abandon',cmd,None,401)
    for change in (dict(attemptId='01'),dict(unknown=True)):
        request(port,'Abandon',dict(cmd,**change),auth,400)
    stale = dict(cmd,characterName='Reject:ATTEMPT_STALE')
    error = npc.strict_json(request(port,'Abandon',stale,auth,409))
    keys(error,'success errorCode message currentRevision nextSequence retryable recovery')
    assert error['errorCode']=='ATTEMPT_STALE' and error['recovery']=='Bootstrap'
    assert error['currentRevision']==BIG and error['nextSequence']=='1'
    for name in ('Mock','Replay'):
        result = npc.strict_json(request(port,'Abandon',dict(cmd,characterName=name),auth))
        assert result['sequence']=='301' and result['commandId']==ID
        assert result['replayed']==(name=='Replay')
        assert result['attemptChanges'][0]['status']=='Abandoned'
        assert result['cooldowns'][0]['availableAt'] is None
    print('Isolated availability and Abandon doubles passed')


def check_availability(port, sql, args):
    route = 'GetNPCAvailability'
    auth = token()
    base = dict(characterName="Éva's Scout", zoneId=" Dungeon: East! ")

    def post(op, payload, status=200):
        return npc.strict_json(request(port,op,payload,auth,status))

    before = npc.counters(sql)
    for bad in (None, token(roles=[]), token(exp=1), bearer(roles=['quest_admin'])):
        request(port, route, base, bad, 401)
    for field in base:
        request(port, route, {k:v for k,v in base.items() if k!=field}, auth, 400)
        for value in (None, 42, '', ' \t', 'a'*256):
            request(port, route, dict(base, **{field:value}), auth, 400)
    for field in ('commandId','sequence','expectedRevision','serverId','questGiver','extra'):
        request(port, route, dict(base, **{field:'1'}), auth, 400)
    assert npc.counters(sql)==before

    def send(payload, status=200):
        return npc.read_zone(post,sql,payload,status)

    invalid = send(base,400)  # No Bootstrap yet.
    keys(invalid,'success errorCode message')
    assert invalid['success'] is False and invalid['errorCode']=='INVALID_REQUEST'
    character = dict(characterName=base['characterName'])
    json.loads(request(port,'Bootstrap',character,auth))
    # Dedicated disposable publications, independent of the Dungeon quest list.
    sql("""
        INSERT INTO LevelInfo(CharName,Level,CharClass) VALUES ('Éva''s Scout',10,'Mage');
        UPDATE CharacterQuestState SET Revision=9007199254740993 WHERE CharacterName='Éva''s Scout';
        INSERT INTO Quests(QuestId,QuestVersion,QuestName,QuestDescription,SuccessMsg,QuestReqId,
                           QuestGiver,QuestZoneId,RestrictedClass,QuestDevStatus)
        VALUES ('Leave',1,'Leave','','','','Dungina',' Dungeon: East! ','Mage','Ready'),
               ('Stay',1,'Stay','','','','Dungina',' Dungeon: East! ','Mage','Ready'),
               ('Again',1,'Again','','','','Dungona',' Dungeon: East! ','Mage','Ready'),
               ('Once',1,'Once','','','',' O''Brien, Jr.! ',' Dungeon: East! ','Mage','Ready');
        INSERT INTO QuestVersions(QuestId,QuestVersion,QuestName,QuestLevel,SuccessMsg,QuestReqId,
            QuestGiver,QuestZoneId,RestrictedClass,QuestDevStatus,RepeatType,RepeatCooldownSeconds,
            ResetTimeUTC,ResetWeekday,TimeLimitSeconds,AllowRetry,RetryCooldownSeconds,CanAbandon)
        SELECT QuestId,1,QuestName,CASE QuestId WHEN 'Leave' THEN 5 WHEN 'Stay' THEN 10
            WHEN 'Again' THEN 1 ELSE 7 END,'','',QuestGiver,QuestZoneId,'Mage','Ready',
            IF(QuestId IN ('Stay','Again'),'Immediate','Never'),0,'04:00:00',0,600,0,0,QuestId<>'Stay'
        FROM Quests WHERE QuestZoneId=' Dungeon: East! ';
        INSERT INTO QuestStepVersions(QuestId,QuestVersion,QuestStepId,QuestStepOrder,Action,
                                      ItemName,NeededItems,QuestStepZoneId,QuestStepArea)
        SELECT QuestId,1,1,1,'Kill','Spider',1,QuestZoneId,'Hall'
        FROM Quests WHERE QuestZoneId=' Dungeon: East! ';
    """)
    empty = send(dict(base,zoneId='Empty'))
    keys(empty,'success serverTime revision zoneId nextRefreshAt questGivers')
    assert empty['questGivers']==[] and empty['nextRefreshAt'] is None
    assert send(dict(base,zoneId=base['zoneId'].lower()))['questGivers']==[]
    doc = send(base)
    assert doc==dict(success=True,serverTime=doc['serverTime'],revision='9007199254740993',
                     zoneId=base['zoneId'],nextRefreshAt=None,questGivers=[
        dict(questGiver=" O'Brien, Jr.! ",availableCount=1,repeatableCount=0,minQuestLevel=7,minRepeatableLevel=None),
        dict(questGiver='Dungina',availableCount=2,repeatableCount=1,minQuestLevel=5,minRepeatableLevel=10),
        dict(questGiver='Dungona',availableCount=1,repeatableCount=1,minQuestLevel=None,minRepeatableLevel=1)]), doc
    for row in doc['questGivers']:
        for key in ('availableCount','repeatableCount','minQuestLevel','minRepeatableLevel'):
            assert row[key] is None or type(row[key]) is int
    npc.schedule(send,sql,base)
    npc.burst(post,sql,args.workers,base['zoneId'])
    check_abandon(port, sql, auth, base, lambda: send(base))
    npc.lifecycle(post,sql,base['zoneId'],args.npc_examples)
    print('Windows GetNPCAvailability and Abandon HTTP checks passed')


def check_abandon(port, sql, auth, base, availability):
    character = dict(characterName=base['characterName'])

    def post(op, payload, status=200):
        before = npc.gameplay(sql) if op=='Abandon' and status!=200 else None
        doc = npc.strict_json(request(port,op,payload,auth,status))
        if before is not None:
            assert npc.gameplay(sql)==before
        return doc

    def snapshot():
        return post('Bootstrap',character)

    def command(state):
        return dict(character,commandId=str(uuid.uuid4()),sequence=state['nextSequence'],
                    expectedRevision=state['revision'])

    def start(quest):
        giver = dict(base,questGiver='Dungina')
        offers = post('GetForQuestGiver',dict(giver,includeLocked=False))
        offer = next(q for q in offers['quests'] if q['questId']==quest)
        return post('Start',dict(command(snapshot()),**giver,questId=quest,offeredVersion=offer['questVersion']))

    def abandon(state, attempt):
        return dict(command(state), **{k:attempt[k] for k in ('attemptId','questId','questVersion')})

    allowed = start('Leave')
    blocked = start('Stay')
    assert allowed['definition']['journal']['canAbandon'] is True
    assert blocked['definition']['journal']['canAbandon'] is False
    assert allowed['attempt']['questVersion']==blocked['attempt']['questVersion']==1
    npc.publish_opposite_policies(sql)
    state = snapshot()
    assert state['nextExpirationAt']==availability()['nextRefreshAt']==allowed['attempt']['expiresAt']
    cmd = abandon(state,allowed['attempt'])
    before = npc.gameplay(sql)
    request(port,'Abandon',cmd,None,401)
    assert npc.gameplay(sql)==before
    for change in (dict(attemptId='01'),dict(questVersion=0),dict(canAbandon=True)):
        post('Abandon',dict(cmd,**change),400)

    def reject(payload, code, status=409):
        before = snapshot()
        error = post('Abandon',payload,status)
        keys(error,'success errorCode message currentRevision nextSequence retryable recovery')
        assert error['errorCode']==code, error
        assert error['currentRevision']==before['revision'] and error['nextSequence']==before['nextSequence']
        if code=='ATTEMPT_STALE':
            assert error['recovery']=='Bootstrap'
        after = snapshot()
        assert after==dict(before,serverTime=after['serverTime'])

    reject(abandon(state,blocked['attempt']),'QUEST_CANNOT_ABANDON',422)
    reject(dict(cmd,attemptId=BIG),'ATTEMPT_NOT_FOUND',404)
    other = post('Bootstrap',dict(characterName='OtherScout'))
    foreign = dict(cmd,characterName='OtherScout',sequence=other['nextSequence'],expectedRevision=other['revision'])
    assert post('Abandon',foreign,404)['errorCode']=='ATTEMPT_NOT_FOUND'
    reject(dict(cmd,questId='leave'),'ATTEMPT_STALE')
    reject(dict(cmd,questVersion=cmd['questVersion']+1),'ATTEMPT_STALE')
    reject(dict(cmd,expectedRevision='0'),'REVISION_CONFLICT')
    reject(dict(cmd,sequence=str(int(cmd['sequence'])+1)),'SEQUENCE_GAP')
    reject(dict(cmd,sequence='1'),'SEQUENCE_CONFLICT')

    barrier = threading.Barrier(2,timeout=10)
    def race(_):
        barrier.wait()
        start_time = time.perf_counter()
        reply = post('Abandon',cmd)
        return reply, round((time.perf_counter()-start_time)*1000,3)

    with ThreadPoolExecutor(max_workers=2) as pool:
        results, timings = zip(*pool.map(race,range(2)))
    print('Concurrent Abandon ms',timings)
    original, replay = sorted(results,key=lambda r:r['replayed'])
    assert original['replayed'] is False and replay==dict(original,replayed=True)
    keys(original,'success serverTime revision previousRevision nextSequence nextExpirationAt '
                  'commandId sequence replayed attemptChanges cooldowns')
    assert original['commandId']==cmd['commandId'] and original['sequence']==cmd['sequence']
    assert original['previousRevision']==state['revision']
    assert original['revision']==str(int(state['revision'])+1)
    assert original['nextSequence']==str(int(state['nextSequence'])+1)
    assert original['nextExpirationAt']==blocked['attempt']['expiresAt'] and original['cooldowns']==[]
    change, = original['attemptChanges']
    assert change==dict(attemptId=cmd['attemptId'],questId='Leave',questVersion=cmd['questVersion'],
                        status='Abandoned',activeStage=None,updatedAt=original['serverTime'],
                        finishedAt=original['serverTime'],expiresAt=None,failureReason=None,repeatAvailableAt=None)
    npc.verify_commit(sql,cmd,original)
    remaining = snapshot()
    assert remaining['attempts']==[blocked['attempt']] and remaining['revision']==original['revision']
    assert remaining['nextSequence']==original['nextSequence']
    assert availability()['nextRefreshAt']==blocked['attempt']['expiresAt']
    reject(dict(cmd,questId='Stay'),'IDEMPOTENCY_CONFLICT')
    replacement = start('Leave')
    assert replacement['attempt']['attemptId']!=cmd['attemptId']
    assert replacement['attempt']['questVersion']==2 and replacement['definition']['journal']['canAbandon'] is False
    before = npc.gameplay(sql)
    assert post('Abandon',cmd)==replay
    assert npc.gameplay(sql)==before
    reject(abandon(replacement,allowed['attempt']),'ATTEMPT_NOT_FOUND',404)
    current = snapshot()
    assert replacement['attempt'] in current['attempts']
    # Send directly to Abandon so Bootstrap cannot reconcile the expired attempt first.
    expired = abandon(current,replacement['attempt'])
    sql(f"UPDATE CharacterQuests SET ExpiresAt=UTC_TIMESTAMP(6)-INTERVAL 1 SECOND WHERE Id={int(expired['attemptId'])}")
    stale = post('Abandon',expired,409)
    assert stale['errorCode']=='ATTEMPT_STALE' and stale['currentRevision']==current['revision']
    assert stale['nextSequence']==current['nextSequence']
    aid = int(cmd['attemptId'])
    assert sql(f"SELECT COUNT(*) FROM CharacterQuestSteps WHERE CharacterQuestId={aid}")=='0'
    assert sql(f"SELECT COUNT(*) FROM CharacterQuestHistory WHERE CharacterQuestId={aid} AND Result='Abandoned'")=='1'
    assert sql("SELECT COUNT(*) FROM QuestXCommandReceipts WHERE Operation='Abandon' AND ServerId='world-1'")=='1'


def check_npc(port, sql, examples, requests):
    auth = token()
    def send(op, data, status=200):
        return json.loads(request(port, op, data, auth, status))

    base = dict(characterName='Scout')
    def summary(name='Scout'):
        def post(op, payload, status):
            return npc.strict_json(request(port,op,payload,auth,status))
        return npc.read_zone(post,sql,dict(characterName=name,zoneId='Dungeon'))

    fresh = send('Bootstrap', base)
    def offers(name='Scout', giver='Dungina', locked=True):
        doc = send('GetForQuestGiver', dict(characterName=name, questGiver=giver,
                                            zoneId='Dungeon', includeLocked=locked))
        keys(doc, 'success serverTime revision questGiver zoneId quests')
        return doc

    assert fresh['revision']=='0' and fresh['nextSequence']=='1' and fresh['attempts']==[]
    assert sql('SELECT @@lower_case_table_names')=='0'
    print('Private MySQL max_connections',sql('SELECT @@max_connections'))
    for name, reason in [('Scout','LEVEL_TOO_LOW'), ('Knight','CLASS_RESTRICTED'),
                         ('Unknown','CHARACTER_DATA_UNAVAILABLE')]:
        send('Bootstrap',dict(characterName=name))
        assert summary(name)['questGivers']==[]
        rows = offers(name)['quests']
        assert len(rows)==14 and all(q['reasonCode']==reason for q in rows)
    assert offers(giver='Nobody')['quests']==[]
    assert offers(locked=False)['quests']==[]

    def command(name='Scout', quest='Test1', giver='Dungina'):
        state = send('Bootstrap', dict(characterName=name))
        row = next(q for q in offers(name,giver)['quests'] if q['questId']==quest)
        return dict(characterName=name, questId=quest, offeredVersion=row['questVersion'],
                    questGiver=giver, zoneId='Dungeon', commandId=str(uuid.uuid4()),
                    sequence=state['nextSequence'], expectedRevision=state['revision'])

    def reject(cmd, code, status=409):
        who = dict(characterName=cmd['characterName'])
        before = send('Bootstrap', who)
        error = send('Start',cmd,status)
        keys(error,'success errorCode message currentRevision nextSequence retryable recovery')
        assert error['errorCode']==code, error
        after = send('Bootstrap', who)
        assert before['revision']==after['revision']==error['currentRevision']
        assert before['nextSequence']==after['nextSequence']==error['nextSequence']
        return error

    for name in ('Scout','Knight','Unknown'):
        reject(command(name),'QUEST_REQUIREMENTS_MISSING',422)
    sql("INSERT INTO LevelInfo(CharName,Level,CharClass) VALUES ('Scout',10,'Mage')")
    # Nine unmet prerequisites and DummyFire's faction requirement are excluded.
    assert summary()['questGivers']==[dict(questGiver='Dungina',availableCount=5,repeatableCount=0,
                                         minQuestLevel=10,minRepeatableLevel=None)]
    all_rows = offers()['quests']
    eligible = offers(locked=False)
    assert {q['questId'] for q in eligible['quests']}=={'Test1','Test3','Test4','Dummy003','Dummy005'}
    assert eligible['quests']==[q for q in all_rows if q['canStart']]
    for q in all_rows:
        keys(q,'questId questVersion questName questType questImageId questCategory questLevel shortDescription '
             'status canStart reasonCode repeatAvailableAt missingRequirementGroups rewards')
        keys(q['rewards'],'questXP guaranteed selectable factionRewards')
        assert q['questImageId'] == ''
        assert q['questType']==' Armor Mission ' and q['questLevel']==10
        assert type(q['canStart']) is bool and type(q['questVersion']) is int
        assert q['missingRequirementGroups']==([] if q['canStart'] else [2])
    fire, = offers(giver='Dungona')['quests']
    assert fire['questId']=='DummyFire' and fire['reasonCode']=='QUEST_REQUIREMENTS_MISSING'
    assert all(fire['rewards'][key]==[] for key in ('guaranteed','selectable','factionRewards'))
    assert fire['missingRequirementGroups']==[2] and not offers(giver='Dungona',locked=False)['quests']
    locked_cmd = command(quest='DummyFire',giver='Dungona')
    locked = reject(locked_cmd,'QUEST_REQUIREMENTS_MISSING',422)
    reject(command(quest='Gate6'),'QUEST_REQUIREMENTS_MISSING',422)
    cmd = command()
    for change, code, status in [
            (dict(questGiver='Dungona'),'QUEST_NOT_AVAILABLE',422),
            (dict(zoneId='Elsewhere'),'QUEST_NOT_AVAILABLE',422),
            (dict(offeredVersion=cmd['offeredVersion']-1),'OFFER_VERSION_CHANGED',409),
            (dict(questId='Absent'),'QUEST_NOT_FOUND',404),
            (dict(sequence='2'),'SEQUENCE_GAP',409),
            (dict(expectedRevision='1'),'REVISION_CONFLICT',409)]:
        reject(dict(cmd,**change),code,status)
    for op, payload, bad in [('Start', cmd, dict(offeredVersion=0)),
                             ('GetForQuestGiver',dict(base,questGiver='Dungina',zoneId='Dungeon',
                                                      includeLocked=True),dict(includeLocked=1))]:
        request(port,op,payload,None,401)
        for extra in (bad,dict(level=99),dict(charClass='Mage'),dict(canStart=True),dict(serverId='fake')):
            send(op,dict(payload,**extra),400)

    started = send('Start',cmd)
    keys(started,'success serverTime revision previousRevision nextSequence nextExpirationAt '
         'commandId sequence replayed definition attempt expiredAttempts cooldowns')
    assert started['revision']=='1' and started['nextSequence']=='2' and not started['replayed']
    assert started['definition']['questImageId'] == ''
    attempt = started['attempt']
    progress, = attempt['objectives']
    step, = started['definition']['objectives']
    assert progress['questStepId']==step['questStepId']==1 and progress['status']=='Active'
    assert progress['currentAmount']==0 and progress['requiredAmount']==1
    rewards = started['definition']['rewards']
    assert rewards==next(q['rewards'] for q in all_rows if q['questId']=='Test1')
    assert rewards['guaranteed']==[dict(rewardId='Copper',order=1)]
    assert rewards['selectable']==[dict(rewardId='Blue',order=2)]
    assert rewards['factionRewards'][0]['reputationChange']=='-9007199254740993'
    replay = send('Start',cmd)
    assert replay==dict(started,replayed=True)
    reject(dict(cmd,questId='Test3'),'IDEMPOTENCY_CONFLICT')
    reject(dict(cmd,commandId=str(uuid.uuid4())),'SEQUENCE_CONFLICT')
    assert summary()['questGivers'][0]['availableCount']==4
    reject(command(),'QUEST_ALREADY_ACTIVE')
    snap = send('Bootstrap',base)
    assert snap['attempts']==[attempt] and snap['definitions']==[started['definition']]
    event = dict(base,eventId=str(uuid.uuid4()),sequence=snap['nextSequence'],
                 expectedRevision=snap['revision'],occurredAt=snap['serverTime'],action='Kill',
                 targetId='Spider',receiverId='',quantity=1,zoneId='Dungeon',areaId='Hall',
                 sourceTransactionId='',candidates=[dict(attemptId=attempt['attemptId'],
                 questId='Test1',questVersion=cmd['offeredVersion'],questStepId=1,
                 activationRevision=progress['activationRevision'])])
    applied = send('ApplyEvent',event)
    assert applied['outcome']=='Applied' and applied['revision']=='2' and applied['nextSequence']=='3'
    # Test1 is complete and all nine dependent quests are unlocked.
    assert summary()['questGivers'][0]['availableCount']==13
    reject(command(),'QUEST_ALREADY_COMPLETED')
    assert send('Start',cmd)==replay

    with ThreadPoolExecutor(max_workers=2) as pool:
        race = command('Race')
        results = list(pool.map(lambda c: send('Start',c,(200,409)),
                                [race,dict(race,commandId=str(uuid.uuid4()))]))
        assert sorted(r.get('errorCode','OK') for r in results)==['OK','SEQUENCE_CONFLICT']
        assert len(send('Bootstrap',dict(characterName='Race'))['attempts'])==1
        pair = [command('Scout','Test3'),command('Twin','Test4')]
        # Disconnect before reading a response. Wait for durable receipts before retrying.
        def disconnect(c):
            conn = http.client.HTTPConnection('127.0.0.1', port, timeout=5)
            try:
                conn.request('POST',PREFIX+'Start',json.dumps(c),
                             {'Authorization':auth,'Content-Type':'application/json'})
            finally:
                conn.close()

        list(pool.map(disconnect,pair))
        for _ in range(100):
            if sql("SELECT COUNT(*) FROM QuestXCommandReceipts WHERE CommandId IN "
                   f"('{pair[0]['commandId']}','{pair[1]['commandId']}')")=='2':
                break
            time.sleep(.05)
        else:
            raise AssertionError('Disconnected commands did not commit')
        for c in pair:
            assert send('Start',c)['replayed'] is True
    sql("UPDATE CharacterQuests SET ExpiresAt=UTC_TIMESTAMP(6)-INTERVAL 1 SECOND "
        "WHERE CharacterName IN ('Scout','Twin') AND Status='Active'")
    for c,code,status in zip(pair,['QUEST_COOLDOWN_ACTIVE','QUEST_RETRY_NOT_ALLOWED'],[409,422]):
        name = c['characterName']
        expired = send('Bootstrap',dict(characterName=name))
        assert len(expired['expiredAttempts'])==1
        row = next(q for q in offers(name)['quests'] if q['questId']==c['questId'])
        assert row['reasonCode']==code
        zone = summary(name)
        assert zone['questGivers'][0]['availableCount']==(12 if name=='Scout' else 4)
        assert zone['nextRefreshAt']==row['repeatAvailableAt']
        if code=='QUEST_COOLDOWN_ACTIVE':
            assert zone['nextRefreshAt']>zone['serverTime']
        reject(command(name,c['questId']),code,status)
    assert sql("SELECT DISTINCT ServerId FROM QuestXCommandReceipts WHERE CharacterName='Scout'")=='world-1'
    if examples:
        with open(examples,'w') as output:
            json.dump(dict(Bootstrap=fresh,GetForQuestGiver=eligible,Start=started,ApplyEvent=applied,
                           lockedAcceptance=locked,duplicateAcceptance=replay),output,indent=2)
            output.write('\n')
    if requests:
        offer = dict(base,questGiver='Dungina',zoneId='Dungeon',includeLocked=False)
        with open(requests,'w') as output:
            json.dump(dict(Bootstrap=base,GetForQuestGiver=offer,Start=cmd,ApplyEvent=event,
                           lockedAcceptance=locked_cmd,duplicateAcceptance=cmd),output,indent=2)
            output.write('\n')
    print('Dungeon integration passed')



def run(sock, args):
    mysql = ['mysql','--no-defaults','-uroot','-S',str(sock),'-BN','--binary-as-hex']
    password = secrets.token_hex(24)
    source = ROOT / 'SQLLookup'
    for schema in ('test_qx_player','DaraQuestTest'):
        subprocess.run(mysql, input=f'CREATE DATABASE {schema};',text=True,check=True)
        for module in ('Factions','Quests','QuestXPlayer'):
            with (source / f'MySQLCreate{module}.sql').open() as script:
                subprocess.run(mysql+[schema], stdin=script, stdout=subprocess.DEVNULL, check=True)
    with (source / 'MySQLTestQuestXPlayerBootstrap.sql').open() as script:
        subprocess.run(mysql+['DaraQuestTest'], stdin=script, stdout=subprocess.DEVNULL, check=True)
    print('Windows SQL Bootstrap test passed', flush=True)
    with (ROOT / 'tests/fixtures/quest_x_player.sql').open() as script:
        subprocess.run(mysql+['test_qx_player'], stdin=script, check=True)
    with (ROOT / 'tests/fixtures/quest_x_apply_event.sql').open() as script:
        subprocess.run(mysql+['test_qx_player'], stdin=script, check=True)
    with (ROOT / 'tests/fixtures/quest_x_npc.sql').open() as script:
        subprocess.run(mysql+['test_qx_player'], stdin=script, check=True)
    setup = f"""
USE test_qx_player;
CREATE USER 'qx_player'@'localhost' IDENTIFIED BY '{password}';
GRANT EXECUTE ON PROCEDURE test_qx_player.sp_QuestXPlayerBootstrap TO 'qx_player'@'localhost';
GRANT EXECUTE ON PROCEDURE test_qx_player.sp_QuestXPlayerApplyEvent TO 'qx_player'@'localhost';
GRANT EXECUTE ON PROCEDURE test_qx_player.sp_QuestXPlayerStart TO 'qx_player'@'localhost';
GRANT EXECUTE ON PROCEDURE test_qx_player.sp_QuestXPlayerGetForQuestGiver TO 'qx_player'@'localhost';
GRANT EXECUTE ON PROCEDURE test_qx_player.sp_QuestXPlayerAbandon TO 'qx_player'@'localhost';
GRANT EXECUTE ON PROCEDURE test_qx_player.sp_QuestXPlayerGetNPCAvailability TO 'qx_player'@'localhost';
SET GLOBAL time_zone='+05:00';
"""
    def sql(stmt):
        return subprocess.check_output(mysql+['-e',stmt],text=True).strip()
    pending = ('Fail','ClaimReward','ReconcileTimers','GetCompleted','GetHistory')
    setup += '\n'.join(mock_sql('test_qx_player',pending))
    setup += '\nCREATE DATABASE test_qx_doubles; USE test_qx_doubles;\n'
    setup += '\n'.join(mock_sql('test_qx_doubles',('Abandon','GetNPCAvailability','Bootstrap','GetForQuestGiver','Start')))
    subprocess.run(mysql,input=setup+'\n',text=True,check=True)
    with player_api(sock,args,password,'test_qx_player') as (port,log):
        check(port, log)
        check_availability(port, lambda stmt: sql('USE test_qx_player; '+stmt),args)
        assert sql("SELECT COUNT(*) FROM test_qx_player.CharacterQuestHistory WHERE Result='Expired'")=='21'
        assert sql("SELECT Revision FROM test_qx_player.CharacterQuestState WHERE CharacterName='Bench020'")=='9007199254741193'
        assert sql("SELECT COUNT(*) FROM test_qx_player.QuestXCommandReceipts WHERE CharacterName='Pilot' AND ServerId='world-1'")=='17'
        assert sql("SELECT COUNT(*) FROM test_qx_player.QuestXLootCredits WHERE CharacterName='Pilot'")=='4'
        assert sql("SELECT COUNT(*) FROM test_qx_player.CharacterQuestHistory WHERE CharacterName='Pilot'")=='1'
        check_npc(port, lambda stmt: sql('USE test_qx_player; '+stmt), args.examples, args.requests)
        check_migration_recovery(port, lambda stmt: sql('USE test_qx_player; '+stmt))
        connections = int(sql("SELECT CURRENT_CONNECTIONS FROM performance_schema.users WHERE USER='qx_player'"))
        assert 0 < connections <= args.workers
        print('Private player connections', connections)
        if args.benchmark:
            benchmark(port,sql,args.benchmark,log)
        if args.https:
            from quest_x_player_https import check_https
            check_https(port,token(),args.https)
    with player_api(sock,args,password,'test_qx_doubles') as (port,_):
        check_npc_doubles(port)
        check_banner_images(port)


@contextmanager
def player_api(sock, args, password, schema):
    with socket.socket() as sock_port:
        sock_port.bind(('127.0.0.1',0))
        port = sock_port.getsockname()[1]
    env = dict(DARA_DB_URI='unix://'+str(sock), DARA_DB_NAME=schema,
               DARA_DB_USER='qx_player',DARA_DB_PASSWORD=password,DARA_QUEST_PLAYER_WORKERS=str(args.workers),
               DARA_QUEST_PLAYER_QUEUE_LIMIT=str(args.queue),DARA_API_JWT_SECRET=SECRET,DARA_API_PORT=str(port),
               DARA_QUEST_SERVER_JWT_SECRET=KEY)
    with tempfile.TemporaryFile() as log, process([args.binary],env=env,stderr=log) as child:
        for _ in range(100):
            if child.poll() is not None:
                raise RuntimeError('API process exited')
            try:
                with socket.create_connection(('127.0.0.1',port)):
                    break
            except OSError:
                time.sleep(.05)
        else:
            raise RuntimeError('API startup timeout')
        yield port,log
        logs = os.pread(log.fileno(),log.tell(),0)
        if any(value.encode() in logs for value in (KEY, SECRET, password, 'Bearer ', 'eyJ')):
            raise AssertionError('Credential material in API logs')


if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('binary')
    parser.add_argument('--npc-examples')
    parser.add_argument('--examples')
    parser.add_argument('--requests')
    parser.add_argument('--https',type=int,metavar='PORT')
    parser.add_argument('--benchmark',type=int,default=0,metavar='SAMPLES_PER_LEVEL')
    parser.add_argument('--workers',type=int,default=8)
    parser.add_argument('--queue',type=int,default=128)
    args = parser.parse_args()
    private_mysql(lambda sock: run(sock,args))
