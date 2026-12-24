#!/usr/bin/env python3
"""
WiNDS Lab - LIVE LoRaWAN network page
-------------------------------------
Listens to The Things Network live (MQTT) and shows, in the web browser, the moment each
end node JOINS the network through the gateway and every message it sends afterwards.
Nothing is made up: a node only appears when TTN reports it.

  - Node joins           -> its card appears / turns CONNECTED, the join shows in the live log
  - Node sends data      -> a packet travels node -> gateway -> TTN on the diagram, values update
  - Node silent 3 min    -> it turns OFFLINE

Run:
    sudo apt install python3-paho-mqtt          # once (or: pip3 install paho-mqtt)
    export TTN_KEY="NNSXS.xxxxxxxx..."           # same API key as before ("Read application traffic")
    python3 live_dashboard.py --port 8080
then open  http://localhost:8080
"""
import argparse
import base64
import http.server
import json
import os
import queue
import socket
import threading
import time
import urllib.request
from datetime import datetime, timezone

try:
    import paho.mqtt.client as mqtt
except ImportError:
    raise SystemExit("The MQTT library is missing. Install it once with:\n"
                     "    sudo apt install python3-paho-mqtt\n"
                     "(or:  pip3 install paho-mqtt)")

CLUSTER = "eu1.cloud.thethings.network"
OFFLINE_AFTER_S = 180      # no message for this long -> OFFLINE (nodes send every 60 s)
HISTORY_POINTS = 200

LOCK = threading.RLock()
DEVICES = {}               # device_id -> dict
LOG = []                   # live event log (newest last)
CLIENTS = []               # one queue per open browser tab
STATUS = {"mqtt": "connecting", "error": None, "app": "", "gateways": [], "storage": "starting"}
SEEN = set()               # (kind, device, time) already shown - MQTT and storage can both deliver it
START_ISO = None           # only events after the page started count as "live"


def now_iso():
    return datetime.now(timezone.utc).isoformat().replace("+00:00", "Z")


def parse_time(iso):
    """TTN times look like 2026-12-23T11:27:16.123456789Z (9 decimals); older Python
    versions cannot read that directly, so cut it to 6 decimals first."""
    s = iso.strip().replace("Z", "")
    if "+" in s[10:]:
        s = s[:10] + s[10:].split("+")[0]
    if "." in s:
        a, b = s.split(".", 1)
        s = a + "." + (b + "000000")[:6]
    return datetime.fromisoformat(s).replace(tzinfo=timezone.utc)


def age_s(iso):
    if not iso:
        return 1e9
    try:
        return (datetime.now(timezone.utc) - parse_time(iso)).total_seconds()
    except ValueError:
        return 0


# ---------------------------------------------------------------- payload / message parsing
def decode_payload(raw: bytes):
    if len(raw) == 4:                       # our nodes: counter (uint16) + temperature*10 (int16)
        t = (raw[2] << 8) | raw[3]
        if t & 0x8000:
            t -= 0x10000
        return {"counter": (raw[0] << 8) | raw[1], "temperature": t / 10.0}
    if raw and all(32 <= b < 127 for b in raw):
        return {"text": raw.decode()}
    return {}


def parse_uplink(rec: dict):
    res = rec.get("result", rec)
    up = res.get("uplink_message") or {}
    if not up:
        return None
    raw = base64.b64decode(up["frm_payload"]) if up.get("frm_payload") else b""
    lora = ((up.get("settings") or {}).get("data_rate") or {}).get("lora") or {}
    gws = [{"id": (m.get("gateway_ids") or {}).get("gateway_id", "?"),
            "rssi": m.get("rssi", m.get("channel_rssi")), "snr": m.get("snr")}
           for m in (up.get("rx_metadata") or [])]
    gws.sort(key=lambda g: g["rssi"] if g["rssi"] is not None else -999, reverse=True)
    freq = (up.get("settings") or {}).get("frequency")
    return {
        "device": (res.get("end_device_ids") or {}).get("device_id", "?"),
        "dev_addr": (res.get("end_device_ids") or {}).get("dev_addr"),
        "time": res.get("received_at") or up.get("received_at") or now_iso(),
        "f_cnt": up.get("f_cnt", 0),
        "payload_hex": raw.hex().upper(),
        "decoded": up.get("decoded_payload") or decode_payload(raw),
        "sf": lora.get("spreading_factor"),
        "bw": lora.get("bandwidth"),
        "freq_mhz": round(int(freq) / 1e6, 4) if freq else None,
        "gateways": gws,
    }


