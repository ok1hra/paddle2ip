// settings.cpp — persistent configuration in NVS ("paddle2ip" namespace).
//
// NVS writes stall the flash cache on BOTH cores, i.e. also the keyer task.
// Callers therefore save only while the keyer is idle (see ui.cpp).
#include "shared.h"
#include <Preferences.h>

Settings g_set;

void settings_defaults() {
  memset(&g_set, 0, sizeof(g_set));
  g_set.srv.port = 5690;
  for (int i = 0; i < WIFI_SLOTS; i++) g_set.slotSrv[i].port = 5690;
  strcpy(g_set.webPass, WEB_PASS_DEFAULT);
  g_set.wpm      = 22;
  g_set.toneHz   = 600;
  g_set.vol      = 80;
  g_set.mode     = 'B';
  g_set.swap     = false;
  g_set.skEnable = false;
  g_set.hpEnable = false;
  g_set.rot180   = false;
  g_set.usbNet   = false;
}

static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// 32 hex chars -> 16 bytes. All-zero is rejected (= "not configured" in OI3).
bool settings_parse_key(const char* hex, uint8_t out[16]) {
  if (!hex || strlen(hex) != 32) return false;
  uint8_t k[16], any = 0;
  for (int i = 0; i < 16; i++) {
    int hi = hexval(hex[2 * i]), lo = hexval(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    k[i] = (uint8_t)((hi << 4) | lo);
    any |= k[i];
  }
  if (!any) return false;
  memcpy(out, k, 16);
  return true;
}

void settings_key_hex(const uint8_t key[16], char out[33]) {
  for (int i = 0; i < 16; i++) sprintf(out + 2 * i, "%02x", key[i]);
}

SrvCfg& srv_cur() {
  int8_t k = usbnet_up() ? -1 : wlan_slot();
  return (k >= 0 && g_set.own[k]) ? g_set.slotSrv[k] : g_set.srv;
}

static uint32_t clampu(uint32_t v, uint32_t lo, uint32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

// NVS keys: "host", "port", ... for the default server, "host0", "port0", ... for slot 0
static void load_srv(Preferences& p, SrvCfg& s, const char* sfx) {
  char k[12];
  snprintf(k, sizeof(k), "host%s", sfx);  if (p.isKey(k)) p.getString(k, s.host, sizeof(s.host));
  snprintf(k, sizeof(k), "port%s", sfx);  s.port = p.getUShort(k, s.port);
  snprintf(k, sizeof(k), "key%s", sfx);   bool k16 = p.isKey(k) && p.getBytes(k, s.key, 16) == 16;
  snprintf(k, sizeof(k), "keyset%s", sfx); s.keySet = k16 && p.getBool(k, false);
  snprintf(k, sizeof(k), "delay%s", sfx); s.delayMs = p.getUShort(k, s.delayMs);
  if (s.delayMs != 0) s.delayMs = clampu(s.delayMs, 10, DELAY_MAX);
}

static void save_srv(Preferences& p, const SrvCfg& s, const char* sfx) {
  char k[12];
  snprintf(k, sizeof(k), "host%s", sfx);   p.putString(k, s.host);
  snprintf(k, sizeof(k), "port%s", sfx);   p.putUShort(k, s.port);
  snprintf(k, sizeof(k), "key%s", sfx);    p.putBytes(k, s.key, 16);
  snprintf(k, sizeof(k), "keyset%s", sfx); p.putBool(k, s.keySet);
  snprintf(k, sizeof(k), "delay%s", sfx);  p.putUShort(k, s.delayMs);
}

void settings_load() {
  settings_defaults();
  Preferences p;
  if (!p.begin("paddle2ip", true)) return;            // first boot: namespace does not exist yet
  for (int i = 0; i < WIFI_SLOTS; i++) {
    char k[8];
    snprintf(k, sizeof(k), "ssid%d", i);
    if (p.isKey(k)) p.getString(k, g_set.ssid[i], sizeof(g_set.ssid[i]));
    snprintf(k, sizeof(k), "pass%d", i);
    if (p.isKey(k)) p.getString(k, g_set.pass[i], sizeof(g_set.pass[i]));
    snprintf(k, sizeof(k), "own%d", i);
    g_set.own[i] = p.getBool(k, false);
    snprintf(k, sizeof(k), "%d", i);
    load_srv(p, g_set.slotSrv[i], k);
  }
  load_srv(p, g_set.srv, "");
  if (p.isKey("webpass")) p.getString("webpass", g_set.webPass, sizeof(g_set.webPass));
  g_set.wpm     = clampu(p.getUChar("wpm", g_set.wpm), WPM_MIN, WPM_MAX);
  g_set.toneHz  = clampu(p.getUShort("tone", g_set.toneHz), TONE_MIN, TONE_MAX);
  g_set.vol     = clampu(p.getUChar("vol2", g_set.vol), VOL_MIN, VOL_MAX);
  char m        = (char)p.getUChar("mode", g_set.mode);
  g_set.mode    = (m == 'A') ? 'A' : 'B';
  g_set.swap    = p.getBool("swap", g_set.swap);
  g_set.skEnable = p.getBool("sk", g_set.skEnable);
  g_set.hpEnable = p.getBool("hp", g_set.hpEnable);
  g_set.rot180   = p.getBool("rot", g_set.rot180);
  g_set.usbNet   = p.getBool("usbnet", g_set.usbNet);
  p.end();
  if (strlen(g_set.webPass) < 8) strcpy(g_set.webPass, WEB_PASS_DEFAULT);
}

void settings_save() {
  Preferences p;
  if (!p.begin("paddle2ip", false)) return;
  for (int i = 0; i < WIFI_SLOTS; i++) {
    char k[8];
    snprintf(k, sizeof(k), "ssid%d", i); p.putString(k, g_set.ssid[i]);
    snprintf(k, sizeof(k), "pass%d", i); p.putString(k, g_set.pass[i]);
    snprintf(k, sizeof(k), "own%d", i);  p.putBool(k, g_set.own[i]);
    snprintf(k, sizeof(k), "%d", i);     save_srv(p, g_set.slotSrv[i], k);
  }
  save_srv(p, g_set.srv, "");
  p.putString("webpass", g_set.webPass);
  p.putUChar("wpm", g_set.wpm);
  p.putUShort("tone", g_set.toneHz);
  p.putUChar("vol2", g_set.vol);   // "vol" was the raw duty 0-50
  p.putUChar("mode", (uint8_t)g_set.mode);
  p.putBool("swap", g_set.swap);
  p.putBool("sk", g_set.skEnable);
  p.putBool("hp", g_set.hpEnable);
  p.putBool("rot", g_set.rot180);
  p.putBool("usbnet", g_set.usbNet);
  p.end();
}
