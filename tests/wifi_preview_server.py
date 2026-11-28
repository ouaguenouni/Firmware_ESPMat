"""Local-only setup-page fixture. It never joins or changes real Wi-Fi networks."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse
import json
import time

ROOT = Path(__file__).resolve().parents[1]
STATE = {"scenario": "normal", "polls": 0, "connecting_at": None, "wifi": None,
         "connected": False, "submissions": []}
NETWORKS = [
    {"ssid": "Home WiFi", "rssi": -43, "secure": True},
    {"ssid": "Workshop", "rssi": -67, "secure": True},
    {"ssid": "Café & <Friends>", "rssi": -80, "secure": False},
]
GIFT = {"name": "Inge", "message": "ADHD future millionaire", "surprises": "ONE MORE TRACK",
        "month": 10, "day": 9, "birthYear": 1994, "seconds": 15, "studio": False,
        "nightEnabled": False, "nightStart": 1320, "nightEnd": 480, "nightDim": 8,
        "focusMinutes": 25, "overlay": -1, "tick": 0, "studioTick": 0, "age": 32,
        "timer": {"running": False, "paused": False, "leftMs": 0, "totalMs": 0}}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def respond(self, data, status=200):
        body = json.dumps(data).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        url = urlparse(self.path)
        if url.path in ["/", "/setup", "/inge"]:
            body = (ROOT / "web/preview.html").read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif url.path == "/api/status":
            pending = STATE["connecting_at"] is not None
            if pending and time.monotonic() - STATE["connecting_at"] >= 3:
                STATE["connected"] = STATE["wifi"]["password"] != "wrong-password"
                STATE["connecting_at"] = None
                pending = False
            self.respond({"width": 64, "height": 32, "brightness": 30, "frames": 0,
                          "freeHeap": 120000, "live": "off", "theme": "neon", "gift": GIFT,
                          "connected": STATE["connected"], "connecting": pending,
                          "ip": "192.168.1.42" if STATE["connected"] else "",
                          "hostname": "matrix-test.local", "ap": "Matrix-test",
                          "setupIp": "192.168.4.1", "ssid": (STATE["wifi"] or {}).get("ssid", "")})
        elif url.path == "/api/wifi/scan":
            if "refresh" in parse_qs(url.query):
                STATE["polls"] = 0
            STATE["polls"] += 1
            if STATE["scenario"] == "scan_error":
                self.respond({"scanning": False, "error": "The Wi-Fi scan did not finish. Try Scan again."})
            elif STATE["polls"] == 1:
                self.respond({"scanning": True, "connecting": False, "networks": []}, 202)
            else:
                self.respond({"scanning": False, "connecting": False,
                              "networks": [] if STATE["scenario"] == "empty" else NETWORKS})
        elif url.path == "/__test/state":
            self.respond(STATE)
        else:
            self.respond({"error": "Not found"}, 404)

    def do_POST(self):
        raw = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        if self.path == "/__test/control":
            STATE.update(scenario=json.loads(raw)["scenario"], polls=0,
                         connecting_at=None, wifi=None, connected=False, submissions=[])
            self.respond({"ok": True})
            return
        if self.headers.get("X-Matrix-Control") != "1":
            self.respond({"error": "Missing X-Matrix-Control header"}, 403)
            return
        if self.path == "/api/wifi":
            fields = {key: value[0] for key, value in parse_qs(raw.decode(), keep_blank_values=True).items()}
            STATE["wifi"] = fields
            STATE["submissions"].append(fields)
            STATE["connected"] = False
            STATE["connecting_at"] = time.monotonic()
            self.respond({"ok": True, "message": "Saved; connecting now. Watch the connection status."})
        elif self.path in ["/api/frame", "/api/live", "/api/gift", "/api/brightness"]:
            self.respond({"ok": True})
        else:
            self.respond({"error": "Not found"}, 404)


if __name__ == "__main__":
    print("Wi-Fi UI fixture: http://127.0.0.1:8765/setup", flush=True)
    ThreadingHTTPServer(("127.0.0.1", 8765), Handler).serve_forever()
