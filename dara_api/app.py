"""DaraApi WSGI application."""

import json


def application(environ, start_response):
    headers = [("Content-Type", "application/json")]
    if environ["PATH_INFO"] != "/health":
        status = "404 Not Found"
        payload = {"error": "not_found"}
    elif environ["REQUEST_METHOD"] not in ("GET", "HEAD"):
        status = "405 Method Not Allowed"
        headers.append(("Allow", "GET, HEAD"))
        payload = {"error": "method_not_allowed"}
    else:
        status = "200 OK"
        payload = {"status": "ok"}

    body = json.dumps(payload).encode("utf-8")
    headers.append(("Content-Length", str(len(body))))
    start_response(status, headers)
    return [] if environ["REQUEST_METHOD"] == "HEAD" else [body]
