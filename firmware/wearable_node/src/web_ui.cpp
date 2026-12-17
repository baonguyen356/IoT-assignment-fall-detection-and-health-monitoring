#include "web_ui.h"

#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>
#include "config.h"
#include "heart_rate.h"
#include "cloud.h"
#include "logo_png.h"

static WebServer server(80);
static float    gMin = 1.0f, gMax = 1.0f, gScore = 0.0f;
static bool     gAlarm = false;                 // true after a fall until the user taps "Dismiss"
static uint32_t gFalls[10];                     // uptime (ms) of the latest falls, newest first
static uint8_t  gFallCount = 0;

// ================= Dashboard page (same look as the lab web server) =================
static const char MAIN_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Fall Detection Dashboard</title>
<style>
 body{font-family:"Segoe UI",Arial,sans-serif;background:#f2f3f5;color:#333;text-align:center;margin:0;min-height:100vh;
  display:flex;flex-direction:column;align-items:center;justify-content:center}
 .logo{width:220px;height:90px;border-radius:20px;box-shadow:0 4px 10px rgba(0,0,0,.2);margin:20px 0 25px;background:#f2f3f5;object-fit:contain;padding:10px 15px}
 .container{background:linear-gradient(135deg,#1e90ff,#00bfff);padding:30px 35px;border-radius:20px;box-shadow:0 4px 25px rgba(0,0,0,.15);
  width:90%;max-width:400px;color:#fff;margin-bottom:20px}
 .container.alarm{background:linear-gradient(135deg,#ff4d4d,#ff8a5c);animation:blink 1s infinite}
 @keyframes blink{50%{opacity:.7}}
 h1{font-size:1.7em;margin:0 0 18px}
 .sensor{font-size:1.1em;margin:10px 0}
 .sensor span.v{font-weight:bold;color:#00ffcc}
 .alarm .sensor span.v{color:#fff}
 .banner{display:none;background:#fff;color:#d92d2d;font-weight:bold;border-radius:14px;padding:10px;margin-bottom:12px;font-size:1.2em}
 .alarm .banner{display:block}
 button{margin:10px 6px 0;background:#00ffcc;color:#000;font-weight:bold;border:none;border-radius:20px;padding:10px 20px;cursor:pointer;transition:all .3s;font-size:1em}
 button:hover{background:#00e0b0;transform:scale(1.05)}
 #settings{background:#f2f3f5;color:#007bff}
 #settings:hover{background:#e6f3ff}
 ul{list-style:none;margin:6px 0 0;padding:0;font-size:.95em}
 li{padding:4px 0;border-top:1px solid rgba(255,255,255,.3)}
 .small{font-size:.8em;opacity:.9;margin-top:12px}
</style></head><body>
<img class="logo" src="/logo.png" alt="CoreIOT">
<div class="container" id="card">
 <h1>&#x1FA7A; Fall Detection</h1>
 <div class="banner">&#x26A0;&#xFE0F; FALL DETECTED!</div>
 <div class="sensor">&#x2764;&#xFE0F; Heart rate: <span class="v" id="bpm">--</span> BPM</div>
 <div class="sensor">&#x1FA78; Blood oxygen: <span class="v" id="spo2">--</span> %</div>
 <div class="sensor">&#x1F4C8; Acceleration: <span class="v" id="acc">--</span> g</div>
 <div class="sensor">&#x1F9CD; Status: <span class="v" id="st">--</span></div>
 <div class="sensor">&#x1F3AF; Fall score: <span class="v" id="scr">--</span></div>
 <div class="sensor" style="margin-top:16px">Fall history<ul id="hist"><li>No falls yet</li></ul></div>
 <div>
  <button id="ack">&#x2705; Dismiss alarm</button>
  <button id="settings" onclick="window.location='/settings'">&#x2699;&#xFE0F; Settings</button>
 </div>
 <div class="small" id="net">&nbsp;</div>
 <div class="small">SpO2 is for reference only, not a medical measurement.</div>
</div>
<script>
var actx=null,lastAlarm=false;
function $(i){return document.getElementById(i)}
function beep(){try{if(!actx)actx=new (window.AudioContext||window.webkitAudioContext)();
 var o=actx.createOscillator(),g=actx.createGain();o.connect(g);g.connect(actx.destination);
 o.frequency.value=880;g.gain.value=.3;o.start();setTimeout(function(){o.stop()},350)}catch(e){}}
document.addEventListener('click',function(){try{if(!actx)actx=new (window.AudioContext||window.webkitAudioContext)()}catch(e){}},{once:true});
$('ack').onclick=function(){fetch('/api/ack')};
var ST={still:'At rest',move:'Moving',strong:'Strong movement'};
function ago(s){s=Math.max(0,Math.round(s));if(s<60)return s+' s ago';
 if(s<3600)return Math.floor(s/60)+' min ago';return Math.floor(s/3600)+' h ago'}
async function tick(){
 try{
  var r=await fetch('/api/state',{cache:'no-store'});var s=await r.json();
  $('card').className='container'+(s.alarm?' alarm':'');
  if(s.alarm&&!lastAlarm){beep();if(navigator.vibrate)navigator.vibrate([300,150,300,150,300])}
  lastAlarm=s.alarm;
  $('bpm').textContent=s.bpm>0?s.bpm:'--';
  $('spo2').textContent=s.spo2>0?s.spo2:'--';
  $('acc').textContent=s.min.toFixed(2)+' to '+s.max.toFixed(2);
  $('st').textContent=ST[s.state]||'--';
  $('scr').textContent=s.score.toFixed(2);
  var h=$('hist');
  h.innerHTML=s.falls.length?s.falls.map(function(t){return '<li>Fall '+ago((s.up-t)/1000)+'</li>'}).join(''):'<li>No falls yet</li>';
  var n='';
  if(!s.hr)n+='No heart-rate sensor. ';else if(!s.finger)n+='Place a finger on the sensor. ';
  n+=s.wifi?('Wi-Fi: '+s.ssid+' ('+s.ip+')'+(s.cloud?', CoreIOT: connected':', CoreIOT: not connected')):'Wi-Fi: not connected (local only)';
  $('net').textContent=n;
 }catch(e){$('net').textContent='Connection to the band lost'}
}
setInterval(tick,500);tick();
</script></body></html>)HTML";

// ================= Wi-Fi settings page (same flow as the lab: /connect then poll /status) =================
static const char SETTINGS_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Wi-Fi Settings</title>
<style>
 body{font-family:"Segoe UI",Arial,sans-serif;background:#f2f3f5;color:#333;text-align:center;margin:0;min-height:100vh;
  display:flex;flex-direction:column;align-items:center;justify-content:center}
 .logo{width:220px;height:90px;border-radius:20px;box-shadow:0 4px 10px rgba(0,0,0,.2);margin:20px 0 25px;background:#f2f3f5;object-fit:contain;padding:10px 15px}
 .container{background:linear-gradient(135deg,#1e90ff,#00bfff);padding:30px 35px;border-radius:20px;box-shadow:0 4px 25px rgba(0,0,0,.15);
  width:90%;max-width:400px;color:#f2f3f5;margin-bottom:20px}
 h1{font-size:1.7em;margin:0 0 18px}
 input[type=text],input[type=password]{width:100%;padding:12px;margin:6px 0;border:none;border-radius:10px;font-size:1em;box-sizing:border-box}
 button{margin:10px 4px 0;background:#00ffcc;color:#000;font-weight:bold;border:none;border-radius:25px;padding:10px 20px;cursor:pointer;transition:all .3s;font-size:1em}
 button:hover{background:#00e0b0;transform:scale(1.05)}
 #back{background:#f2f3f5;color:#007bff}
 #back:hover{background:#e6f3ff}
 #msg{margin-top:12px;font-weight:500;min-height:22px}
 details{margin-top:14px;text-align:left;font-size:.95em}
 summary{cursor:pointer;text-align:center}
 .note{font-size:.8em;opacity:.9;margin-top:10px}
</style></head><body>
<img class="logo" src="/logo.png" alt="CoreIOT">
<div class="container">
 <h1>&#x2699;&#xFE0F; Wi-Fi Setup</h1>
 <form id="wifiForm">
  <input name="ssid" id="ssid" type="text" placeholder="Wi-Fi name (SSID)" autocapitalize="none" autocomplete="off" required><br>
  <input name="password" id="pass" type="password" placeholder="Password (leave empty if none)" autocomplete="off"><br>
  <details><summary>CoreIOT (optional)</summary>
   <input id="host" type="text" placeholder="Server, e.g. app.coreiot.io" autocapitalize="none">
   <input id="port" type="text" placeholder="MQTT port, e.g. 1883" inputmode="numeric">
   <input id="token" type="text" placeholder="Device access token (empty = keep current)" autocapitalize="none" autocomplete="off">
  </details>
  <button type="submit">Connect</button>
  <button type="button" id="back" onclick="window.location='/'">Back</button>
 </form>
 <div id="msg"></div>
 <div class="note">Use a 2.4 GHz network. Press the BOOT button on the board to return to this setup mode.</div>
</div>
<script>
const msg=document.getElementById('msg');
function pollStatus(n){
 if(n>40){msg.innerText='No result. Check the Serial Monitor.';return}
 fetch('/status').then(r=>r.json()).then(s=>{
  if(s.state==='connected'){
   msg.innerHTML='✅ Connected! New IP: <b>'+s.ip+'</b><br>'+(s.mqtt?'CoreIOT: connected<br>':'')+
    'Join your phone to the same Wi-Fi as the router, then open http://'+s.ip;
  }else if(s.state==='failed'){
   msg.innerText='❌ Connection failed (wrong password or router not found). Try again.';
  }else{setTimeout(()=>pollStatus(n+1),1000)}
 }).catch(()=>setTimeout(()=>pollStatus(n+1),1000)); // the AP may blink while it changes channel: keep trying
}
document.getElementById('wifiForm').onsubmit=function(e){
 e.preventDefault();
 let q='/connect?ssid='+encodeURIComponent(document.getElementById('ssid').value)+
  '&pass='+encodeURIComponent(document.getElementById('pass').value)+
  '&host='+encodeURIComponent(document.getElementById('host').value.trim())+
  '&port='+encodeURIComponent(document.getElementById('port').value.trim())+
  '&token='+encodeURIComponent(document.getElementById('token').value.trim());
 msg.innerText='Sending request...';
 fetch(q).then(r=>r.text()).then(t=>{msg.innerText=t+' (waiting for the result)';pollStatus(0)})
  .catch(()=>{msg.innerText='Could not send the request. Try again.'});
};
</script></body></html>)HTML";

// ================= JSON helpers and handlers =================
static String jsonEsc(const String &in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    const char c = in[i];
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if ((uint8_t)c < 0x20) { out += ' '; }
    else out += c;
  }
  return out;
}

static void sendState() {
  const char *state = "still";
  const float spread = gMax - gMin;
  if (spread >= 1.0f) state = "strong";
  else if (spread >= 0.15f) state = "move";
  const CloudStatus c = cloudStatus();

  String j;
  j.reserve(420);
  char buf[300];
  snprintf(buf, sizeof(buf),
    "{\"up\":%lu,\"hr\":%s,\"bpm\":%d,\"spo2\":%d,\"finger\":%s,\"ir\":%ld,"
    "\"min\":%.2f,\"max\":%.2f,\"score\":%.2f,\"state\":\"%s\",\"alarm\":%s,\"wifi\":%s,\"cloud\":%s,\"falls\":[",
    (unsigned long)millis(), heartRateReady() ? "true" : "false", heartRateBpm(), heartRateSpo2(),
    heartRateFinger() ? "true" : "false", heartRateIr(),
    gMin, gMax, gScore, state, gAlarm ? "true" : "false",
    c.wifiUp ? "true" : "false", c.mqttUp ? "true" : "false");
  j = buf;
  for (uint8_t i = 0; i < gFallCount; i++) { if (i) j += ","; j += String((unsigned long)gFalls[i]); }
  j += "],\"ssid\":\"" + jsonEsc(c.ssid) + "\",\"ip\":\"" + c.ip + "\"}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", j);
}

// Same flow as the lab: handler only records the request; the cloud task changes the Wi-Fi mode.
static void handleConnect() {
  cloudRequestConnect(server.arg("ssid"), server.arg("pass"), server.arg("host"),
                      (uint16_t)server.arg("port").toInt(), server.arg("token"));
  server.send(200, "text/plain", "Connecting....");
}

static void handleStatus() {
  const CloudStatus c = cloudStatus();
  const char *st = "idle";
  if (c.state == CLOUD_CONNECTING) st = "connecting";
  else if (c.state == CLOUD_CONNECTED) st = "connected";
  else if (c.state == CLOUD_FAILED) st = "failed";
  String j = String("{\"state\":\"") + st + "\",\"ip\":\"" + c.ip + "\",\"mqtt\":" + (c.mqttUp ? "true" : "false") + "}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", j);
  if (c.state == CLOUD_CONNECTED) cloudMarkDelivered();   // page now knows the IP: the AP may be switched off
}

void webBegin() {
  server.on("/", HTTP_GET, [] { server.send_P(200, "text/html; charset=utf-8", MAIN_PAGE); });
  server.on("/settings", HTTP_GET, [] { server.send_P(200, "text/html; charset=utf-8", SETTINGS_PAGE); });
  server.on("/logo.png", HTTP_GET, [] {
    server.sendHeader("Cache-Control", "max-age=86400");
    server.send_P(200, "image/png", (PGM_P)LOGO_PNG, LOGO_PNG_LEN);
  });
  server.on("/api/state", HTTP_GET, sendState);
  server.on("/api/ack", HTTP_GET, [] { gAlarm = false; server.send(200, "text/plain", "ok"); });
  server.on("/connect", HTTP_GET, handleConnect);
  server.on("/status", HTTP_GET, handleStatus);
  server.onNotFound([] { server.send(404, "text/plain", "not found"); });
  server.begin();
}

void webLoop() { server.handleClient(); }

void webOnWindow(float minG, float maxG, float score) { gMin = minG; gMax = maxG; gScore = score; }

void webOnFall(uint32_t uptimeMs) {
  gAlarm = true;
  const uint8_t keep = sizeof(gFalls) / sizeof(gFalls[0]);
  uint8_t n = gFallCount < keep ? gFallCount : keep - 1;
  for (uint8_t i = n; i > 0; i--) gFalls[i] = gFalls[i - 1];
  gFalls[0] = uptimeMs;
  if (gFallCount < keep) gFallCount++;
}
