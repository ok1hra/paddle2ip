// web.cpp — configuration page.
//
// Login: HTTP basic auth, user WEB_USER, password = webPass. Requests that come
// in through the Paddle2IP AP need no login: joining that AP already took the
// same password (WPA2), and phone captive-portal windows cannot do basic auth.
// In AP mode every unknown URL redirects to the page (captive portal), so a
// phone opens it by itself after joining the AP.
//
// WiFi and web passwords and the shared key are filled into the form (hidden,
// an eye button shows them), so the key can be copied into oi3.cfg later.
// Plain HTTP: the key crosses the local network on every page load (accepted).
//
// mDNS: the page is also at http://paddle2ip.local, over WiFi, the AP and the
// USB network alike (the USB netif uses the ETH key, see usbnet.cpp).
//
// Every WiFi network has a collapsed block of server settings: by default it
// inherits the Server section (also used over the USB network), "own server"
// gives it its own host, port, key and delay (prefilled from the default).
//
// Save answers with a redirect to the form (post/redirect/get, the result is
// shown there once), so the browser does not stay on /save. A reboot or an AP
// restart (new password) waits until the answer has gone out.
#include "shared.h"
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>

static WebServer server(80);
static volatile bool peerChanged = false;
static String   notice;                          // shown once on the next form load
static uint8_t  later = 0;                       // LATER_* after the answer is sent
static uint32_t laterMs = 0;
enum { LATER_NONE, LATER_AP, LATER_REBOOT };

bool web_take_peer_changed() { bool c = peerChanged; peerChanged = false; return c; }

static String esc(const char* s) {
  String o;
  for (; *s; s++) {
    switch (*s) {
      case '&': o += F("&amp;"); break;
      case '<': o += F("&lt;"); break;
      case '>': o += F("&gt;"); break;
      case '"': o += F("&quot;"); break;
      case '\'': o += F("&#39;"); break;
      default: o += *s;
    }
  }
  return o;
}

static String json_str(const char* s) {
  String o = "\"";
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') { o += '\\'; o += *s; }
    else if ((uint8_t)*s < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", (uint8_t)*s); o += b; }
    else o += *s;
  }
  return o + "\"";
}

static bool from_ap() { return wlan_is_ap_client(server.client().localIP()); }

// Captive portal: a request for a foreign host through the AP -> our page.
static bool captive() {
  if (!from_ap()) return false;
  String ip = WiFi.softAPIP().toString();
  if (server.hostHeader() == ip) return false;
  server.sendHeader("Location", "http://" + ip + "/", true);
  server.send(302, "text/plain", "");
  return true;
}

static bool auth() {
  if (from_ap()) return true;
  if (server.authenticate(WEB_USER, g_set.webPass)) return true;
  server.requestAuthentication(BASIC_AUTH, "Paddle2IP");
  return false;
}