# ---------------------------------------------------------------- state
def device(dev_id):
    d = DEVICES.get(dev_id)
    if d is None:
        d = DEVICES[dev_id] = {"id": dev_id, "state": "new", "joined_at": None, "last_seen": None,
                               "last": None, "n_up": 0, "history": []}
    return d


def add_log(kind, dev_id, text, t=None):
    LOG.append({"time": t or now_iso(), "kind": kind, "device": dev_id, "text": text})
    LOG.sort(key=lambda e: e["time"][:23])     # messages can arrive late: keep the log in time order
    del LOG[:-200]


def snapshot():
    with LOCK:
        devs = []
        for d in DEVICES.values():
            x = dict(d)
            x["age_s"] = round(age_s(d["last_seen"]))
            devs.append(x)
        return {"devices": devs, "log": LOG[-60:], "status": dict(STATUS), "server_time": now_iso()}


def broadcast(event):
    data = json.dumps({"event": event, "state": snapshot()})
    with LOCK:
        for q in CLIENTS:
            q.put(data)


def handle_uplink(m, live=True, source="mqtt"):
    with LOCK:
        k = ("up", m["device"], m["time"][:23])
        if k in SEEN:
            return
        SEEN.add(k)
        d = device(m["device"])
        was = d["state"]
        prev = d["last"]
        # A new join shows in the data: new device address, or the frame counter starts again.
        new_session = False
        if live:
            if prev is not None:
                new_session = (m.get("dev_addr") and prev.get("dev_addr") and m["dev_addr"] != prev["dev_addr"]) \
                              or (m["f_cnt"] < (prev.get("f_cnt") or 0))
            else:
                new_session = m["f_cnt"] <= 1
            if new_session and d["joined_at"] and age_s(d["joined_at"]) < 120:
                new_session = False          # join already reported by TTN's join message
        if new_session:
            d["joined_at"], d["join_inferred"] = m["time"], True
            d["n_up"] = 0
            add_log("join", d["id"], f"JOINED the network - new session, device address {m.get('dev_addr') or '?'} "
                    f"(join request accepted by TTN, join accept sent back through the gateway)", m["time"])
            was = "joined"
        d["last"], d["last_seen"] = m, m["time"]
        d["n_up"] += 1
        g = m["gateways"][0] if m["gateways"] else {}
        dec = m["decoded"] or {}
        d["history"].append({"t": m["time"], "rssi": g.get("rssi"), "snr": g.get("snr"),
                             "temp": dec.get("temperature")})
        del d["history"][:-HISTORY_POINTS]
        for gw in m["gateways"]:
            if gw["id"] not in STATUS["gateways"]:
                STATUS["gateways"].append(gw["id"])
        if not live:
            d["state"] = "online" if age_s(m["time"]) < OFFLINE_AFTER_S else "offline"
            return
        d["state"] = "online"
        if was in ("new", "offline"):
            add_log("online", d["id"], "is connected again (sending data)" if was == "offline"
                    else "is connected (sending data)", m["time"])
        parts = [f"FCnt {m['f_cnt']}"]
        if "counter" in dec:
            parts.append(f"count {dec['counter']}")
        if "temperature" in dec:
            parts.append(f"{dec['temperature']:.1f} °C")
        if g:
            parts.append(f"via {g['id']} RSSI {g['rssi']} dBm SNR {g['snr']} dB")
        if m["sf"]:
            parts.append(f"SF{m['sf']}")
        if m["freq_mhz"]:
            parts.append(f"{m['freq_mhz']} MHz")
        add_log("up", d["id"], "sent data: " + " · ".join(parts), m["time"])
    if new_session:
        print(f"[{datetime.now():%H:%M:%S}] {m['device']}: JOINED (new session {m.get('dev_addr')})")
        broadcast({"type": "join", "device": m["device"]})
        time.sleep(2.8)                       # let the join animation finish before the data packet
    print(f"[{datetime.now():%H:%M:%S}] {m['device']}: uplink FCnt {m['f_cnt']}  (via {source})")
    broadcast({"type": "up", "device": m["device"],
               "gateway": m["gateways"][0]["id"] if m["gateways"] else None})


