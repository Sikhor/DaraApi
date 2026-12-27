"""Run against a fresh, private MySQL instance. Never reads the game's configuration."""
import base64
import hmac
import http.client
from copy import deepcopy
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import tempfile
import time
import uuid
from contextlib import contextmanager
from urllib.parse import quote
from decimal import Decimal

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = ROOT / 'tests/fixtures/quest_x_admin_3a.sql'
PREFIX = '/api/QuestXAdmin/'


SECRET = secrets.token_hex(32)


def bearer(key=SECRET, alg='HS256', **claims):
    def encode(data):
        return base64.urlsafe_b64encode(data).rstrip(b'=').decode()

    now = int(time.time())
    payload = dict(iss='dara-game-server', aud='dara-api', iat=now, exp=now + 300,
                   characterName='Nobody')
    payload.update(claims)
    message = encode(json.dumps({'alg': alg}).encode()) + '.' + encode(json.dumps(payload).encode())
    return 'Bearer ' + message + '.' + encode(hmac.digest(key.encode(), message.encode(), 'sha256'))


@contextmanager
def process(command, **kwargs):
    child = subprocess.Popen(command, **kwargs)
    try:
        yield child
    finally:
        child.terminate()
        child.wait(timeout=30)


def check(port, sql):
    admin_token = bearer(roles=['quest_admin'], aud=['dara-chat', 'dara-api'])
    player = bearer()

    def request(path, status=200, body=None, media='application/json', token=admin_token, extra=None, parse_float=float):
        conn = http.client.HTTPConnection('127.0.0.1', port, timeout=6)
        admin = not path.startswith('/')
        headers = {'Content-Type': media, **(extra or {})}
        if token:
            headers['Authorization'] = token
        conn.request('POST' if body is not None else 'GET', PREFIX + path if admin else path, body, headers)
        response = conn.getresponse()
        data = json.loads(response.read(), parse_float=parse_float)
        assert response.status in (status if isinstance(status, tuple) else (status,)), (path, response.status, data)
        if status == 401:
            assert response.getheader('WWW-Authenticate') == 'Bearer'
        if admin:
            assert response.getheader('Cache-Control') == 'no-store'
            assert data['success'] is (200 <= response.status < 300)
        return data

    overview = 'GetMobLootOverview'
    loot = overview + '?mobId='
    request(loot + 'KrakenMother', 401, token=None)
    request(loot + 'KrakenMother', 401, token=bearer(key='wrong', roles=['quest_admin']))
    request(loot + 'KrakenMother', 403, token=player)
    request(loot + 'KrakenMother', 405, body='{}')
    request(PREFIX + 'GetMobLootOverView?mobId=KrakenMother', 404)
    for query in ['', '?mobId=', '?mobId=+%09%0A', '?mobId=%E3%80%80', '?MobId=X',
                  '?mobId=%GG', '?mobId=%FF', '?mobId=%00', '?mobId=A&mobId=B',
                  '?mobId=A&extra=B', '?mobId=' + 'x'*256]:
        request(overview + query, 400)
    for mob_id in [" MiXeD+雪 &?' ", 'é'*255]:
        assert request(loot + quote(mob_id, safe=''))['mobId'] == mob_id

    for _ in range(4):
        kraken = request(loot + 'KrakenMother')
        assert kraken['overviewStatus'] == 'OK' and kraken['configuredDropCount'] == 4
        assert kraken['configuredEquipmentChance'] == 100 and kraken['hasZoneAliases'] is False
        assert [i['distribution'] for i in kraken['items']] == ['Exclusive']*2 + ['Restricted']*6
        assert all(i['dropChance'] == 50 for i in kraken['items'])
        assert kraken['items'][0] == dict(itemId='Axe_FleshRipper', itemName='The Flesh Ripper',
            itemType='Weapon', quality='Hyper', distribution='Exclusive', dropChance=50,
            probabilityMethod='Exact', minAmount=1, maxAmount=1, weight=100, isGuaranteed=False)
        spider = request(loot + '002_Spider')
        assert [(i['itemId'], i['dropChance']) for i in spider['items']] == [
            ('L1SilkRareResource', 35.78571429), ('L1LeatherResource', 7.15714286),
            ('L1SilkResource', 7.15714286)]
        assert all(i['itemType'] == 'Resource' and i['quality'] is None for i in spider['items'])
        sinna = request(loot + '008GBBoardaSinna')
        assert sinna['configuredDropCount'] == 2 and len(sinna['items']) == 4
        assert all(i['dropChance'] == 50 for i in sinna['items'])
        assert request('/ready') == {'status': 'ok'}

    precise, = request(loot + 'HighPrecision', parse_float=Decimal)['items']
    assert precise['dropChance'] == Decimal('0.12345678901234567890')
    assert precise['probabilityMethod'] == 'Estimated4096'
    guaranteed = request(loot + 'Guaranteed')
    item, = guaranteed['items']
    assert item['weight'] == 9223372036854775807 and item['isGuaranteed'] is True
    assert guaranteed['hasZoneAliases'] is True
    ambiguous = request(loot + 'CoarsieNorsi')
    assert ambiguous == dict(success=True, mobId='CoarsieNorsi', mobName='Norsi', mobLevel=5,
        difficulty='GroupBoss', profileCode='Animal', overviewStatus='Ambiguous',
        resolutionStatus='Ambiguous', hasZoneAliases=False, configuredEquipmentChance=100,
        configuredDropCount=2, configuredResourceChance=50.1, items=[])
    unknown = request(loot + 'UnknownMob12345')
    assert unknown['overviewStatus'] == unknown['resolutionStatus'] == 'UnknownMob'
    assert unknown['items'] == [] and unknown['mobName'] is None and unknown['mobLevel'] is None
    assert unknown['configuredDropCount'] is None and unknown['configuredResourceChance'] is None
    for status in ['EmptyPool', 'ProfileNotReady', 'MissingDifficultyRule', 'NoEligibleDrops']:
        result = request(loot + status)
        assert result['overviewStatus'] == status and result['items'] == []
    for invalid in ['NoRows', 'BadColumns', 'DatabaseError']:
        failure = request(loot + invalid, 500)
        assert failure == dict(success=False, errorCode='INTERNAL_ERROR',
                               message='Could not complete the request.')
    assert request(loot + 'KrakenMother') == kraken

    assert request('/health', token=None) == {'status': 'ok'}
    assert request('/ready', token=None) == {'status': 'ok'}
    request('/ready', 403, token=None, extra={'X-Forwarded-Proto': 'https'})
    now = int(time.time())
    # Admin clock tolerance applies only to iat, never to exp or nbf.
    for lifetime in (1, 60, 299, 300):
        issued = int(time.time()) + 30
        request('GetQuests', token=bearer(roles=['quest_admin'], iat=issued, exp=issued+lifetime))
    for issued, expires, extra in [
            (now, now, {}), (now, now-1, {}), (now, now+301, {}),
            (now-301, now-1, {}), (now+35, now+335, {}), (now, now+300, {'nbf': now+20})]:
        invalid = bearer(roles=['quest_admin'], iat=issued, exp=expires, **extra)
        assert request('GetQuests', 401, token=invalid)['errorCode'] == 'UNAUTHORIZED'
    long_token = bearer(roles=['quest_admin'], iat=now, exp=now+301)
    request('SaveQuest', 401, '{}', token=long_token)
    request('AdminSyncMobCatalog', 401, '{}', token=long_token)
    # The legacy route still authenticates longer tokens before comparing character names.
    request('/QuestGetOpen', 403, '{"charName":"nobody"}', token=long_token)
    request('GetQuests', 403, token=bearer(roles=['dara_admin']))
    for invalid in [None, 'Basic abc', 'Bearer malformed', bearer(key='wrong'),
                    bearer(aud='dara-chat'), bearer(iss='other'), bearer(alg='none'),
                    bearer(iat=now-300, exp=now-60), bearer(nbf=now+120), bearer(iat=now+90),
                    bearer(exp=None), bearer(characterName=''), bearer(roles='quest_admin')]:
        assert request('GetQuests', 401, token=invalid)['errorCode'] == 'UNAUTHORIZED'
    for route in ['GetQuestTree', 'GetQuests', 'GetQuest', 'GetVersion', 'GetVersions', 'GetReferenceData',
                  'SaveQuest', 'SetEnabled', 'ValidateQuest']:
        body = '{}' if route in ['SaveQuest', 'SetEnabled', 'ValidateQuest'] else None
        assert request(route, 403, body, token=player)['errorCode'] == 'FORBIDDEN'
    request('GetQuests', 403, token=bearer(roles=['chat_admin']))
    request('/QuestGetOpen', 401, '{"charName":"Nobody"}', token=None)
    request('/QuestGetOpen', 403, '{"charName":"nobody"}', token=player)
    assert request('GetQuests', 405, '{}')['errorCode'] == 'METHOD_NOT_ALLOWED'
    for invalid in ['page=0', 'pageSize=0', 'pageSize=201', 'enabled=2', 'page=1&page=2']:
        request('GetQuests?' + invalid, 400)
    request('GetQuest', 400)
    assert request('GetQuest?questId=missing', 404)['errorCode'] == 'QUEST_NOT_FOUND'
    request('GetQuestTree', 401, token=None)
    request('GetQuestTree', 401, token=bearer(key='wrong', roles=['quest_admin']))
    request('GetQuestTree', 405, '{}')
    for query in ['page=1', 'enabled=true', 'search=Repair']:
        assert request('GetQuestTree?' + query, 400)['errorCode'] == 'INVALID_QUERY_PARAMETERS'
    catalog = request('GetQuestTree')
    assert set(catalog) == {'success', 'quests'}
    assert len(catalog['quests']) == 2
    disabled, = [item for item in catalog['quests'] if not item['isEnabled']]
    assert disabled == dict(questId='__TEST_J', questName='Repair', questLevel=1, questOrder=1,
                            questZoneId='Station', questGiver='Bob', questCategory='Story',
                            questType='', questVersion=1, isEnabled=False, dependencies=[])
    listing = request('GetQuests')
    assert (listing['total'], listing['page'], listing['pageSize']) == (2, 1, 50)
    assert set(listing) == {'success', 'total', 'page', 'pageSize', 'quests'}
    for item in listing['quests']:
        assert set(item) == {'questId', 'questName', 'questGiver', 'questZoneId', 'questType',
                             'questCategory', 'questDifficulty', 'questLevel', 'questVersion',
                             'questDevStatus', 'stepCount', 'isEnabled', 'createdBy', 'modifiedBy', 'modifiedAt'}
        assert item['questType'] == ''
    for number, item in enumerate(listing['quests'], 1):
        assert request(f'GetQuests?page={number}&pageSize=1')['quests'] == [item]
    empty = request('GetQuests?page=3&pageSize=1')
    assert empty['total'] == 2 and empty['quests'] == []
    for query in ['search=Repair', 'search=__TEST_J', 'zoneId=Station', 'questGiver=Bob',
                  'category=Story', 'enabled=false', 'zoneId=Station&enabled=false']:
        page = request('GetQuests?' + query)
        item, = page['quests']
        assert page['total'] == 1 and item['questId'] == '__TEST_J'
        assert item['stepCount'] == 2 and item['isEnabled'] is False and 'steps' not in item
        assert item['questCategory'] == 'Story' and item['questType'] == ''
    assert request('GetQuests?enabled=true')['quests'][0]['questId'] == 'Second'
    assert request('GetQuests?search=%27')['total'] == 0

    # Exercise both current list rows and published tree nodes in the private database.
    for types in [('Armor Mission', 'Weapon Mission'), ('  MiXeD Mission  ', ''), ('', '')]:
        for table in ('Quests', 'QuestVersions'):
            sql(f"UPDATE {table} SET QuestType=IF(QuestId='__TEST_J','{types[0]}','{types[1]}')")
        for route in ('GetQuests', 'GetQuestTree'):
            rows = request(route)['quests']
            assert {q['questId']: (q['questType'], q['questCategory']) for q in rows} == {
                '__TEST_J': (types[0], 'Story'), 'Second': (types[1], 'Other')}
        assert request('GetQuests?category=Story&pageSize=1')['quests'][0]['questType'] == types[0]

    expected = json.loads(FIXTURE.read_text().split("SET @doc='")[1].split("';")[0])
    for entries in [expected['requirements'], *expected['rewards'].values()]:
        for entry in entries:
            entry.setdefault('enabled', True)
            entry.setdefault('adminComment', '')
    for _ in range(3):
        q = request('GetQuest?questId=__TEST_J')['quest']
        for key, value in expected.items():
            assert q[key] == value, (key, q[key], value)
        assert q['isEnabled'] is False and q['steps'][1]['isHidden'] is True
        assert q['publishedBy'] == 'Tester' and q['publishedAt'].endswith('Z')
        assert q['changeComment'] == 'Initial' and q['questVersion'] == 1
        other = request('GetQuest?questId=Second')['quest']
        assert other['requirements'] == [] and other['timelineId'] is None
        assert other['rewards'] == dict(guaranteed=[], selectable=[], factionRewards=[])
        refs = request('GetReferenceData')
        assert refs['exclusiveQuestRewards'] == []
        assert any(f['factionId'] == 'Old' and f['isActive'] is False for f in refs['factions'])
        assert any(t['timelineId'] == 'Command Center' for t in refs['timelines'])
        assert 'Weekly' in refs['repeatTypes'] and 'FactionMaximum' in refs['requirementTypes']
        assert request('/ready') == {'status': 'ok'}
        assert request('/QuestGetOpen', body='{"charName":"Nobody"}', token=player) == {'rows': []}


    def post(path, payload, status=200):
        return request(path, status, json.dumps(payload))

    def load():
        return request('GetQuest?questId=TestWrite')['quest']

    request('SaveQuest', 405)
    request('SaveQuest', 415, '{}', 'text/plain')
    request('ValidateQuest', 400, '{')
    # Both limits are checked from headers. Avoid racing the server closing the socket.
    for path, size in [('SaveQuest', 1024 * 1024 + 1), ('/QuestGetOpen', 16385)]:
        request(path, 413, b'', extra={'Content-Length': str(size), 'Expect': '100-continue'})
    post('SetEnabled', {'questId': 'missing', 'isEnabled': False}, 404)
    post('SetEnabled', {'questId': 'Second', 'isEnabled': 1}, 400)
    post('SaveQuest', {'quest': q}, 400)
    assert q['questImageId'] == ''
    banner = 'T_QuestX_MS_Litter'
    draft = dict(q, questId='TestWrite', modifiedBy='Forged', createdBy='Forged', questImageId=banner)
    del draft['isEnabled']
    create = dict(quest=draft, expectedVersion=0, changeComment='Outer', moderator='Forged')
    validation = post('ValidateQuest', create)
    assert validation['valid'] and not validation['errors'] and len(validation['warnings']) == 2
    request('GetQuest?questId=TestWrite', 404)
    created = post('SaveQuest', create, 201)
    assert created['created'] is True and created['modifiedBy'] == 'TestService'
    assert created['questVersion'] == 1 and created['modifiedAt'].endswith('Z')
    assert post('SaveQuest', create, 409)['errorCode'] == 'QUEST_ALREADY_EXISTS'
    first = load()
    assert first['questImageId'] == banner
    assert first['isEnabled'] and first['createdBy'] == first['publishedBy'] == 'TestService'
    assert first['changeComment'] == 'Outer'
    # The legacy gameplay procedure only accepts simple objectives.
    legacy = dict(draft, questId='Legacy3B', steps=draft['steps'][:1])
    post('SaveQuest', dict(quest=legacy, expectedVersion=0), 201)
    sql("CALL sp_QuestStart('Player3B','Legacy3B'); CALL sp_QuestUpdate('Player3B','Legacy3B',1,'Widget',1);")
    progress = "SELECT COUNT(*) FROM QuestOpenSteps WHERE QuestId='Legacy3B' AND NeededItems=2 AND DoneItems=1"
    assert sql(progress) == '1'
    legacy['steps'] = [dict(legacy['steps'][0], neededItems=8)]
    post('SaveQuest', dict(quest=legacy, expectedVersion=1))
    post('SetEnabled', dict(questId='Legacy3B', isEnabled=False))
    for flag in [False, False, True, False]:
        result = post('SetEnabled', dict(questId='TestWrite', isEnabled=flag, moderator='Fake'))
        assert result['isEnabled'] is flag and result['questVersion'] == 1
    original = load()
    update = dict(quest=original, expectedVersion=1, changeComment='Round trip')
    post('SaveQuest', dict(update, quest=dict(original, questId='testwrite')), 409)
    for problem in ['missing', 'objective', 'duplicate', 'dates', 'faction', 'void']:
        bad = deepcopy(update)
        doc = bad['quest']
        doc['questName'] = 'Should roll back'
        if problem == 'missing':
            del doc['rewards']['guaranteed']
        elif problem == 'objective':
            doc['steps'][0]['neededItems'] = 0
        elif problem == 'duplicate':
            doc['rewards']['selectable'][1]['order'] = 1
        elif problem == 'dates':
            doc['availability']['availableUntil'] = '2019-01-01T00:00:00Z'
        elif problem == 'faction':
            doc['requirements'][0]['factionId'] = 'Old'
        else:
            doc['questDevStatus'] = 'Void'
        invalid = post('ValidateQuest', bad)
        assert not invalid['valid'] and invalid['errors']
        assert post('SaveQuest', bad, 422)['errorCode'] == invalid['errors'][0]['code']
        assert load() == original
    assert post('ValidateQuest', update)['valid'] and load() == original
    saved = post('SaveQuest', update)
    assert saved['created'] is False and saved['questVersion'] == 2
    current = load()
    for key in original.keys() - {'questVersion','publishedAt','modifiedAt','changeComment'}:
        assert current[key] == original[key], key
    assert current['changeComment'] == 'Round trip' and not current['isEnabled']
    stale = post('SaveQuest', update, 409)
    assert stale['expectedVersion'] == 1 and stale['currentVersion'] == 2
    assert stale['modifiedBy'] == 'TestService'
    candidates = [dict(quest=dict(load(), isEnabled=True, questName=name), expectedVersion=2)
                  for name in ['Alice', 'Bob']]
    def race(candidate):
        conn = http.client.HTTPConnection('127.0.0.1', port, timeout=6)
        conn.request('POST', PREFIX + 'SaveQuest', json.dumps(candidate), {'Content-Type':'application/json', 'Authorization': admin_token})
        response = conn.getresponse()
        data = json.loads(response.read())
        if response.status == 409:
            assert data['errorCode'] == 'QUEST_VERSION_CONFLICT'
        return response.status
    with ThreadPoolExecutor(2) as pool:
        assert sorted(pool.map(race, candidates)) == [200, 409]
    latest = load()
    assert not latest['isEnabled'] and latest['questVersion'] == 3
    assert sql("SELECT COUNT(*) FROM QuestVersions WHERE QuestId='TestWrite'") == '3'
    assert sql("SELECT QuestName FROM QuestVersions WHERE QuestId='TestWrite' AND QuestVersion=1") == first['questName']
    assert sql(progress) == '1'
    cycle = dict(draft, questId='Cycle', questReqId='TestWrite')
    post('SaveQuest', dict(quest=cycle, expectedVersion=0), 201)
    circular = dict(quest=dict(latest, questReqId='Cycle'), expectedVersion=3)
    assert post('SaveQuest', circular, 422)['errorCode'] == 'CIRCULAR_QUEST_REQUIREMENT'
    large = dict(latest, steps=[dict(latest['steps'][0], questStepId=i) for i in range(1, 60)])
    assert post('ValidateQuest', dict(quest=large, expectedVersion=3))['valid']
    assert load() == latest

    def history():
        return request('GetVersions?questId=TestWrite')

    def snapshot(version, quest_id='TestWrite'):
        return request(f'GetVersion?questId={quest_id}&version={version}')['quest']

    for endpoint in ['GetVersion', 'GetVersions']:
        request(endpoint, 400)
        request(endpoint, 405, '{}')
    request('GetVersion?questId=TestWrite', 400)
    request('GetVersion?questId=TestWrite&version=0', 400)
    assert request('GetVersions?questId=unknown', 404)['errorCode'] == 'QUEST_NOT_FOUND'
    for key in ['unknown', 'TestWrite']:
        missing = request(f'GetVersion?questId={key}&version=99', 404)
        assert missing['errorCode'] == 'QUEST_VERSION_NOT_FOUND'

    versions = history()
    assert versions['currentVersion'] == 3 and versions['questId'] == 'TestWrite'
    fields = ['questVersion', 'publishedBy', 'publishedAt', 'changeComment']
    assert versions['versions'] == [{key: value[key] for key in fields}
                                    for value in (latest, current, first)]
    post('SetEnabled', dict(questId='TestWrite', isEnabled=True))
    post('SetEnabled', dict(questId='TestWrite', isEnabled=False))
    assert history() == versions
    operational = {'createdBy', 'modifiedBy', 'modifiedAt', 'isEnabled'}
    original_snapshot = snapshot(1)
    assert original_snapshot == {k: v for k, v in first.items() if k not in operational}
    dependent = snapshot(1, 'Cycle')
    assert dependent['questReqId'] == 'TestWrite'
    assert dependent['requirements'] == first['requirements']

    # Deliberately change every child result set to catch accidental current-version reads.
    revised = deepcopy(latest)
    revised['questImageId'] = ''
    revised['steps'][0]['neededItems'] = 7
    revised['requirements'] = []
    revised['rewards'] = dict(guaranteed=[], selectable=[], factionRewards=[])
    post('SaveQuest', dict(quest=revised, expectedVersion=3))
    assert load()['questImageId'] == snapshot(4)['questImageId'] == ''
    assert snapshot(4)['rewards'] == revised['rewards']
    assert snapshot(1) == original_snapshot
    restored = post('SaveQuest', dict(quest=original_snapshot, expectedVersion=4,
                                      changeComment='Restore version 1'))
    assert restored['questVersion'] == 5
    assert load()['questImageId'] == snapshot(5)['questImageId'] == banner
    assert [v['questVersion'] for v in history()['versions']] == [5, 4, 3, 2, 1]
    assert snapshot(1) == original_snapshot and snapshot(4)['steps'] == revised['steps']
    restored_snapshot = snapshot(5)
    for key in original_snapshot.keys() - set(fields):
        assert restored_snapshot[key] == original_snapshot[key], key
    assert not load()['isEnabled']
    assert snapshot(1, 'Legacy3B')['steps'][0]['neededItems'] == 2
    assert snapshot(2, 'Legacy3B')['steps'][0]['neededItems'] == 8
    assert sql(progress) == '1'

    # The legacy publisher leaves attribution and comments unset.
    sql("CALL sp_QuestPublishVersion('Second',NULL)")
    imported = request('GetVersions?questId=Second')['versions'][0]
    assert imported['publishedBy'] is None and imported['changeComment'] is None
    assert snapshot(imported['questVersion'], 'Second')['publishedBy'] is None

    # Simulate imported prerequisites in the isolated database, including an unresolved ID.
    sql("""SET @v=(SELECT QuestVersion FROM Quests WHERE QuestId='Second');
        UPDATE QuestVersions SET QuestOrder=NULL WHERE QuestId='Second' AND QuestVersion=@v;
        INSERT INTO QuestRequirements
            (QuestId,QuestVersion,RequirementGroup,RequirementType,RequiredId,RequiredAmount,IsEnabled)
        VALUES ('Second',@v,2,'QuestCompleted','TestWrite',9223372036854775807,1),
               ('Second',@v,2,'QuestCompleted','Missing',3,1),
               ('Second',@v,0,'QuestCompleted','__TEST_J',1,1),
               ('Second',@v,3,'QuestCompleted','Disabled',1,0),
               ('Second',@v,4,'QuestActive','Active',1,1),
               ('Second',1,5,'QuestCompleted','Old',1,1)""")
    nodes = request('GetQuestTree')['quests']
    ids = [node['questId'] for node in nodes]
    assert ids == sql("""SELECT QuestId FROM QuestAdminTreeQuests
                         ORDER BY QuestLevel,QuestOrder IS NULL,QuestOrder,QuestId""").splitlines()
    assert len(ids) == len(set(ids))
    second = nodes[ids.index('Second')]
    assert second['questVersion'] == imported['questVersion'] and second['questOrder'] is None
    assert second['dependencies'] == [
        dict(questId='__TEST_J', group=0, type='QuestCompleted', amount=1),
        dict(questId='Missing', group=2, type='QuestCompleted', amount=3),
        dict(questId='TestWrite', group=2, type='QuestCompleted', amount=9223372036854775807),
    ]
    assert request('/ready') == {'status': 'ok'}

    check_migration(request, post, sql, q)
    check_acquisition(request, post, sql, q)


