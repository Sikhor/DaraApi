import json
import unittest
from wsgiref.util import setup_testing_defaults
from wsgiref.validate import validator

from dara_api.app import application


class ApiTests(unittest.TestCase):
    def request(self, method, path):
        environ = {}
        setup_testing_defaults(environ)
        environ.update(REQUEST_METHOD=method, PATH_INFO=path, QUERY_STRING="")
        response = {}

        def start_response(status, headers, exc_info=None):
            response.update(status=status, headers=dict(headers))

        result = validator(application)(environ, start_response)
        try:
            response["body"] = b"".join(result)
        finally:
            result.close()
        return response

    def test_health(self):
        response = self.request("GET", "/health")
        self.assertEqual(response["status"], "200 OK")
        self.assertEqual(response["headers"]["Content-Type"], "application/json")
        self.assertEqual(json.loads(response["body"]), {"status": "ok"})

    def test_head(self):
        response = self.request("HEAD", "/health")
        self.assertEqual(response["status"], "200 OK")
        self.assertEqual(response["body"], b"")
        self.assertEqual(
            response["headers"]["Content-Length"],
            self.request("GET", "/health")["headers"]["Content-Length"],
        )

    def test_unknown_route(self):
        response = self.request("GET", "/unknown")
        self.assertEqual(response["status"], "404 Not Found")
        self.assertEqual(json.loads(response["body"]), {"error": "not_found"})

    def test_unsupported_method(self):
        response = self.request("POST", "/health")
        self.assertEqual(response["status"], "405 Method Not Allowed")
        self.assertEqual(response["headers"]["Allow"], "GET, HEAD")
