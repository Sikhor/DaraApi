"""Exercise both Data Sync routes against a fresh, socket-only MySQL instance."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing, contextmanager
import http.client
import json
import os
import secrets
import socket
import subprocess
import sys
import time

from test_quest_x_admin import ROOT, SECRET, PREFIX, bearer, private_mysql, process

STATUS = PREFIX + 'GetLootSystemStatus'
REFRESH = PREFIX + 'AdminRefreshLootSystem'
ADMIN = bearer(roles=['quest_admin'], characterName='Editor')
CURRENT = dict(success=True, catalogChanged=False, profilesChanged=False, itemsChanged=False,
               refreshRequired=False, runId=4, issueCount=495, activeMobs=442, readyMobs=288,
               poolEntries=1871)


def run(sock):
    mysql = ['mysql', '--no-defaults', '-uroot', '-S', str(sock), '-BN']
    password = secrets.token_hex(24)
    subprocess.run(mysql, input=f"""CREATE DATABASE test_loot;
        USE test_loot;
        {(ROOT / 'tests/fixtures/loot_system.sql').read_text()}
        CREATE USER 'loot_test'@'localhost' IDENTIFIED BY '{password}';
        GRANT EXECUTE ON PROCEDURE test_loot.sp_GetLootSystemStatus TO 'loot_test'@'localhost';
        GRANT EXECUTE ON PROCEDURE test_loot.sp_RefreshLootSystem TO 'loot_test'@'localhost';
        SET GLOBAL init_connect='SET SESSION sql_safe_updates=1';""", text=True, check=True)

    def calls():
        query = """SELECT COALESCE(SUM(COUNT_STAR),0)
                   FROM performance_schema.events_statements_summary_by_program
                   WHERE OBJECT_SCHEMA='test_loot' AND LOWER(OBJECT_NAME)='sp_refreshlootsystem'"""
        return int(subprocess.check_output(mysql + ['-e', query]))

    @contextmanager
    def scenario(name):
        with process(mysql + ['--unbuffered'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                     text=True) as control:
            control.stdin.write(f"SELECT GET_LOCK('{name}',0);\n")
            control.stdin.flush()
            assert control.stdout.readline().strip() == '1'
            try:
                yield
            finally:
                control.stdin.write(f"SELECT RELEASE_LOCK('{name}');\n")
                control.stdin.flush()
                assert control.stdout.readline().strip() == '1'

    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]
    env = dict(os.environ, DARA_DB_URI='unix://' + str(sock), DARA_DB_NAME='test_loot',
               DARA_DB_USER='loot_test', DARA_DB_PASSWORD=password, DARA_DB_WORKERS='2',
               DARA_API_JWT_SECRET=SECRET, DARA_API_PORT=str(port))

    def request(path, status=200, token=ADMIN, method=None, body=None, proto='https'):
        refresh = path.startswith(REFRESH)
        method = method or ('POST' if refresh else 'GET')
        if body is None and method == 'POST':
            body = '{}'
        headers = {'Content-Type': 'application/json', 'X-Forwarded-Proto': proto}
        if token:
            headers['Authorization'] = token
        with closing(http.client.HTTPConnection('127.0.0.1', port, timeout=35 if refresh else 20)) as conn:
            conn.request(method, path, body, headers)
            reply = conn.getresponse()
            data = json.loads(reply.read())
            assert reply.status == status, (path, reply.status, data)
            assert reply.getheader('Cache-Control') == 'no-store'
            if status == 405:
                assert reply.getheader('Allow') == ('POST' if refresh else 'GET')
            if status == 200:
                assert data.keys() == CURRENT.keys()
                assert all(type(data[k]) is type(v) for k, v in CURRENT.items())
            else:
                assert set(data) == {'success', 'errorCode', 'message'} and data['success'] is False
                assert 'private database detail' not in data['message']
            return data

    with process([sys.argv[1]], env=env):
        for _ in range(100):
            try:
                with socket.create_connection(('127.0.0.1', port)):
                    break
            except OSError:
                time.sleep(.05)
        for path in (STATUS, REFRESH):
            request(path, 401, token=None)
            request(path, 403, token=bearer())
            request(path + '?unexpected=1', 400)
        request(REFRESH, 405, method='GET')
        request(REFRESH, 405, method='PUT', body='{}')
        request(STATUS, 405, method='POST')
        request(REFRESH, 403, proto='http')
        for body in ['', '[]', 'null', '{', '{"force":true}', '{}{}']:
            request(REFRESH, 400, body=body)
        assert request(STATUS) == CURRENT
        with scenario('changed'):
            assert request(STATUS) == dict(CURRENT, runId=0, catalogChanged=True, itemsChanged=True,
                                           refreshRequired=True)
        assert calls() == 0
        assert request(REFRESH, body=' { } ') == CURRENT
        assert calls() == 1
        with scenario('catalog_busy'):
            for path in (STATUS, REFRESH):
                assert request(path, 409)['errorCode'] == 'CATALOG_BUSY'
        assert calls() == 2
        for reason in ['empty', 'multiple', 'missing', 'flag', 'negative', 'null_count', 'internal']:
            count = calls()
            with scenario(reason):
                request(STATUS, 500)
                result = request(REFRESH, 500)
                assert result['errorCode'] == 'LOOT_REFRESH_OUTCOME_UNKNOWN'
                assert 'GetLootSystemStatus' in result['message']
            assert calls() == count + 1
        assert request(STATUS) == CURRENT

        # Real driver timeouts. Wait for the isolated procedures to finish so
        # performance_schema counts even work that outlived its HTTP response.
        count = calls()
        with scenario('timeout'), ThreadPoolExecutor(2) as pool:
            start = time.monotonic()
            slow_refresh = pool.submit(request, REFRESH, 504)
            assert request(STATUS, 504)['errorCode'] == 'LOOT_STATUS_TIMEOUT'
            assert 14 <= time.monotonic() - start < 20
            timeout = slow_refresh.result()
            assert 29 <= time.monotonic() - start < 35
            assert timeout['errorCode'] == 'LOOT_REFRESH_OUTCOME_UNKNOWN'
            assert 'before retrying' in timeout['message']
        for _ in range(80):
            if calls() > count:
                break
            time.sleep(.1)
        assert request(STATUS) == CURRENT
        assert calls() == count + 1


if __name__ == '__main__':
    private_mysql(run)
