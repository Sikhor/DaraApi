# DaraApi

HTTP API starter for Dara Empire, an Unreal Engine multiplayer game. The initial
endpoint lets an Unreal client or game server check whether the API is reachable.

## Local development

Requires Python 3.10 or later and Make. Python dependencies are all in the
standard library.

```sh
make test
make run
```

The development server listens on `127.0.0.1:8080`. Set `HOST` or `PORT` on
the Make command line to change the bind address or port.

```sh
curl -i http://127.0.0.1:8080/health
```

| Request | Status | Response |
| --- | --- | --- |
| `GET /health` | 200 | `{"status":"ok"}` |
| `HEAD /health` | 200 | Empty body |
| Other method on `/health` | 405 | `{"error":"method_not_allowed"}` |
| Unknown path | 404 | `{"error":"not_found"}` for requests other than HEAD |

In Unreal, use the HTTP module to send a `GET` request to the health URL and
check for HTTP 200. If Unreal runs on another machine, use a bind address and URL
reachable from that machine. The development server is intended for local use.
The WSGI entry point is `dara_api.app:application`.

## GitHub

The expected SSH remote is `git@github.com:sikhor/DaraApi.git`. To create the
repository as private and push the initial commit, run from this directory:

```sh
gh auth login --hostname github.com --git-protocol ssh
gh repo create sikhor/DaraApi --private
git push -u origin main
```

If the repository already exists, run only the push after authenticating.
