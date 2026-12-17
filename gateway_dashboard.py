import csv
import json
import os
import threading
import time
from datetime import datetime
from flask import Flask, jsonify, request, Response
import serial
import paho.mqtt.client as mqtt

# ================== CẤU HÌNH ==================
SERIAL_PORT   = "COM8"          # Cổng ESP32 Hub
BAUD_RATE     = 115200
COREIOT_HOST  = "app.coreiot.io"
COREIOT_PORT  = 1883
COREIOT_TOKEN = "dBL9FyKmAI1RBqJUktTJ"              # Dán Access Token CoreIOT vào đây (hoặc để "" nếu Hub đã tự gửi MQTT)
CSV_FILE      = "events_log.csv"
# ==============================================

app = Flask(__name__)
lock = threading.Lock()
ser = None
mqtt_client = None

state = {
    "serialConnected": False,
    "mqttConnected": False,
    "online": False,
    "device": 1,
    "fall": False,
    "fallScore": 0.0,
    "accMagG": 0.0,
    "heartRate": -1,
    "spo2": -1,
    "fallCount": 0,
    "led": False,
    "lastUpdate": "--",
    "history": [],      # [{t, acc, hr, score}]
    "events": [],       # [{id, time, type, severity, detail}]
}
event_seq = 0


def init_csv():
    if not os.path.exists(CSV_FILE):
        with open(CSV_FILE, "w", newline="", encoding="utf-8") as f:
            csv.writer(f).writerow(["ID", "Timestamp", "EventType", "Severity", "Details"])


def record_event(ev_type: str, severity: str, detail: str):
    global event_seq
    now_str = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    with lock:
        # Chống ghi trùng cùng loại sự kiện trong vòng 3 giây
        if state["events"]:
            last = state["events"][0]
            if last["type"] == ev_type and (time.time() - last["_ts"] < 3.0):
                return
        event_seq += 1
        ev = {
            "id": event_seq,
            "time": now_str,
            "type": ev_type,
            "severity": severity,
            "detail": detail,
            "_ts": time.time(),
        }
        state["events"].insert(0, ev)
        state["events"] = state["events"][:100]

    with open(CSV_FILE, "a", newline="", encoding="utf-8") as f:
        csv.writer(f).writerow([event_seq, now_str, ev_type, severity, detail])
    print(f"[EVENT] {now_str} | {severity} | {ev_type} | {detail}")


def send_serial_cmd(cmd: str) -> bool:
    global ser
    try:
        if ser and ser.is_open:
            ser.write((cmd.strip() + "\n").encode("utf-8"))
            ser.flush()
            with lock:
                if cmd == "LED_ON":
                    state["led"] = True
                elif cmd in ("LED_OFF", "RESET"):
                    state["led"] = False
                    if cmd == "RESET":
                        state["fallCount"] = 0
                        state["fall"] = False
            print(f"[GATEWAY -> HUB] Sent: {cmd}")
            return True
    except Exception as e:
        print(f"[SERIAL TX ERR] {e}")
    return False


def process_telemetry(data: dict):
    now_t = datetime.now().strftime("%H:%M:%S")
    with lock:
        state["lastUpdate"] = now_t
        if "device" in data:
            state["device"] = data["device"]
        if data.get("offline"):
            state["online"] = False
        else:
            state["online"] = True
        if "fall" in data:
            state["fall"] = bool(data["fall"])
            if state["fall"]:
                state["led"] = True
        if "fallScore" in data:
            state["fallScore"] = float(data["fallScore"])
        if "accMagG" in data:
            state["accMagG"] = float(data["accMagG"])
        if "heartRate" in data and data["heartRate"] > 0:
            state["heartRate"] = int(data["heartRate"])
        if "spo2" in data and data["spo2"] > 0:
            state["spo2"] = int(data["spo2"])
        if "fallCount" in data:
            state["fallCount"] = int(data["fallCount"])

        state["history"].append({
            "t": now_t,
            "acc": round(state["accMagG"], 2),
            "hr": state["heartRate"] if state["heartRate"] > 0 else 0,
            "score": round(state["fallScore"], 2),
        })
        state["history"] = state["history"][-40:]

    # --- Tự phát hiện & ghi nhận sự kiện (N06) ---
    if data.get("fall") is True or float(data.get("fallScore", 0)) > 0.8:
        record_event(
            "FALL_DETECTED", "CRITICAL",
            f"score={data.get('fallScore', 0):.2f}, acc={data.get('accMagG', 0):.2f}g"
        )
    if data.get("offline") is True:
        record_event("WEARABLE_OFFLINE", "WARNING", f"Device {data.get('device', 1)} timeout >30s")

    hr = data.get("heartRate", -1)
    if hr > 120:
        record_event("HIGH_HEART_RATE", "WARNING", f"HR={hr} BPM (>120)")
    elif 0 < hr < 40:
        record_event("LOW_HEART_RATE", "WARNING", f"HR={hr} BPM (<40)")

    spo2 = data.get("spo2", -1)
    if 0 < spo2 < 92:
        record_event("LOW_SPO2", "WARNING", f"SpO2={spo2}% (<92%)")

    # Forward lên CoreIOT qua PC Gateway (T08) nếu đã cấu hình token
    if mqtt_client and state["mqttConnected"]:
        mqtt_client.publish("v1/devices/me/telemetry", json.dumps(data))