def check_acquisition(request, post, sql, quest):
    refs = 'GetReferenceData'
    request(refs, 401, token=None)
    owner = 'MS_DetailedCheckNewArrivals'
    shield = 'BordgerShield000'
    sql(f"INSERT INTO MockExclusiveRewards VALUES ('{shield}','{owner}'),(' MiXeD 雪 ',' Quest_X ')")
    assert request(refs)['exclusiveQuestRewards'] == [
        dict(itemId=' MiXeD 雪 ', questId=' Quest_X '), dict(itemId=shield, questId=owner)]

    def draft(name, item, version):
        doc = deepcopy(quest)
        doc['questId'] = name
        doc['rewards']['selectable'][0]['rewardId'] = item
        return dict(quest=doc, expectedVersion=version)

    for item, code, message in [
            ('ApprenticeStaff', 'QUEST_REWARD_NOT_ALLOWED', 'ApprenticeStaff is not allowed as a quest reward.'),
            (shield, 'QUEST_REWARD_RESERVED', f'{shield} is already assigned to {owner}.'),
            ('BadDiagnostic', 'QUEST_REWARD_NOT_ALLOWED', 'This item is not allowed as a quest reward.')]:
        for name in ('OtherQuest', 'DirectSignal'):
            invalid = post('ValidateQuest', draft(name, item, 0))
            assert invalid['valid'] is False and len(invalid['warnings']) == 2, invalid
            assert invalid['errors'] == [dict(code=code, message=message)], invalid
        failure = dict(success=False, errorCode=code, message=message)
        assert post('SaveQuest', draft('OtherQuest', item, 0), 422) == failure
        migration = draft('OtherQuest', item, 3)
        assert post('PreviewSaveImpact', migration, 422) == failure
        migration.update(migrationPolicy='UpdateActive', impactToken='a'*64, requestId=str(uuid.uuid4()))
        assert post('SaveQuestWithMigration', migration, 422) == failure

    post('SaveQuest', draft(owner, shield, 0), 201)
    existing = request('GetQuest?questId=' + owner)['quest']
    assert existing['rewards']['selectable'][0]['rewardId'] == shield
    update = dict(quest=existing, expectedVersion=1)
    assert post('ValidateQuest', update)['valid']
    assert post('SaveQuest', update)['questVersion'] == 2

    sql(f"INSERT INTO MockExclusiveRewards VALUES ('{shield}','OtherQuest')")
    failure = dict(success=False, errorCode='INTERNAL_ERROR', message='Could not complete the request.')
    assert request(refs, 500) == failure
    sql("DELETE FROM MockExclusiveRewards")
    assert request(refs)['exclusiveQuestRewards'] == []
    sql("DROP TABLE MockExclusiveRewards")
    assert request(refs, 500) == failure