def handle_join(obj, source="mqtt"):
    obj = obj.get("result", obj)
    dev_id = (obj.get("end_device_ids") or {}).get("device_id", "?")
    t = obj.get("received_at") or now_iso()
    with LOCK:
        k = ("join", dev_id, t[:23])
        if k in SEEN:
            return
        SEEN.add(k)
        d = device(dev_id)
        if d["joined_at"] and d["joined_at"][:23] >= t[:23]:
            # join already guessed from the first data message: use TTN's real join time instead
            if d.get("join_inferred") and age_s(t) - age_s(d["joined_at"]) < 120:
                for e in LOG:
                    if e["kind"] == "join" and e["device"] == dev_id and e["time"] == d["joined_at"]:
                        e["time"] = t
                LOG.sort(key=lambda e: e["time"][:23])
                d["joined_at"], d["join_inferred"] = t, False
                d["n_up"] = sum(1 for h in d["history"] if h["t"][:23] > t[:23])
            return
        d["state"], d["joined_at"], d["join_inferred"] = "online", t, False
        if not d["last_seen"] or d["last_seen"][:23] < t[:23]:
            d["last_seen"] = t
        # count only the data messages that came after this join (join message may arrive late)
        d["n_up"] = sum(1 for h in d["history"] if h["t"][:23] > t[:23])
        add_log("join", dev_id, "JOINED the network (join request accepted by TTN, join accept sent back through the gateway)", t)
    print(f"[{datetime.now():%H:%M:%S}] {dev_id}: JOINED  (via {source})")
    broadcast({"type": "join", "device": dev_id})


def offline_checker():
    while True:
        time.sleep(10)
        events = []
        with LOCK:
            for d in DEVICES.values():
                if d["state"] == "online" and age_s(d["last_seen"]) > OFFLINE_AFTER_S:
                    d["state"] = "offline"
                    add_log("offline", d["id"], f"is OFFLINE (nothing received for {OFFLINE_AFTER_S // 60} min)")
                    events.append(d["id"])
        for dev_id in events:
            broadcast({"type": "offline", "device": dev_id})


def storage_get(app, key, kind, window):
    url = (f"https://{CLUSTER}/api/v3/as/applications/{app}/packages/storage/{kind}"
           f"?last={window}&order=received_at&limit=500")
    req = urllib.request.Request(url, headers={"Authorization": f"Bearer {key}", "Accept": "text/event-stream"})
    with urllib.request.urlopen(req, timeout=20) as r:
        body = r.read().decode("utf-8", "replace")
    out = []
    for line in body.splitlines():
        line = line.strip()
        if line.startswith("data:"):
            line = line[5:].strip()
        if line:
            try:
                out.append(json.loads(line))
            except json.JSONDecodeError:
                pass
    return out