static const char HEAD[] PROGMEM =
  "<!doctype html><html><head><meta charset=utf-8>"
  "<meta name=viewport content='width=device-width,initial-scale=1'><title>Paddle2IP</title>"
  "<style>body{font-family:sans-serif;max-width:34em;margin:1em auto;padding:0 1em}"
  "label{display:block;margin-top:.6em}input,select{width:100%;padding:.3em;box-sizing:border-box}"
  "input[type=checkbox]{width:auto}fieldset{margin-top:1em}code{word-break:break-all}"
  "button{margin-top:1em;padding:.5em 1.2em}.pw{display:flex;gap:.3em}.pw button{margin:0;padding:0 .7em}"
  "#nets div{padding:.35em;border-bottom:1px solid #ccc;cursor:pointer}#nets div:hover{background:#eef}"
  "#nets span{float:right;color:#666}"
  ".r{margin-top:.6em}.r label{display:flex;align-items:center;gap:.4em;margin-top:.3em}"
  ".r label>span:first-child{flex:0 0 5.5em}.r label>input,.r .pw{flex:1}.r input[type=checkbox]{flex:none}"
  "details{margin:.3em 0 0 .4em}summary{cursor:pointer;color:#06c}fieldset.s{border:0;margin:0;padding:0 0 .3em}</style>"
  "<script>function eye(b){var i=b.parentNode.firstElementChild;i.type=i.type=='password'?'text':'password'}"
  // new random key in the browser (getRandomValues works without HTTPS), shown for copying
  "function gen(b){var a=new Uint8Array(16),s='';crypto.getRandomValues(a);"
  "for(var j=0;j<16;j++)s+=(a[j]<16?'0':'')+a[j].toString(16);var i=b.parentNode.firstElementChild;i.value=s;i.type='text'}"
  // own server settings of a WiFi slot: a never used block starts as a copy of the default
  "var SF=['host','port','key','delay'];function own(i){var on=document.getElementById('own'+i).checked;"
  "document.getElementById('srv'+i).disabled=!on;document.getElementById('sum'+i).textContent='Server: '+(on?'own':'default');"
  "if(on&&!document.getElementById('host'+i).value)SF.forEach(function(n){document.getElementById(n+i).value=document.getElementById(n).value})}</script>"
  "</head><body><h2 id=title>Paddle2IP</h2>"
  // newer release? The browser asks the web flasher (manifest.json written by
  // release.sh), so Paddle2IP itself needs no internet; offline = no warning.
  // FW_REV is YYYYMMDD[.N] -> compare as YYYYMMDD * 1000 + N.
  "<script>(function(){function v(s){var p=String(s).split('.');return(+p[0]||0)*1000+(+p[1]||0)}"
  "fetch('" FLASH_URL "manifest.json?'+Date.now(),{cache:'no-store'}).then(function(r){return r.json()})"
  ".then(function(m){if(v(m.version)<=v('" FW_REV "'))return;var a=document.createElement('a');"
  "a.href='" FLASH_URL "';a.target='_blank';a.style.cssText='display:block;font-size:.6em;color:#c00';"
  "a.textContent='\u26a0 newer firmware '+m.version+' available (running " FW_REV "), update with the web flasher';"
  "document.getElementById('title').appendChild(a);document.title='\u26a0 '+document.title})"
  ".catch(function(){})})()</script>";

static void field(String& h, const char* label, const char* name, const String& value,
                  const char* type = "text", const char* extra = "") {
  h += F("<label><span>"); h += label; h += F("</span>");
  h += F("<input type="); h += type; h += F(" name="); h += name; h += F(" id="); h += name;
  h += F(" value=\""); h += value; h += F("\" "); h += extra; h += F("></label>");
}

// password input with a show/hide button (and one for a new random key)
static void pwfield(String& h, const char* label, const char* name, const String& value, const char* extra = "",
                    bool genBtn = false) {
  h += F("<label><span>"); h += label; h += F("</span>");
  h += F("<span class=pw><input type=password name="); h += name; h += F(" id="); h += name;
  h += F(" value=\""); h += value; h += F("\" autocomplete=off "); h += extra;
  h += F("><button type=button onclick=eye(this) title='show / hide'>&#128065;</button>");
  if (genBtn) h += F("<button type=button onclick=gen(this) title='new random key'>new</button>");
  h += F("</span></label>");
}

static void check(String& h, const char* label, const char* name, bool on, const char* extra = "") {
  h += F("<label><input type=checkbox name="); h += name; h += F(" id="); h += name; h += on ? F(" checked ") : F(" ");
  h += extra; h += F("> "); h += label; h += F("</label>");
}

// server fields, names with sfx: "" = the default server, "0".. = WiFi slot
static void srv_fields(String& h, const SrvCfg& S, const char* sfx, bool row) {
  char n[12], hex[33] = "";
  snprintf(n, sizeof(n), "host%s", sfx);
  field(h, row ? "Server" : "Server IP or hostname", n, esc(S.host));
  snprintf(n, sizeof(n), "port%s", sfx);
  field(h, row ? "UDP port" : "UDP port (RkeyPort)", n, String(S.port), "number", "min=1 max=65535");
  if (S.keySet) settings_key_hex(S.key, hex);
  snprintf(n, sizeof(n), "key%s", sfx);
  if (row) pwfield(h, S.keySet ? "Key" : "Key (NOT SET)", n, hex, "maxlength=32 placeholder='32 hex, empty = keep'", true);
  else {
    h += F("<label>Shared key (RkeyKey): <b>");
    h += S.keySet ? F("set") : F("NOT SET");
    h += F("</b></label>");
    pwfield(h, "", n, hex, "maxlength=32 placeholder='32 hex chars, empty = keep'");
  }
  snprintf(n, sizeof(n), "delay%s", sfx);
  field(h, row ? "Delay ms" : "Playout delay D ms (0 = server default, OI3 RkeyDelayMs; LAN 30, internet 80-150, LTE 200+)",
        n, String(S.delayMs), "number", "min=0 max=1000");
}

