"""Receive and store samples from the STM32 environmental monitor."""

import argparse
from contextlib import closing
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import math
from pathlib import Path
import sqlite3
from urllib.parse import parse_qs, urlsplit


DASHBOARD_PATH = Path(__file__).resolve().with_name("environment_dashboard.html")
READING_FIELDS = ("temperature_c", "humidity_rh", "pressure_hpa")


class ReadingServer(ThreadingHTTPServer):
    def __init__(self, address, handler, database_path):
        self.database_path = database_path
        with closing(sqlite3.connect(self.database_path)) as database, database:
            database.execute(
                "CREATE TABLE IF NOT EXISTS readings ("
                "id INTEGER PRIMARY KEY, payload TEXT NOT NULL)"
            )
        super().__init__(address, handler)

    def save_reading(self, payload):
        with closing(sqlite3.connect(self.database_path, timeout=3)) as database, database:
            database.execute("INSERT INTO readings (payload) VALUES (?)", (payload,))

    def recent_readings(self, limit):
        with closing(sqlite3.connect(self.database_path, timeout=3)) as database:
            rows = database.execute(
                "SELECT payload FROM readings ORDER BY id DESC LIMIT ?", (limit,)
            ).fetchall()
        return [json.loads(payload) for (payload,) in rows]


class ReadingHandler(BaseHTTPRequestHandler):
    timeout = 5

    def send_json(self, status, payload):
        body = json.dumps(payload, separators=(",", ":")).encode("utf-8")
        self.send_content(status, "application/json; charset=utf-8", body)

    def send_content(self, status, content_type, body):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        url = urlsplit(self.path)
        path = url.path
        if path == "/":
            try:
                page = DASHBOARD_PATH.read_bytes()
            except OSError as exc:
                self.log_error("Could not read the dashboard: %s", exc)
                self.send_json(503, {"error": "environment_dashboard.html unavailable"})
                return
            self.send_content(200, "text/html; charset=utf-8", page)
            return

        if path not in ("/latest", "/history"):
            self.send_json(404, {"error": "use GET /, /latest or /history"})
            return

        limit = 1
        if path == "/history":
            try:
                limit = int(parse_qs(url.query, keep_blank_values=True).get("limit", ["20"])[0])
                if not 1 <= limit <= 120:
                    raise ValueError
            except ValueError:
                self.send_json(400, {"error": "limit must be an integer from 1 to 120"})
                return

        try:
            readings = self.server.recent_readings(limit)
        except sqlite3.Error as exc:
            self.log_error("Could not read the database: %s", exc)
            self.send_json(503, {"error": "database unavailable"})
            return

        if path == "/latest":
            self.send_json(200, {"latest": readings[0] if readings else None})
        else:
            self.send_json(200, {"readings": readings})

    def do_POST(self):
        if urlsplit(self.path).path != "/readings":
            self.send_json(404, {"error": "use POST /readings"})
            return
        if self.headers.get_content_type() != "application/json":
            self.send_json(415, {"error": "expected application/json"})
            return
        try:
            length = int(self.headers["Content-Length"])
        except (TypeError, ValueError):
            self.send_json(400, {"error": "invalid Content-Length"})
            return
        if not 1 <= length <= 4096:
            self.send_json(400, {"error": "body must contain 1 to 4096 bytes"})
            return

        try:
            body = json.loads(self.rfile.read(length))
        except (UnicodeError, ValueError):
            self.send_json(400, {"error": "invalid JSON"})
            return
        if not isinstance(body, dict) or any(key not in body for key in READING_FIELDS):
            self.send_json(400, {"error": "temperature_c, humidity_rh and pressure_hpa are required"})
            return

        reading = {}
        for key in (*READING_FIELDS, "light_lux"):
            if key not in body:
                continue
            value = body[key]
            if value is not None and type(value) is not int and (
                type(value) is not float or not math.isfinite(value)
            ):
                self.send_json(400, {"error": f"{key} must be a number or null"})
                return
            reading[key] = value
        reading["received_at"] = datetime.now(timezone.utc).isoformat(timespec="seconds")
        payload = json.dumps(reading)
        try:
            self.server.save_reading(payload)
        except sqlite3.Error as exc:
            self.log_error("Could not save the reading: %s", exc)
            self.send_json(503, {"error": "database unavailable"})
            return

        print(f"Received from {self.client_address[0]}: {payload}", flush=True)
        self.send_json(200, {"ok": True})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8080)
    args = parser.parse_args()
    database_path = Path(__file__).resolve().with_name("environment_readings.sqlite3")
    with ReadingServer(("0.0.0.0", args.port), ReadingHandler, database_path) as server:
        print(f"Listening on port {server.server_port}", flush=True)
        print(f"Dashboard: http://127.0.0.1:{server.server_port}/", flush=True)
        print(f"Latest sample: http://127.0.0.1:{server.server_port}/latest", flush=True)
        print(f"History: http://127.0.0.1:{server.server_port}/history", flush=True)
        print(f"Saving readings to {database_path}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