def storage_poller(app, key):
    """Second live source: asks TTN storage every 5 s for joins and uplinks newer than the page start."""
    import urllib.error
    while True:
        try:
            joins = storage_get(app, key, "join_accept", "10m")
            ups = storage_get(app, key, "uplink_message", "10m")
            events = []
            for rec in joins:
                r = rec.get("result", rec)
                if (r.get("received_at") or "") > START_ISO:
                    events.append((r["received_at"], "join", rec))
            for rec in ups:
                m = parse_uplink(rec)
                if m and m["time"] > START_ISO:
                    events.append((m["time"], "up", m))
            events.sort(key=lambda e: e[0])
            for _, kind, x in events:
                if kind == "join":
                    handle_join(x, source="storage")
                else:
                    handle_uplink(x, source="storage")
            if STATUS["storage"] != "ok":
                STATUS["storage"] = "ok"
                print("TTN storage check working (every 5 s).")
        except urllib.error.HTTPError as e:
            msg = {401: "API key rejected", 403: "API key lacks 'Read application traffic'",
                   404: "Storage Integration not activated"}.get(e.code, "")
            if STATUS["storage"] != f"error {e.code}":
                print(f"TTN storage check failed: HTTP {e.code} {msg}")
            STATUS["storage"] = f"error {e.code}"
        except Exception as e:
            if STATUS["storage"] != "error":
                print(f"TTN storage check failed: {e}")
            STATUS["storage"] = "error"
        time.sleep(5)


def load_history(app, key):
    """Earlier uplinks from the TTN Storage Integration, so the charts are not empty at start."""
    url = (f"https://{CLUSTER}/api/v3/as/applications/{app}/packages/storage/uplink_message"
           f"?last=3h&order=received_at&limit=500")
    req = urllib.request.Request(url, headers={"Authorization": f"Bearer {key}", "Accept": "text/event-stream"})
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            body = r.read().decode("utf-8", "replace")
    except Exception as e:
        print(f"(No earlier messages loaded: {e})")
        return
    msgs = []
    for line in body.splitlines():
        line = line.strip()
        if line.startswith("data:"):
            line = line[5:].strip()
        if not line:
            continue
        try:
            m = parse_uplink(json.loads(line))
        except (json.JSONDecodeError, KeyError, ValueError):
            continue
        if m:
            msgs.append(m)
    msgs.sort(key=lambda m: m["time"])
    for m in msgs:
        handle_uplink(m, live=False, source="history")
    with LOCK:
        add_log("info", None, f"loaded {len(msgs)} earlier messages from the last 3 h (TTN storage)")
    print(f"Loaded {len(msgs)} earlier messages from TTN storage.")


# ---------------------------------------------------------------- MQTT (live feed from TTN)
def start_mqtt(app, key):
    try:
        client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION1)   # paho-mqtt 2.x
    except AttributeError:
        client = mqtt.Client()                                   # paho-mqtt 1.x
    client.username_pw_set(f"{app}@ttn", key)
    client.tls_set()
    base = f"v3/{app}@ttn/devices/+"

    def on_connect(c, userdata, flags, rc):
        if rc == 0:
            c.subscribe([(base + "/up", 0), (base + "/join", 0)])
            with LOCK:
                STATUS["mqtt"], STATUS["error"] = "connected", None
                add_log("info", None, "connected to The Things Network live feed (MQTT) — waiting for nodes")
            print("Connected to TTN live feed (MQTT). Waiting for nodes to join or send...")
        else:
            hint = {4: "API key rejected - check TTN_KEY", 5: "API key not allowed - it needs 'Read application traffic'"}
            with LOCK:
                STATUS["mqtt"], STATUS["error"] = "error", f"MQTT refused (code {rc}): {hint.get(rc, '')}"
            print(STATUS["error"])
        broadcast({"type": "status"})

    def on_disconnect(c, userdata, rc):
        with LOCK:
            STATUS["mqtt"] = "reconnecting"
            add_log("info", None, "lost connection to TTN live feed - reconnecting…")
        print("Disconnected from TTN, reconnecting...")
        broadcast({"type": "status"})

    def on_subscribe(c, userdata, mid, granted_qos, *rest):
        ok = all(q in (0, 1, 2) for q in granted_qos)
        print("Subscribed to node join + uplink messages." if ok else
              f"TTN refused the subscription {granted_qos} - the API key needs 'Read application traffic'")

    def on_message(c, userdata, msg):
        print(f"[{datetime.now():%H:%M:%S}] MQTT message on {msg.topic}")
        try:
            obj = json.loads(msg.payload.decode("utf-8", "replace"))
            if msg.topic.endswith("/join"):
                handle_join(obj)
            elif msg.topic.endswith("/up"):
                m = parse_uplink(obj)
                if m:
                    handle_uplink(m)
        except Exception:
            import traceback
            print("ERROR while handling this message (please send this to Claude):")
            traceback.print_exc()

    client.on_connect, client.on_disconnect, client.on_message = on_connect, on_disconnect, on_message
    client.on_subscribe = on_subscribe
    client.reconnect_delay_set(2, 30)
    try:
        client.connect_async(CLUSTER, 8883, keepalive=60)
    except Exception as e:
        STATUS["mqtt"], STATUS["error"] = "error", f"Cannot reach TTN: {e}"
    client.loop_start()
    return client