// network list (scan): a click fills the focused slot if it is empty, else
// the first empty slot, else the focused one
static const char NETS_JS[] PROGMEM =
  "<script>var slot=0;function $(i){return document.getElementById(i)}"
  "for(let i=0;i<SLOTS;i++){$('ssid'+i).onfocus=function(){slot=i}}"
  "function pick(s){var k=slot;if($('ssid'+slot).value){for(let i=0;i<SLOTS;i++){if(!$('ssid'+i).value){k=i;break}}}"
  "$('ssid'+k).value=s;$('pass'+k).value='';$('pass'+k).focus()}"
  "function show(j){var d=$('nets');d.innerHTML='';"
  "j.nets.forEach(function(n){var e=document.createElement('div');e.textContent=n.s+(n.o?' (open)':'');"
  "var r=document.createElement('span');r.textContent=n.r+' dBm ch'+n.c;e.appendChild(r);"
  "e.onclick=function(){pick(n.s)};d.appendChild(e)});"
  "if(!j.nets.length)d.textContent=j.scanning?'scanning...':'no networks (press Scan)';"
  "if(j.scanning)setTimeout(function(){poll(0)},1500)}"
  "function poll(st){fetch('/scan'+(st?'?start=1':'')).then(function(r){return r.json()}).then(show)}"
  "poll(AUTOSCAN)</script>";

