"""Exercise the API on a disposable MySQL server with a procedure test double."""
from contextlib import closing
from concurrent.futures import ThreadPoolExecutor
import http.client
import json
import os
import secrets
import socket
import subprocess
import sys
import time

from test_quest_x_admin import ROOT, SECRET, bearer, private_mysql, process

PATH = '/api/QuestXAdmin/AdminSyncMobCatalog'
ADMIN = bearer(roles=['quest_admin'])
ROW = dict(MobId='001_Spider', MobName="É蜘蛛 🕷 ' \" \\", ClassName='Small Spider',
           BlueprintClass='000MyMobBP_C', SkeletalMesh='Sk_SpiderBug1', Bloodline='Insect',
           Alliance='Mob', Voice='Spider', MobLevel=1, Difficulty='SingleMob', WeaponMain='',
           WeaponOff='', LegacyLootMinRoll=1000, QuestItemId='', IsAggressive=True)


def snapshot(*rows):
    return dict(version=1, asset='/Game/AASikhor/Character/Mob/DaraMobDataTable',
                count=len(rows), rows=rows)


def run(sock):
    mysql = ['mysql', '--no-defaults', '-uroot', '-S', str(sock), '-BN']
    password = secrets.token_hex(24)
    subprocess.run(mysql, input=f"""CREATE DATABASE test_mobs;
        CREATE USER 'editor'@'localhost' IDENTIFIED BY '{password}';
        USE test_mobs;
        {(ROOT / 'tests/fixtures/mob_catalog.sql').read_text()}
        GRANT EXECUTE ON PROCEDURE test_mobs.sp_ImportMobCatalog TO 'editor'@'localhost';
        GRANT SELECT (MobId, MobName, ClassName, BlueprintClass, SkeletalMesh, Bloodline,
                      Alliance, Voice, Difficulty, WeaponMain, WeaponOff, QuestItemId)
            ON test_mobs.MobCatalog TO 'editor'@'localhost';""", text=True, check=True)

    def sql(query):
        return subprocess.check_output(mysql + ['test_mobs', '-e', query], text=True).strip()

    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]

    def request(data, status=200, token=ADMIN, proto='https', method='POST', media='application/json'):
        headers = {'Content-Type': media}
        if proto:
            headers['X-Forwarded-Proto'] = proto
        if token:
            headers['Authorization'] = token
        body = data if isinstance(data, bytes) else json.dumps(data, ensure_ascii=False).encode()
        with closing(http.client.HTTPConnection('127.0.0.1', port, timeout=8)) as conn:
            conn.request(method, PATH, body, headers)
            response = conn.getresponse()
            result = json.loads(response.read())
            assert response.status == status, (response.status, result)
            assert response.getheader('Cache-Control') == 'no-store'
            if status == 401:
                assert response.getheader('WWW-Authenticate') == 'Bearer'
            if status == 405:
                assert response.getheader('Allow') == 'POST'
            assert result['success'] == (status == 200)
            if status != 200:
                assert set(result) == {'success', 'errorCode', 'message'}
            return result

    def environment(workers):
        env = dict(os.environ, DARA_DB_URI='unix://' + str(sock), DARA_DB_NAME='test_mobs',
                   DARA_DB_USER='editor', DARA_DB_PASSWORD=password, DARA_DB_WORKERS=str(workers),
                   DARA_API_JWT_SECRET=SECRET, DARA_API_PORT=str(port),
                   DARA_MOB_MAX_ROWS='500', DARA_MOB_MAX_MIB='2')
        return env

    def start(workers):
        return process([sys.argv[1]], env=environment(workers))

    check = subprocess.run([sys.argv[1], 'CheckMobGrants'], env=environment(1),
                           capture_output=True, text=True, check=True, timeout=10)
    assert password not in check.stdout + check.stderr
    assert SECRET not in check.stdout + check.stderr
    report = json.loads(check.stdout)
    session, = report['session']
    assert report['configuredDatabase'] == session['selectedDatabase'] == 'test_mobs'
    assert session['effectiveAccount'] == 'editor@localhost'
    assert session['loginIdentity'].startswith('editor@')
    assert session['activeRoles'] == 'NONE'
    assert any('sp_importmobcatalog' in grant.lower() for grant in report['grants'])

    def ready():
        for _ in range(100):
            try:
                with socket.create_connection(('127.0.0.1', port)):
                    return
            except OSError:
                time.sleep(.05)
        raise RuntimeError('API startup timeout')

    one = snapshot(ROW)
    second = dict(ROW, MobId='002')
    two = snapshot(ROW, second)
    changed = snapshot(dict(ROW, MobLevel=2), second)
    with start(1):
        ready()
        request(one, 401, token=None)
        request(one, 403, token=bearer())
        request(one, 403, token=bearer(roles=['mob_admin']))
        request(one, 403, proto=None)
        request(one, 403, proto='http')
        request(one, 405, method='GET')
        request(one, 415, media='application/json; charset=latin1')
        request(b'{', 400)
        request(b'{"bad":"\xff"}', 400)
        for override in [dict(count=2), dict(asset='wrong'), dict(version=2), dict(count=True)]:
            request(dict(one, **override), 400)
        request(snapshot(), 422)
        request(snapshot(*([ROW] * 501)), 413)
        with closing(http.client.HTTPConnection("127.0.0.1", port, timeout=5)) as conn:
            conn.request("POST", PATH, headers={
                "Content-Length": "2097153", "Authorization": ADMIN, "X-Forwarded-Proto": "https"})
            oversized = conn.getresponse()
            assert oversized.status == 413 and json.loads(oversized.read())["errorCode"] == "PAYLOAD_TOO_LARGE"
        for key in ROW:
            request(snapshot({k: v for k, v in ROW.items() if k != key}), 422)
        for override in [dict(MobId=' '), dict(MobName=''), dict(MobLevel=True),
                         dict(IsAggressive=1), dict(Difficulty='singlemob'), dict(Voice='猫'*101)]:
            request(snapshot(dict(ROW, **override)), 422)
        for key in [ROW['MobId'], '001_spíder']:
            request(snapshot(ROW, dict(ROW, MobId=key)), 409)
        assert sql('SELECT COUNT(*) FROM History') == '0'
        for batch, (data, added, updated) in enumerate([(one, 1, 0), (one, 0, 0),
                                                       (two, 1, 0), (changed, 0, 1)], 1):
            result = request(data)
            assert result == dict(success=True, importBatchId=batch, total=data['count'], added=added,
                                  changed=updated, unchanged=data['count']-added-updated, retired=0)
        assert sql('SELECT COUNT(DISTINCT worker) FROM History') == '1'
        assert sql("SELECT HEX(snapshot->>'$.rows[0].MobName') FROM History WHERE id=1") == ROW['MobName'].encode().hex().upper()
        assert request(one, 409)['errorCode'] == 'MOB_RETIREMENT_REQUIRED'
        request(snapshot(dict(ROW, Voice='no_stats'), second), 500)
        request(changed)
        request(dict(changed, padding='x'*1100000))
    with start(2), ThreadPoolExecutor(2) as pool:
        ready()
        pending = pool.submit(request, snapshot(dict(ROW, Voice='slow'), second))
        for _ in range(50):
            if sql("SELECT IS_USED_LOCK('fixture_import') IS NOT NULL") == '1':
                break
            time.sleep(.01)
        assert request(changed, 409)['errorCode'] == 'MOB_IMPORT_BUSY'
        assert pending.result()['changed'] == 1
        more = [dict(ROW, MobId=str(i)) for i in range(440)]
        full = request(snapshot(ROW, second, *more))
        assert full == dict(success=True, importBatchId=9, total=442, added=440,
                            changed=1, unchanged=1, retired=0)
        for voice in ['ambiguous', 'bad_counts']:
            failure = request(snapshot(dict(ROW, Voice=voice), second, *more), 500)
            assert failure['errorCode'] == 'IMPORT_FAILED'
            assert 'RowCountImported' not in failure['message']
        assert request(snapshot(ROW, second, *more))['unchanged'] == 441


if __name__ == '__main__':
    private_mysql(run)