def serial_reader_thread():
    global ser
    while True:
        try:
            if ser is None or not ser.is_open:
                ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=1)
                with lock:
                    state["serialConnected"] = True
                print(f"[SERIAL] Connected to {SERIAL_PORT}")
            line = ser.readline().decode("utf-8", errors="ignore").strip()
            if not line:
                continue
            if line.startswith("-> {"):
                payload = line[3:].strip()
                data = json.loads(payload)
                process_telemetry(data)
        except Exception as e:
            with lock:
                state["serialConnected"] = False
            print(f"[SERIAL] Waiting for {SERIAL_PORT}... ({e})")
            try:
                if ser:
                    ser.close()
            except Exception:
                pass
            ser = None
            time.sleep(2)


def start_mqtt():
    global mqtt_client
    if not COREIOT_TOKEN:
        return
    try:
        mqtt_client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="pc-iot-gateway")
    except Exception:
        mqtt_client = mqtt.Client(client_id="pc-iot-gateway")

    mqtt_client.username_pw_set(COREIOT_TOKEN, "")

    def on_connect(client, userdata, flags, rc, *args):
        ok = (rc == 0)
        with lock:
            state["mqttConnected"] = ok
        if ok:
            client.subscribe("v1/devices/me/rpc/request/+")
            print("[MQTT] PC Gateway connected to CoreIOT & subscribed RPC")

    def on_message(client, userdata, msg):
        try:
            req = json.loads(msg.payload.decode("utf-8"))
            method = req.get("method", "")
            params = req.get("params")
            print(f"[MQTT RPC] {method} -> {params}")
            if method == "setLed":
                send_serial_cmd("LED_ON" if bool(params) else "LED_OFF")
            elif method == "resetFall":
                send_serial_cmd("RESET")
            req_id = msg.topic.split("/")[-1]
            client.publish(f"v1/devices/me/rpc/response/{req_id}", json.dumps({"success": True}))
        except Exception as e:
            print(f"[MQTT RPC ERR] {e}")

    mqtt_client.on_connect = on_connect
    mqtt_client.on_message = on_message
    mqtt_client.connect_async(COREIOT_HOST, COREIOT_PORT, 60)
    mqtt_client.loop_start()