static void handle_root() {
  if (captive() || !auth()) return;
  bool ap = from_ap();
  String h = FPSTR(HEAD);
  h += F("<p>"); h += FW_VERSION; h += F(" &middot; ");
  h += WiFi.isConnected() ? ("WiFi " + esc(WiFi.SSID().c_str()) + " " + WiFi.localIP().toString()) : String(F("WiFi not connected"));
  if (wlan_ap_on()) { h += F(" &middot; AP "); h += esc(wlan_ap_name()); }
  if (usbnet_active()) { h += F(" &middot; USB "); h += usbnet_up() ? usbnet_ip().toString() : String(F("no address")); }
  h += F(" &middot; <a href=/status>status</a></p>");
  h += notice; notice = "";
  h += F("<form method=post action=/save>");

  h += F("<fieldset><legend>WiFi networks (the strongest one in range is used)</legend>"
         "<div id=nets>&hellip;</div><button type=button onclick=poll(1)>Scan</button>");
  for (int i = 0; i < WIFI_SLOTS; i++) {
    char n[8], l[24], sfx[4], js[20];
    const SrvCfg& S = g_set.slotSrv[i];
    h += F("<div class=r>");
    snprintf(l, sizeof(l), "%d. SSID", i + 1);
    snprintf(n, sizeof(n), "ssid%d", i);
    field(h, l, n, esc(g_set.ssid[i]), "text", "maxlength=32");
    snprintf(n, sizeof(n), "pass%d", i);
    pwfield(h, "Password", n, esc(g_set.pass[i]), "maxlength=64");
    // collapsed: own server settings or the default
    h += F("<details><summary id=sum"); h += i; h += F(">Server: ");
    if (g_set.own[i]) { h += F("own "); h += esc(S.host); h += ':'; h += S.port; }
    else h += F("default");
    h += F("</summary>");
    snprintf(n, sizeof(n), "own%d", i);
    snprintf(js, sizeof(js), "onchange=own(%d)", i);
    check(h, "own server settings (off = the Server section below)", n, g_set.own[i], js);
    h += F("<fieldset class=s id=srv"); h += i; h += g_set.own[i] ? F(">") : F(" disabled>");
    snprintf(sfx, sizeof(sfx), "%d", i);
    srv_fields(h, S, sfx, true);
    h += F("</fieldset></details></div>");
  }
  h += F("</fieldset><fieldset><legend>Server (OI3), default for every network and the USB network</legend>");
  srv_fields(h, g_set.srv, "", false);
  h += F("</fieldset><fieldset><legend>Keyer</legend>");
  field(h, "WPM", "wpm", String(g_set.wpm), "number", "min=5 max=60");
  field(h, "Sidetone Hz", "tone", String(g_set.toneHz), "number", "min=300 max=1200");
  field(h, "Volume 0-100 (2 dB per 5, 100 = max, 0 = off)", "vol", String(g_set.vol), "number", "min=0 max=100");
  h += F("<label>Iambic mode<select name=mode><option");
  h += (g_set.mode == 'A') ? F(" selected") : F("");
  h += F(">A</option><option");
  h += (g_set.mode == 'B') ? F(" selected") : F("");
  h += F(">B</option></select></label>");
  check(h, "Swap paddles (dit = G1, dah = G2)", "swap", g_set.swap);
  check(h, "Straight key on Port A G13", "sk", g_set.skEnable);
  check(h, "Headphone tone on Port A G15 (reboot)", "hp", g_set.hpEnable);
  check(h, "Display rotated 180&deg;", "rot", g_set.rot180);
  h += F("</fieldset><fieldset><legend>USB</legend>");
  check(h, "Network over USB: a computer that shares its connection carries the traffic, "
           "WiFi is off meanwhile (offered on the display when a computer is plugged in; "
           "off = serial console, needed for the web flasher)", "usbnet", g_set.usbNet);
  h += F("<p>Computer interface MAC <code>"); h += usbnet_host_mac();
  h += F("</code>, Linux: <code>nmcli con add type ethernet con-name paddle2ip ifname '*' ethernet.mac-address ");
  h += usbnet_host_mac(); h += F(" ipv4.method shared ipv6.method ignore</code></p>");
  h += F("</fieldset><fieldset><legend>Login</legend><p>Web user <b>" WEB_USER "</b>. "
         "The password is also the password of the setup AP.</p>");
  pwfield(h, "Password (8-32 chars)", "webpass", esc(g_set.webPass), "minlength=8 maxlength=32");
  h += F("</fieldset><button>Save</button></form>"
         "<form method=post action=/genkey onsubmit=\"return confirm('Replace the shared key? The server (OI3 RkeyKey) must get the new key too.')\">"
         "<button>Generate new default key</button></form>");
  h += F("<p>Firmware update: <a href=" FLASH_URL " target=_blank>web flasher</a> "
         "(Chrome / Edge, Dial on USB; the settings are kept) &middot; <a href=" FW_URL " target=_blank>GitHub</a></p>");
  h += F("<script>var AUTOSCAN="); h += ap ? '1' : '0'; h += F(",SLOTS=" STR(WIFI_SLOTS) ";</script>");
  h += FPSTR(NETS_JS);
  h += F("</body></html>");
  server.send(200, "text/html", h);
}

static void handle_scan() {
  if (!auth()) return;
  if (server.hasArg("start")) wlan_scan_start();
  WlanNet n[20];
  uint8_t k = wlan_nets(n, 20);
  String j = F("{\"scanning\":");
  j += wlan_scanning() ? F("true") : F("false");
  j += F(",\"nets\":[");
  for (uint8_t i = 0; i < k; i++) {
    if (i) j += ',';
    j += F("{\"s\":"); j += json_str(n[i].ssid);
    j += F(",\"r\":"); j += n[i].rssi;
    j += F(",\"c\":"); j += n[i].ch;
    j += F(",\"o\":"); j += n[i].open ? '1' : '0';
    j += '}';
  }
  j += F("]}");
  server.send(200, "application/json", j);
}

