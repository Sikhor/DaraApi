#!/usr/bin/env python3
"""Measure DaraApi POST requests using concurrent curl clients."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
import math
import os
import shutil
import statistics
import subprocess
import time


def positive_integer(value):
    number = int(value)
    if number < 1:
        raise argparse.ArgumentTypeError("must be at least 1")
    return number


def request(url, payload, timeout):
    result = subprocess.run(
        [
            "curl", "--disable", "--proto", "=https", "--silent", "--show-error",
            "--output", "/dev/null", "--write-out", "%{http_code} %{time_total}",
            "--max-time", str(timeout), "--request", "POST",
            "--header", "Content-Type: application/json",
            "--header", "@-", "--data-raw", payload, "--url", url,
        ],
        input=("Authorization: Bearer " + os.environ["DARA_API_TOKEN"] + "\n").encode(),
        capture_output=True,
        check=False,
    )
    fields = result.stdout.decode("ascii").split()
    if result.returncode:
        return f"curl error {result.returncode}", None
    status, elapsed = fields
    return status, float(elapsed) * 1000


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base-url", default="https://gameinfo.daraempire.com/api/v001/daraapi")
    parser.add_argument("--path", default="/QuestGetOpen", help="HTTP path, beginning with /")
    parser.add_argument(
        "--data", action="append", metavar="JSON",
        help="POST body. Supply once for all clients or once per client. "
             "Defaults to the MeRobot quest request.",
    )
    parser.add_argument("--users", type=positive_integer, default=10,
                        help="number of concurrent clients (default: 10)")
    parser.add_argument("--requests", type=positive_integer, default=10,
                        help="requests per client (default: 10)")
    parser.add_argument("--timeout", type=positive_integer, default=10,
                        help="timeout per request in seconds (default: 10)")
    args = parser.parse_args()
    if not os.environ.get("DARA_API_TOKEN"):
        parser.error("set DARA_API_TOKEN to the issued player JWT")
    if shutil.which("curl") is None:
        parser.error("curl is required")
    if not args.path.startswith("/") or args.path.startswith("//"):
        parser.error("--path must start with a single /")
    payloads = args.data or ['{"charName":"MeRobot"}']
    if len(payloads) not in (1, args.users):
        parser.error("provide one --data value or exactly one per user")
    for payload in payloads:
        try:
            json.loads(payload)
        except ValueError:
            parser.error("--data must contain valid JSON")
    if len(payloads) == 1:
        payloads *= args.users

    url = args.base_url.rstrip("/") + args.path
    total = args.users * args.requests
    print(f"POST {url} | {args.users} clients × {args.requests} requests", flush=True)

    def run_client(payload):
        return [request(url, payload, args.timeout) for _ in range(args.requests)]

    started = time.monotonic()
    with ThreadPoolExecutor(max_workers=args.users) as pool:
        results = [sample for client in pool.map(run_client, payloads) for sample in client]
    wall_time = time.monotonic() - started

    statuses = Counter(status for status, _ in results)
    latencies = sorted(
        elapsed for status, elapsed in results
        if status.startswith("2") and elapsed is not None
    )
    print(f"Passed {len(latencies)}/{total} | wall {wall_time:.2f} s | "
          f"{total / wall_time:.1f} attempts/s")
    print("Results: " + ", ".join(f"{status}={count}" for status, count in sorted(statuses.items())))
    if latencies:
        p95 = latencies[math.ceil(0.95 * len(latencies)) - 1]
        print("Successful request latency (ms): "
              f"min {latencies[0]:.1f}, median {statistics.median(latencies):.1f}, "
              f"mean {statistics.mean(latencies):.1f}, p95 {p95:.1f}, max {latencies[-1]:.1f}")
    return 0 if len(latencies) == total else 1


if __name__ == "__main__":
    raise SystemExit(main())
