"""Run against a fresh, private MySQL instance. Never reads the game's configuration."""
import http.client
import json
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import tempfile
import time
from contextlib import contextmanager

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = ROOT / 'tests/fixtures/quest_x_admin_3a.sql'
PREFIX = '/api/QuestXAdmin/'


@contextmanager
def process(command, **kwargs):
    child = subprocess.Popen(command, **kwargs)
    try:
        yield child
    finally:
        child.terminate()
        child.wait(timeout=30)


def check(port):
    def request(path, status=200, body=None):
        conn = http.client.HTTPConnection('127.0.0.1', port, timeout=6)
        admin = not path.startswith('/')
        conn.request('POST' if body else 'GET', PREFIX + path if admin else path, body)
        response = conn.getresponse()
        data = json.loads(response.read())
        assert response.status == status, (path, response.status, data)
        if admin:
            assert response.getheader('Cache-Control') == 'no-store'
            assert data['success'] is (status == 200)
        return data

    assert request('/health') == {'status': 'ok'}
    assert request('GetQuests', 405, '{}')['errorCode'] == 'METHOD_NOT_ALLOWED'
    for invalid in ['page=0', 'pageSize=0', 'pageSize=201', 'enabled=2', 'page=1&page=2']:
        request('GetQuests?' + invalid, 400)
    request('GetQuest', 400)
    assert request('GetQuest?questId=missing', 404)['errorCode'] == 'QUEST_NOT_FOUND'
    listing = request('GetQuests')
    assert (listing['total'], listing['page'], listing['pageSize']) == (2, 1, 50)
    assert len(request('GetQuests?pageSize=1')['quests']) == 1
    empty = request('GetQuests?page=3&pageSize=1')
    assert empty['total'] == 2 and empty['quests'] == []
    for query in ['search=Repair', 'search=__TEST_J', 'zoneId=Station', 'questGiver=Bob',
                  'category=Story', 'enabled=false', 'zoneId=Station&enabled=false']:
        page = request('GetQuests?' + query)
        item, = page['quests']
        assert page['total'] == 1 and item['questId'] == '__TEST_J'
        assert item['stepCount'] == 2 and item['isEnabled'] is False and 'steps' not in item
    assert request('GetQuests?enabled=true')['quests'][0]['questId'] == 'Second'
    assert request('GetQuests?search=%27')['total'] == 0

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
        assert any(f['factionId'] == 'Old' and f['isActive'] is False for f in refs['factions'])
        assert any(t['timelineId'] == 'Command Center' for t in refs['timelines'])
        assert 'Weekly' in refs['repeatTypes'] and 'FactionMaximum' in refs['requirementTypes']
        assert request('/ready') == {'status': 'ok'}
        assert request('/QuestGetOpen', body='{"charName":"Nobody"}') == {'rows': []}


def run(sock):
    # CREATE DATABASE deliberately fails if this schema already exists.
    mysql = ['mysql', '--no-defaults', '-uroot', '-S', str(sock)]
    password = secrets.token_hex(24)
    subprocess.run(mysql, input=f"""CREATE DATABASE test_quest_x_admin;
        CREATE USER 'qx_http'@'localhost' IDENTIFIED BY '{password}';
        GRANT EXECUTE ON test_quest_x_admin.* TO 'qx_http'@'localhost';
        SET GLOBAL time_zone='+05:00';""", text=True, check=True)
    for path in [ROOT / 'SQLLookup/MySQLCreateFactions.sql', ROOT / 'SQLLookup/MySQLCreateQuests.sql', FIXTURE]:
        subprocess.run(mysql + ['test_quest_x_admin'], input=path.read_bytes(), check=True,
                       stdout=subprocess.DEVNULL)
    subprocess.run(mysql, input=b"GRANT SELECT ON test_quest_x_admin.Timeline TO 'qx_http'@'localhost';",
                   check=True)
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]
    env = dict(os.environ, DARA_DB_URI='unix://' + str(sock), DARA_DB_NAME='test_quest_x_admin',
               DARA_DB_USER='qx_http', DARA_DB_PASSWORD=password, DARA_DB_WORKERS='1',
               DARA_API_HOST='127.0.0.1', DARA_API_PORT=str(port))
    with process([sys.argv[1]], env=env) as server:
        for _ in range(100):
            if server.poll() is not None:
                raise RuntimeError('API exited')
            try:
                with socket.create_connection(('127.0.0.1', port)):
                    break
            except OSError:
                time.sleep(.05)
        check(port)


if __name__ == '__main__':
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