static bool copy_arg(const char* name, char* dst, size_t n, bool trim) {
  if (!server.hasArg(name)) return false;
  String v = server.arg(name);
  if (trim) v.trim();
  if (strcmp(dst, v.c_str()) == 0) return false;
  strlcpy(dst, v.c_str(), n);
  return true;
}

// server fields (see srv_fields); a malformed key is reported in msg
static void parse_srv(SrvCfg& s, const char* sfx, const char* what, String& msg) {
  char n[12];
  snprintf(n, sizeof(n), "host%s", sfx);
  if (copy_arg(n, s.host, sizeof(s.host), true)) peerChanged = true;
  snprintf(n, sizeof(n), "port%s", sfx);
  long p = server.arg(n).toInt();
  if (p >= 1 && p <= 65535) s.port = (uint16_t)p;
  snprintf(n, sizeof(n), "key%s", sfx);
  String v = server.arg(n); v.trim();
  if (v.length()) {
    if (settings_parse_key(v.c_str(), s.key)) s.keySet = true;
    else { msg += F("<p style=color:red>"); msg += what; msg += F(" ignored: needs 32 hex chars, not all zero.</p>"); }
  }
  snprintf(n, sizeof(n), "delay%s", sfx);
  long d = server.arg(n).toInt();
  s.delayMs = (d <= 0) ? 0 : (uint16_t)constrain(d, 10, DELAY_MAX);
}

static void handle_save() {
  if (!auth()) return;
  bool reboot = false, apRestart = false;
  String v, msg;

  for (int i = 0; i < WIFI_SLOTS; i++) {
    char n[8];
    snprintf(n, sizeof(n), "ssid%d", i);
    if (copy_arg(n, g_set.ssid[i], sizeof(g_set.ssid[i]), true)) reboot = true;
    snprintf(n, sizeof(n), "pass%d", i);
    if (copy_arg(n, g_set.pass[i], sizeof(g_set.pass[i]), false)) reboot = true;
    // own server: a disabled (inheriting) block is not sent, its values stay stored
    snprintf(n, sizeof(n), "own%d", i);
    bool own = server.hasArg(n) && g_set.ssid[i][0];
    if (own != g_set.own[i]) { g_set.own[i] = own; peerChanged = true; }
    if (own) {
      char sfx[4], what[16];
      snprintf(sfx, sizeof(sfx), "%d", i);
      snprintf(what, sizeof(what), "WiFi %d key", i + 1);
      parse_srv(g_set.slotSrv[i], sfx, what, msg);
    }
    if (!g_set.ssid[i][0]) { g_set.pass[i][0] = 0; memset(&g_set.slotSrv[i], 0, sizeof(SrvCfg)); g_set.slotSrv[i].port = 5690; }
  }
  parse_srv(g_set.srv, "", "Key", msg);

  long w = server.arg("wpm").toInt();   if (w) g_set.wpm = constrain(w, WPM_MIN, WPM_MAX);
  long t = server.arg("tone").toInt();  if (t) { g_set.toneHz = constrain(t, TONE_MIN, TONE_MAX); keyer_set_tone(g_set.toneHz); }
  if (server.arg("vol").length()) g_set.vol = constrain(server.arg("vol").toInt(), VOL_MIN, VOL_MAX);   // 0 = off
  g_set.mode = (server.arg("mode") == "A") ? 'A' : 'B';
  g_set.swap = server.hasArg("swap");
  g_set.skEnable = server.hasArg("sk");
  g_set.rot180 = server.hasArg("rot");
  bool hp = server.hasArg("hp");
  if (hp != g_set.hpEnable) { g_set.hpEnable = hp; reboot = true; }
  // USB mode: network is offered on the display at the next plug-in (the page
  // may be coming over the USB right now); back to serial needs a reboot
  bool usbNet = server.hasArg("usbnet");
  if (usbNet != g_set.usbNet) {
    g_set.usbNet = usbNet;
    if (!usbNet && usbnet_active()) reboot = true;
  }

  v = server.arg("webpass");
  if (server.hasArg("webpass") && v != g_set.webPass) {
    if (v.length() >= 8 && v.length() < sizeof(g_set.webPass)) {
      strlcpy(g_set.webPass, v.c_str(), sizeof(g_set.webPass));
      apRestart = true;
      msg += F("<p>Login password changed.</p>");
    } else msg += F("<p style=color:red>Password ignored: 8-32 chars.</p>");
  }

  settings_save();
  later = reboot ? LATER_REBOOT : apRestart ? LATER_AP : LATER_NONE;
  laterMs = millis();
  if (!reboot) {
    notice = F("<p style=color:green><b>Saved.</b></p>"); notice += msg;
    server.sendHeader("Location", "/", true);
    server.send(303, "text/plain", "");
    return;
  }
  // back to the form once Paddle2IP answers again (any HTTP answer, a login
  // prompt included); a different network may give it another address
  String h = FPSTR(HEAD);
  h += F("<p style=color:green><b>Saved.</b></p>"); h += msg;
  h += F("<p>Rebooting&hellip; Paddle2IP joins the strongest saved network, this page returns "
         "to the settings when it is back (a different network may give it another address).</p>"
         "<script>function p(){fetch('/status',{cache:'no-store'}).then(function(){location.replace('/')},"
         "function(){setTimeout(p,2000)})}setTimeout(p,5000)</script></body></html>");
  server.send(200, "text/html", h);
}

