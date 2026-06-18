#!/usr/bin/env python3
"""
Claude Usage -> ESP32 serial bridge.

Receives usage JSON from the Tampermonkey userscript on localhost, and forwards
it to the ESP32 over USB serial.

Serial protocol (one line, newline-terminated):
    U,<percent>,<seconds_to_reset>\n
e.g.  U,47.5,8123

Run:
    pip install pyserial
    python usage_bridge.py --port /dev/tty.usbserial-XXXX
    # Windows: --port COM5   |   Linux: --port /dev/ttyUSB0

Find your port:
    python usage_bridge.py --list
"""

import argparse
import json
import sys
import time
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

try:
    import serial            # pyserial
    import serial.tools.list_ports
except ImportError:
    serial = None

HOST = "127.0.0.1"
HTTP_PORT = 8765
BAUD = 115200

# Shared latest reading + lock
state = {"percent": 0.0, "seconds_to_reset": 0, "ts": 0}
state_lock = threading.Lock()
ser = None  # serial.Serial handle


def list_ports():
    if serial is None:
        print("pyserial not installed. Run: pip install pyserial")
        return
    ports = list(serial.tools.list_ports.comports())
    if not ports:
        print("No serial ports found. Plug in the ESP32 and try again.")
        return
    print("Available serial ports:")
    for p in ports:
        print(f"  {p.device}    {p.description}")


def open_serial(port):
    global ser
    if serial is None:
        print("pyserial not installed. Run: pip install pyserial")
        sys.exit(1)
    try:
        ser = serial.Serial(port, BAUD, timeout=1)
        time.sleep(2)  # let the ESP32 reset after the port opens
        print(f"[bridge] serial open on {port} @ {BAUD}")
    except Exception as e:
        print(f"[bridge] could not open {port}: {e}")
        print("         Use --list to see available ports.")
        sys.exit(1)


def write_serial(percent, seconds_to_reset):
    if ser is None:
        return
    line = f"U,{percent:.1f},{int(seconds_to_reset)}\n"
    try:
        ser.write(line.encode("ascii"))
        ser.flush()
    except Exception as e:
        print(f"[bridge] serial write failed: {e}")


class Handler(BaseHTTPRequestHandler):
    def _cors(self):
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.send_header("Access-Control-Allow-Methods", "POST, GET, OPTIONS")

    def do_OPTIONS(self):
        self.send_response(204)
        self._cors()
        self.end_headers()

    def do_GET(self):
        # Handy for debugging in a browser: shows the last value received.
        with state_lock:
            body = json.dumps(state).encode()
        self.send_response(200)
        self._cors()
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        raw = self.rfile.read(length) if length else b"{}"
        try:
            data = json.loads(raw.decode("utf-8"))
            percent = float(data.get("percent", 0))
            secs = int(data.get("seconds_to_reset", 0))
        except Exception as e:
            self.send_response(400)
            self._cors()
            self.end_headers()
            self.wfile.write(f"bad json: {e}".encode())
            return

        percent = max(0.0, min(100.0, percent))
        with state_lock:
            state.update(percent=percent, seconds_to_reset=secs, ts=int(time.time()))
        write_serial(percent, secs)
        print(f"[bridge] usage {percent:.1f}%  reset in {secs}s  -> serial")

        self.send_response(200)
        self._cors()
        self.end_headers()
        self.wfile.write(b"ok")

    def log_message(self, *args):
        pass  # quiet default logging


def heartbeat_loop():
    """Resend the latest value every 15s so the display stays live and the
    countdown keeps ticking even if the userscript hasn't sent anything new."""
    while True:
        time.sleep(15)
        with state_lock:
            if state["ts"] == 0:
                continue
            elapsed = int(time.time()) - state["ts"]
            secs = max(0, state["seconds_to_reset"] - elapsed)
            pct = state["percent"]
        write_serial(pct, secs)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", help="serial port of the ESP32 (e.g. /dev/ttyUSB0, COM5)")
    ap.add_argument("--list", action="store_true", help="list serial ports and exit")
    ap.add_argument("--no-serial", action="store_true",
                    help="run HTTP only (test the userscript without hardware)")
    args = ap.parse_args()

    if args.list:
        list_ports()
        return

    if not args.no_serial:
        if not args.port:
            print("No --port given. Showing available ports:\n")
            list_ports()
            print("\nThen run:  python usage_bridge.py --port <your-port>")
            return
        open_serial(args.port)

    threading.Thread(target=heartbeat_loop, daemon=True).start()

    httpd = ThreadingHTTPServer((HOST, HTTP_PORT), Handler)
    print(f"[bridge] listening on http://{HOST}:{HTTP_PORT}  (POST /usage)")
    print("[bridge] leave this running while you use claude.ai. Ctrl-C to stop.")
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print("\n[bridge] bye")


if __name__ == "__main__":
    main()
