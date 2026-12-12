"""Run the local development server."""

import argparse
from wsgiref.simple_server import make_server

from dara_api.app import application


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8080)
    args = parser.parse_args()

    with make_server(args.host, args.port, application) as server:
        print(f"DaraApi listening on http://{args.host}:{server.server_port}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