static void handle_genkey() {
  if (!auth()) return;
  uint8_t k[16];
  do { esp_fill_random(k, sizeof(k)); } while (!(k[0] | k[1] | k[2] | k[3]));
  memcpy(g_set.srv.key, k, 16);
  g_set.srv.keySet = true;
  settings_save();
  char hex[33];
  settings_key_hex(g_set.srv.key, hex);
  String h = FPSTR(HEAD);
  h += F("<p>New key stored in Paddle2IP. Put this line into <b>oi3.cfg</b> on the OI3 SD card "
         "(the key stays visible on the setup page and via the serial command <code>key</code>):</p>"
         "<p><code>[RkeyKey="); h += hex; h += F("]");
  h += F("</code></p><p><a href=/>Back</a></p></body></html>");
  server.send(200, "text/html", h);
}

static void handle_status() {
  if (!auth()) return;
  LinkState L; net_get(&L);
  char s[448];
  snprintf(s, sizeof(s),
    "{\"wifi\":%d,\"usb\":%d,\"peer\":%d,\"fresh\":%d,\"sessionOk\":%d,\"flags\":%u,\"freqHz\":%lu,\"civMode\":%u,"
    "\"seqLevel\":%u,\"delayMs\":%u,\"lateEv\":%u,\"lostEv\":%u,\"rttUs\":%ld,\"rttMinUs\":%ld,"
    "\"upLossPct\":%d,\"dnLossPct\":%d,\"badTag\":%lu,\"txPkts\":%lu,\"session\":%u,\"wpm\":%u}",
    L.wifi, L.usb, L.peer, L.fresh, L.sessionOk, L.flags, (unsigned long)L.freqHz, L.civMode,
    L.seqLevel, L.delayMs, L.lateEv, L.lostEv, (long)L.rttUs, (long)L.rttMinUs,
    L.upLossPct == 255 ? -1 : L.upLossPct, L.dnLossPct == 255 ? -1 : L.dnLossPct,
    (unsigned long)L.badTag, (unsigned long)L.txPkts, net_session(), g_set.wpm);
  server.send(200, "application/json", s);
}

void web_begin() {
  server.on("/", HTTP_GET, handle_root);
  server.on("/save", HTTP_POST, handle_save);
  server.on("/genkey", HTTP_POST, handle_genkey);
  server.on("/scan", HTTP_GET, handle_scan);
  server.on("/status", HTTP_GET, handle_status);
  server.onNotFound([] {
    if (!captive()) server.send(404, "text/plain", "not found");   // captive-portal probes land here
  });
  server.begin();
  if (MDNS.begin(HOSTNAME)) MDNS.addService("http", "tcp", 80);
}

void web_loop() {
  server.handleClient();
  if (later && millis() - laterMs > 1000) {      // the answer is out, the socket closed
    if (later == LATER_REBOOT) ESP.restart();
    wlan_ap_restart();
    later = LATER_NONE;
  }
}