# ================== WEB UI (T10 + N06) ==================
DASHBOARD_HTML = """<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<title>IoT Gateway & Event Recorder (T08 / T10 / N06)</title>
<style>
  body { font-family: 'Segoe UI', Arial, sans-serif; background:#0b1120; color:#e2e8f0; margin:0; padding:22px; }
  .wrap { max-width:1100px; margin:0 auto; }
  .top { display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:10px; margin-bottom:18px; }
  h1 { margin:0; font-size:22px; color:#38bdf8; }
  .badges span { padding:5px 10px; border-radius:999px; font-size:12px; font-weight:600; margin-left:6px; background:#1e293b; }
  .b-ok { color:#4ade80; border:1px solid #22c55e; }
  .b-bad { color:#f87171; border:1px solid #ef4444; }
  .grid { display:grid; grid-template-columns:repeat(auto-fit,minmax(160px,1fr)); gap:12px; margin-bottom:18px; }
  .card { background:#111c33; border:1px solid #1e293b; border-radius:12px; padding:14px; }
  .lbl { font-size:11px; color:#94a3b8; text-transform:uppercase; letter-spacing:.5px; }
  .val { font-size:26px; font-weight:700; margin-top:6px; }
  .ok { color:#4ade80; } .crit { color:#f87171; } .warn { color:#fbbf24; }
  .controls { display:flex; flex-wrap:wrap; gap:10px; margin-bottom:18px; }
  button, a.btn { padding:10px 16px; border:none; border-radius:8px; font-weight:600; cursor:pointer; font-size:13px; text-decoration:none; color:#fff; }
  .btn-red { background:#dc2626; } .btn-gray { background:#334155; }
  .btn-blue { background:#0284c7; } .btn-green { background:#16a34a; }
  .panels { display:grid; grid-template-columns:1.1fr 1fr; gap:16px; }
  @media(max-width:850px){ .panels { grid-template-columns:1fr; } }
  .panel { background:#111c33; border:1px solid #1e293b; border-radius:12px; padding:16px; }
  .panel h2 { margin:0 0 12px 0; font-size:15px; color:#93c5fd; }
  canvas { width:100%; height:220px; background:#0b1120; border-radius:8px; }
  table { width:100%; border-collapse:collapse; font-size:13px; }
  th, td { text-align:left; padding:8px; border-bottom:1px solid #1e293b; }
  th { color:#94a3b8; font-size:12px; }
  .pill { padding:2px 8px; border-radius:6px; font-size:11px; font-weight:700; }
  .p-crit { background:#7f1d1d; color:#fecaca; }
  .p-warn { background:#78350f; color:#fde68a; }
</style>
</head>
<body>
<div class="wrap">
  <div class="top">
    <div>
      <h1>Local IoT Gateway &amp; Event Recorder (T08 / T10 / N06)</h1>
      <div style="font-size:12px;color:#94a3b8;margin-top:3px;">Last packet: <span id="lastUp">--</span></div>
    </div>
    <div class="badges">
      <span id="serBadge" class="b-bad">COM8: Disconnected</span>
      <span id="wBadge" class="b-bad">Wearable: OFFLINE</span>
    </div>
  </div>

  <div class="grid">
    <div class="card"><div class="lbl">Fall Status</div><div id="fall" class="val ok">NORMAL</div></div>
    <div class="card"><div class="lbl">TinyML Score</div><div id="score" class="val">0.00</div></div>
    <div class="card"><div class="lbl">Acceleration |a|</div><div id="acc" class="val">0.00 g</div></div>
    <div class="card"><div class="lbl">Heart Rate</div><div id="hr" class="val">-- BPM</div></div>
    <div class="card"><div class="lbl">SpO2</div><div id="spo2" class="val">-- %</div></div>
    <div class="card"><div class="lbl">Fall Count</div><div id="cnt" class="val">0</div></div>
  </div>

  <div class="controls">
    <button class="btn-red"   onclick="sendCmd('LED_ON')">Turn Hub LED ON</button>
    <button class="btn-gray"  onclick="sendCmd('LED_OFF')">Turn Hub LED OFF</button>
    <button class="btn-blue"  onclick="sendCmd('RESET')">Reset Fall Count</button>
    <button class="btn-gray"  onclick="beep()">Test Alarm Sound</button>
    <a class="btn btn-green"  href="/api/events.csv" download>Download Events CSV</a>
  </div>

  <div class="panels">
    <div class="panel">
      <h2>Live Acceleration |a| (g) &amp; TinyML Score</h2>
      <canvas id="chart" width="520" height="220"></canvas>
    </div>
    <div class="panel">
      <h2>Detected &amp; Recorded Events (Auto-saved to CSV)</h2>
      <div style="max-height:220px;overflow-y:auto;">
        <table>
          <thead><tr><th>Time</th><th>Event</th><th>Severity</th><th>Details</th></tr></thead>
          <tbody id="evBody"><tr><td colspan="4" style="color:#64748b;">No events recorded yet.</td></tr></tbody>
        </table>
      </div>
    </div>
  </div>
</div>

<script>
let lastEventId = 0;
function beep() {
  try {
    const ctx = new (window.AudioContext || window.webkitAudioContext)();
    const osc = ctx.createOscillator();
    const g = ctx.createGain();
    osc.type = 'sawtooth'; osc.frequency.value = 880;
    osc.connect(g); g.connect(ctx.destination);
    osc.start(); g.gain.exponentialRampToValueAtTime(0.001, ctx.currentTime + 0.6);
    osc.stop(ctx.currentTime + 0.6);
  } catch (e) {}
}

function drawChart(hist) {
  const c = document.getElementById('chart');
  const ctx = c.getContext('2d');
  ctx.clearRect(0, 0, c.width, c.height);
  if (!hist.length) return;
  const pad = 26, w = c.width - pad * 2, h = c.height - pad * 2;
  ctx.strokeStyle = '#1e293b';
  for (let i = 0; i <= 4; i++) {
    const y = pad + (h * i / 4);
    ctx.beginPath(); ctx.moveTo(pad, y); ctx.lineTo(pad + w, y); ctx.stroke();
  }
  const plot = (key, maxV, color) => {
    ctx.strokeStyle = color; ctx.lineWidth = 2; ctx.beginPath();
    hist.forEach((pt, idx) => {
      const x = pad + (w * idx / Math.max(1, hist.length - 1));
      const y = pad + h - (Math.min(pt[key], maxV) / maxV) * h;
      idx === 0 ? ctx.moveTo(x, y) : ctx.lineTo(x, y);
    });
    ctx.stroke();
  };
  plot('acc', 4.0, '#38bdf8');
  plot('score', 1.0, '#f87171');
  ctx.fillStyle = '#38bdf8'; ctx.fillText('Accel |a| (0-4g)', 30, 16);
  ctx.fillStyle = '#f87171'; ctx.fillText('FallScore (0-1)', 150, 16);
}

async function poll() {
  try {
    const r = await fetch('/api/state');
    const d = await r.json();
    document.getElementById('lastUp').textContent = d.lastUpdate;
    const sb = document.getElementById('serBadge');
    sb.textContent = d.serialConnected ? 'COM8: Connected' : 'COM8: Disconnected';
    sb.className = d.serialConnected ? 'b-ok' : 'b-bad';
    const wb = document.getElementById('wBadge');
    wb.textContent = d.online ? 'Wearable: ONLINE' : 'Wearable: OFFLINE';
    wb.className = d.online ? 'b-ok' : 'b-bad';

    const fEl = document.getElementById('fall');
    fEl.textContent = d.fall ? 'FALL DETECTED!' : 'NORMAL';
    fEl.className = 'val ' + (d.fall ? 'crit' : 'ok');
    document.getElementById('score').textContent = Number(d.fallScore).toFixed(2);
    document.getElementById('acc').textContent   = Number(d.accMagG).toFixed(2) + ' g';
    document.getElementById('hr').textContent    = d.heartRate > 0 ? (d.heartRate + ' BPM') : '-- BPM';
    document.getElementById('spo2').textContent  = d.spo2 > 0 ? (d.spo2 + ' %') : '-- %';
    document.getElementById('cnt').textContent   = d.fallCount;

    drawChart(d.history || []);
    const evs = d.events || [];
    if (evs.length && evs[0].id > lastEventId) {
      if (lastEventId !== 0 && evs[0].severity === 'CRITICAL') beep();
      lastEventId = evs[0].id;
    }
    const tb = document.getElementById('evBody');
    tb.innerHTML = evs.length ? evs.map(e => `
      <tr>
        <td>${e.time.split(' ')[1]}</td>
        <td><b>${e.type}</b></td>
        <td><span class="pill ${e.severity==='CRITICAL'?'p-crit':'p-warn'}">${e.severity}</span></td>
        <td>${e.detail}</td>
      </tr>`).join('') : '<tr><td colspan="4" style="color:#64748b;">No events recorded yet.</td></tr>';
  } catch (e) {}
}

async function sendCmd(c) {
  await fetch('/api/cmd', { method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify({cmd:c}) });
  poll();
}
setInterval(poll, 800);
poll();
</script>
</body>
</html>"""


@app.route("/")
def index():
    return DASHBOARD_HTML


@app.route("/api/state")
def api_state():
    with lock:
        clean_events = [{k: v for k, v in e.items() if k != "_ts"} for e in state["events"]]
        out = {**state, "events": clean_events}
    return jsonify(out)


@app.route("/api/cmd", methods=["POST"])
def api_cmd():
    cmd = (request.get_json(silent=True) or {}).get("cmd", "")
    ok = send_serial_cmd(cmd)
    return jsonify({"ok": ok, "cmd": cmd})


@app.route("/api/events.csv")
def api_csv():
    init_csv()
    with open(CSV_FILE, "r", encoding="utf-8") as f:
        data = f.read()
    return Response(data, mimetype="text/csv",
                    headers={"Content-Disposition": "attachment; filename=events_log.csv"})


if __name__ == "__main__":
    init_csv()
    threading.Thread(target=serial_reader_thread, daemon=True).start()
    start_mqtt()
    print("[WEB] Open Custom Gateway Dashboard at: http://localhost:5000")
    app.run(host="0.0.0.0", port=5000, debug=False)