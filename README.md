# DaraApi

C++17 REST service for the Dara Empire Unreal multiplayer game server. The
service exposes process health, MySQL readiness, and recent loot over HTTP.

## Build and run

Install a C++17 compiler, CMake 3.16 or later, Make, Boost 1.70 or later, and
MySQL Connector/C++ with the JDBC API. On Ubuntu, the corresponding packages
include `build-essential`, `cmake`, `libboost-dev`, and `libmysqlcppconn-dev`.

Set these environment variables through your shell or service manager.

| Variable | Purpose | Default |
| --- | --- | --- |
| `DARA_API_HOST` | HTTP bind address | `127.0.0.1` |
| `DARA_API_PORT` | HTTP port | `8080` |
| `DARA_DB_URI` | MySQL Connector/C++ address | `tcp://127.0.0.1:3306` |
| `DARA_DB_NAME` | Existing game database name | Required |
| `DARA_DB_USER` | MySQL service account | Required |
| `DARA_DB_PASSWORD` | MySQL service account password | Required |

Keep the password in your local environment or secret manager. Use a dedicated
MySQL account with access to the game database. Run the starter on loopback or
behind an authenticated reverse proxy on a private network. Keep the MySQL
connection on a trusted network or use a secure tunnel.

```sh
make build
make run
```

## REST endpoints

| Request | Status | JSON body |
| --- | --- | --- |
| `GET /health` | 200 | `{"status":"ok"}` |
| `GET /ready` with MySQL available | 200 | `{"status":"ok"}` |
| `GET /ready` if MySQL connection or query fails | 503 | `{"status":"database_unavailable"}` |
| `GET /loot/latest` | 200 | `{"rows":[...]}` |
| `GET /loot/latest` if MySQL connection or query fails | 503 | `{"error":"database_query_failed"}` |
| Unsupported method on a known route | 405 | `{"error":"method_not_allowed"}` |
| Unknown route | 404 | `{"error":"not_found"}` |

`HEAD` returns the corresponding status and headers with an empty body.
`/ready` opens a connection to the configured database and runs `SELECT 1`.
`/loot/latest` runs this fixed, read-only query:

```sql
SELECT * FROM `Lootinfo` ORDER BY `Storetime` DESC LIMIT 10;
```

The MySQL account needs `SELECT` on `Lootinfo`. The table name must match
the spelling in MySQL. Each row is a JSON object keyed by column name.
Values are strings, with SQL NULL represented by JSON null and binary
values represented as hexadecimal strings prefixed with `0x`.

Server output uses UTC timestamps. MySQL logs identify the operation,
connection or query stage, elapsed time, and, for failures, the numeric
MySQL error and SQLSTATE. Error lines contain `ERROR:`.

```sh
curl -i http://127.0.0.1:8080/health
curl -i http://127.0.0.1:8080/ready
curl -i http://127.0.0.1:8080/loot/latest
```

## GitHub

The expected SSH remote is `git@github.com:sikhor/DaraApi.git`. To create the
repository as private and push the initial commit, run from this directory:

```sh
gh auth login --hostname github.com --git-protocol ssh
gh repo create sikhor/DaraApi --private
git push -u origin main
```

If the repository already exists, run only the push after authenticating.