def check_migration(request, post, sql, quest):
    preview = 'PreviewSaveImpact'
    save = 'SaveQuestWithMigration'
    for route in (preview, save):
        request(route, 401, '{}', token=None)
        request(route, 403, '{}', token=bearer())
        request(route, 405)
        request(route, 415, '{}', 'text/plain')
        request(route, 400, '{')
        request(route+'?moderator=Fake', 400, '{}')
        request(route, 413, b'', extra={'Content-Length': str(1024*1024+1), 'Expect': '100-continue'})
        for bad in [dict(quest=[]), dict(quest=quest, expectedVersion=True),
                    dict(quest=quest, expectedVersion=3, changeComment='a'*2049)]:
            post(route, bad, 400)

    def draft(name):
        return dict(quest=dict(quest, questId=name, moderator='Fake', modifiedBy='Fake'),
                    expectedVersion=3, moderator='Fake', changeComment="Fix '雪'")

    def publication(name, policy='UpdateActive'):
        body = draft(name)
        impact = post(preview, body)
        assert impact['questId'] == name and impact['currentVersion'] == 3 and impact['proposedVersion'] == 4
        return dict(body, migrationPolicy=policy, impactToken=impact['impactToken'], requestId=str(uuid.uuid4()))

    empty = post(preview, draft('Empty'))
    assert empty['activeAttemptCount'] == empty['activeCharacterCount'] == 0
    assert empty['versions'] == empty['changes'] == empty['warnings'] == []
    blocked = post(preview, draft('Blocked'))
    assert blocked == dict(success=True, questId='Blocked', currentVersion=3, proposedVersion=4,
        activeCharacterCount=20, activeAttemptCount=20, compatibleAttemptCount=15, incompatibleAttemptCount=5,
        affectedProgressCount=7, canUpdateActive=False, canResetActive=True, impactToken=blocked['impactToken'],
        versions=[dict(questVersion=3, activeAttemptCount=15, compatible=True),
                  dict(questVersion=1, activeAttemptCount=5, compatible=False)],
        changes=[dict(questStepId=2, changeType='NewChangeKind', oldTargetId='', newTargetId='雪',
                      sourceVersion=3, affectedAttemptCount=15, canPreserveProgress=True)],
        warnings=['Older version'])
    assert blocked['canUpdateActive'] is False and blocked['canResetActive'] is True
    assert blocked['versions'][1]['compatible'] is False and blocked['changes'][0]['canPreserveProgress'] is True
    for name, status, code in [('Missing',404,'QUEST_NOT_FOUND'), ('Invalid',422,'INVALID_QUEST_STEP'),
                               ('Malformed',500,'INTERNAL_ERROR'), ('Extra',500,'INTERNAL_ERROR')]:
        assert post(preview, draft(name), status)['errorCode'] == code
    bad = publication('Blocked')
    assert post(save, bad, 409)['errorCode'] == 'MIGRATION_INCOMPATIBLE'
    for route in (preview, save):
        conflict = post(route, dict(bad, expectedVersion=2), 409)
        assert conflict['errorCode'] == 'QUEST_VERSION_CONFLICT' and conflict['expectedVersion'] == 2
    for key, values, status in [
        ('expectedVersion',[0,-1,'3',None],400),
        ('requestId',['',None,1,'0'*36,'00000000-0000-0000-0000-000000000000',bad['requestId'].replace('-','')],400),
        ('impactToken',['',None,True,'雪'*256],400),
        ('migrationPolicy',['',None,1,'updateactive','Reset'],422),
        ('changedTargetProgress',['',None,'reset','Keep',False],422)]:
        for value in values:
            post(save, dict(bad, **{key:value}), status)
    for key in ('migrationPolicy','requestId','impactToken'):
        post(save, {k:v for k,v in bad.items() if k != key}, 422 if key=='migrationPolicy' else 400)
    for policy in ('FutureAttemptsOnly','ResetActive'):
        post(save, dict(bad, migrationPolicy=policy, changedTargetProgress='Preserve'), 422)
    for code, status in [('IMPACT_CHANGED',409), ('IMPACT_TOKEN_INVALID',409), ('MIGRATION_PERMISSION_DENIED',403),
                         ('MIGRATION_POLICY_INVALID',422), ('MIGRATION_TOO_LARGE',422)]:
        assert post(save, dict(bad, impactToken=code), status)['errorCode'] == code
    assert 'private diagnostic' not in str(post(save, dict(bad, impactToken='private diagnostic'), 500))
    assert sql('SELECT COUNT(*) FROM MockPublications') == '0'

    for name, policy, counts in [('Empty','FutureAttemptsOnly',(0,0,0,0)), ('Pinned','FutureAttemptsOnly',(0,0,20,0)),
                                 ('Update','UpdateActive',(20,0,0,7)), ('Preserve','UpdateActive',(20,0,0,0)),
                                 ('Reset','ResetActive',(0,20,0,0))]:
        body = publication(name, policy)
        if name == 'Preserve':
            body['changedTargetProgress'] = 'Preserve'
        if name == 'Reset':
            body['changedTargetProgress'] = 'Reset'
        result = post(save, body)
        assert result == dict(success=True, questId=name, questVersion=4, created=False, modifiedBy='TestService',
            modifiedAt='2026-12-22T10:00:00Z', requestId=body['requestId'], migrationPolicy=policy,
            activeAttemptCount=sum(counts[:3]), updatedAttemptCount=counts[0], resetAttemptCount=counts[1],
            unchangedAttemptCount=counts[2], resetObjectiveCount=counts[3])
        assert result['created'] is False and post(save, body) == result
        other = 'UpdateActive' if policy != 'UpdateActive' else 'ResetActive'
        assert post(save, dict(body, migrationPolicy=other, changedTargetProgress='Reset'), 409)['errorCode'] == 'REQUEST_ID_CONFLICT'

    # Preview binds the complete draft. Inspect the migration double's SQL input
    # because the publication response only contains metadata and counts.
    for name, image in [('Banner', 'T_QuestX_MS_Litter'), ('NoBanner', '')]:
        body = draft(name)
        body['quest']['questImageId'] = image
        impact = post(preview, body)
        publication_body = dict(body, migrationPolicy='FutureAttemptsOnly',
                                requestId=str(uuid.uuid4()), impactToken=impact['impactToken'])
        changed = dict(publication_body, quest=dict(body['quest'], questImageId='Other'))
        assert post(save, changed, 409)['errorCode'] == 'IMPACT_TOKEN_INVALID'
        post(save, publication_body)
        stored = sql("SELECT JSON_EXTRACT(Payload,'$[0].questImageId') FROM MockPublications "
                     f"WHERE QuestId='{name}'")
        assert json.loads(stored) == image

    # Simulate a receipt written under a different configured service actor.
    prior = publication('OtherModerator')
    post(save, prior)
    sql("UPDATE MockPublications SET Payload=JSON_SET(Payload,'$[2]','OtherService') WHERE QuestId='OtherModerator'")
    assert post(save, prior, 409)['errorCode'] == 'REQUEST_ID_CONFLICT'

    same = publication('Concurrent')
    with ThreadPoolExecutor(max_workers=2) as pool:
        a, b = pool.map(lambda body: post(save, body), [same, same])
        assert a == b
        race = publication('Race')
        replies = list(pool.map(lambda body: post(save, body, (200,409)),
                                [race, dict(race, requestId=str(uuid.uuid4()))]))
        assert sorted(r.get('errorCode','OK') for r in replies) == ['OK','QUEST_VERSION_CONFLICT']
    timeout = publication('Timeout')
    assert post(save, timeout, 503)['errorCode'] == 'DATABASE_UNAVAILABLE'
    assert sql("SELECT Calls FROM MockPublications WHERE QuestId='Timeout'") == '1'
    assert post(save, timeout)['requestId'] == timeout['requestId']
    assert sql("SELECT Calls FROM MockPublications WHERE QuestId='Timeout'") == '2'