# ---------------------------------------------------------------- web server
HERE = os.path.dirname(os.path.abspath(__file__))


class Handler(http.server.BaseHTTPRequestHandler):
    def _send(self, code, ctype, body: bytes):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path in ("/", "/index.html"):
            with open(os.path.join(HERE, "live.html"), "rb") as f:
                self._send(200, "text/html; charset=utf-8", f.read())
        elif self.path.startswith("/state"):
            self._send(200, "application/json", json.dumps(snapshot()).encode())
        elif self.path.startswith("/stream"):
            self.stream()
        else:
            self._send(404, "text/plain", b"not found")

    def stream(self):
        """Server-Sent Events: the page gets every join / uplink the instant it happens."""
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        q = queue.Queue()
        with LOCK:
            CLIENTS.append(q)
        try:
            first = json.dumps({"event": {"type": "hello"}, "state": snapshot()})
            self.wfile.write(f"data: {first}\n\n".encode())
            self.wfile.flush()
            while True:
                try:
                    data = q.get(timeout=15)
                    self.wfile.write(f"data: {data}\n\n".encode())
                except queue.Empty:
                    self.wfile.write(b": ping\n\n")
                self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass
        finally:
            with LOCK:
                if q in CLIENTS:
                    CLIENTS.remove(q)

    def log_message(self, *args):
        pass


def local_ip():
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        s.close()
        return ip
    except OSError:
        return "127.0.0.1"


def main():
    ap = argparse.ArgumentParser(description="WiNDS LIVE LoRaWAN network page")
    ap.add_argument("--app", default=os.environ.get("TTN_APP", "winds-lora-app"))
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--no-history", action="store_true", help="start empty (show only what happens from now on)")
    args = ap.parse_args()
    key = os.environ.get("TTN_KEY", "")
    if not key:
        raise SystemExit('Set your TTN API key first:  export TTN_KEY="NNSXS...."')
    STATUS["app"] = args.app

    global START_ISO
    START_ISO = now_iso()
    if not args.no_history:
        load_history(args.app, key)
    start_mqtt(args.app, key)
    threading.Thread(target=storage_poller, args=(args.app, key), daemon=True).start()
    threading.Thread(target=offline_checker, daemon=True).start()

    srv = http.server.ThreadingHTTPServer(("0.0.0.0", args.port), Handler)
    srv.daemon_threads = True
    print(f"Live page for application '{args.app}':")
    print(f"  on this laptop : http://localhost:{args.port}")
    print(f"  from another PC on the same network: http://{local_ip()}:{args.port}")
    print("Press Ctrl+C to stop.")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        print("\nStopped.")


if __name__ == "__main__":
    main()