def fixture_bytes(path):
    if path.name != 'MySQLCreateQuests.sql':
        return path.read_bytes()
    # Mock the extended result sets only when loading the older SQL snapshot into private MySQL.
    snapshot = path.read_text().replace('CREATE PROCEDURE sp_QuestAdminValidate(',
                                         'CREATE PROCEDURE MockSnapshotValidate(')
    snapshot = snapshot.replace(' AS StepCount\n', ' AS StepCount,q.QuestType\n')
    snapshot = snapshot.replace('v.QuestVersion,q.IsEnabled\nFROM Quests q JOIN QuestVersions',
                                'v.QuestVersion,q.IsEnabled,v.QuestType\nFROM Quests q JOIN QuestVersions')
    snapshot = snapshot.replace('QuestVersion,IsEnabled\n    FROM QuestAdminTreeQuests',
                                'QuestVersion,IsEnabled,QuestType\n    FROM QuestAdminTreeQuests')
    return snapshot.encode()


def run(sock):
    # CREATE DATABASE deliberately fails if this schema already exists.
    mysql = ['mysql', '--no-defaults', '-uroot', '-S', str(sock)]
    password = secrets.token_hex(24)
    subprocess.run(mysql, input=f"""CREATE DATABASE test_quest_x_admin;
        CREATE USER 'qx_http'@'localhost' IDENTIFIED BY '{password}';
        GRANT EXECUTE ON test_quest_x_admin.* TO 'qx_http'@'localhost';
        SET GLOBAL time_zone='+05:00';""", text=True, check=True)
    for path in [ROOT / 'SQLLookup/MySQLCreateFactions.sql', ROOT / 'SQLLookup/MySQLCreateQuests.sql',
                 FIXTURE, ROOT / 'tests/fixtures/quest_x_acquisition_mock.sql',
                 ROOT / 'tests/fixtures/quest_x_migration_mock.sql', ROOT / 'tests/fixtures/mob_loot_overview.sql']:
        subprocess.run(mysql + ['test_quest_x_admin'], input=fixture_bytes(path), check=True,
                       stdout=subprocess.DEVNULL)
    subprocess.run(mysql, input=b"GRANT SELECT ON test_quest_x_admin.Timeline TO 'qx_http'@'localhost';",
                   check=True)
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]
    env = dict(os.environ, DARA_DB_URI='unix://' + str(sock), DARA_DB_NAME='test_quest_x_admin',
               DARA_DB_USER='qx_http', DARA_DB_PASSWORD=password, DARA_DB_WORKERS='2', DARA_QUEST_ADMIN_ACTOR='TestService',
               DARA_API_JWT_SECRET=SECRET, DARA_API_PORT=str(port))
    with process([sys.argv[1]], env=env) as server:
        for _ in range(100):
            if server.poll() is not None:
                raise RuntimeError('API exited')
            try:
                with socket.create_connection(('127.0.0.1', port)):
                    break
            except OSError:
                time.sleep(.05)
        def sql(statement):
            return subprocess.check_output(mysql + ['-BN', 'test_quest_x_admin', '-e', statement],
                                           text=True).strip()
        check(port, sql)


def private_mysql(run):
    with tempfile.TemporaryDirectory() as tmp:
        sock = Path(tmp) / 'mysql.sock'
        base = ['mysqld', '--no-defaults', '--datadir=' + tmp + '/data']
        subprocess.run(base + ['--initialize-insecure'], check=True)
        with process(base + ['--socket=' + str(sock), '--skip-networking', '--mysqlx=OFF',
                             '--pid-file=' + tmp + '/mysql.pid', '--log-error=' + tmp + '/mysql.log']) as db:
            for _ in range(300):
                if db.poll() is not None:
                    raise RuntimeError('MySQL exited')
                if sock.exists() and subprocess.run(['mysqladmin', '--no-defaults', '-uroot',
                                                     '-S', str(sock), 'ping']).returncode == 0:
                    break
                time.sleep(.1)
            else:
                raise RuntimeError('MySQL startup timeout')
            run(sock)


if __name__ == '__main__':
    private_mysql(run)
