// shared.h — pins, settings and the interfaces between the three tasks.
//
//   core 1  keyer task  (1 ms tick)  paddle -> iambic -> sidetone + edge ring
//   core 0  net task    (1 ms poll)  edge ring -> KEY packets, STATUS -> link state
//   core 0  ui task                  display, encoder, button, web config, NVS, USB network
#pragma once
#include <Arduino.h>
#include "version.h"

#define FW_VERSION "Paddle2IP " FW_REV
#define FW_URL     "https://github.com/ok1hra/paddle2ip"
#define USB_DOC_URL FW_URL "#usb-network"                    // README: setup of the computer
#define FLASH_URL  "https://ok1hra.github.io/paddle2ip/"   // web flasher (release.sh, gh-pages)

// ---------------- pins (M5Dial v1.1) ----------------
#define PIN_DIT    2    // Port B G2  (paddle common -> GND)
#define PIN_DAH    1    // Port B G1
#define PIN_SK     13   // Port A G13 optional straight key (to GND)
#define PIN_HP     15   // Port A G15 optional PWM tone for headphones (via RC)
#define PIN_BUZZ   3    // internal buzzer
#define PIN_ENC_A  41
#define PIN_ENC_B  40

// PCNT counts per encoder detent (x4 quadrature decoding). Verify on hardware.
#define ENC_COUNTS_PER_DETENT 4
#define ENC_DIRECTION (-1)      // +1 / -1: clockwise = increase

#define HOSTNAME         "paddle2ip"   // DHCP host name and mDNS name
#define MDNS_URL         "http://" HOSTNAME ".local"
#define WEB_USER         "admin"
#define WEB_PASS_DEFAULT "paddle2ip"
#define WIFI_SLOTS       4
#define STR_(x) #x
#define STR(x)  STR_(x)          // number macro -> string literal (web page JS)

// ---------------- settings (NVS) ----------------
struct SrvCfg {
  char     host[64];       // server (OI3) IP or hostname
  uint16_t port;           // server UDP port (OI3: RkeyPort)
  uint8_t  key[16];        // shared SipHash key (= RkeyKey in oi3.cfg)
  bool     keySet;
  uint16_t delayMs;        // requested playout delay, 0 = server default (OI3: RkeyDelayMs)
};

struct Settings {
  char     ssid[WIFI_SLOTS][33];   // empty = slot unused
  char     pass[WIFI_SLOTS][65];
  bool     own[WIFI_SLOTS];        // the slot uses slotSrv[], else it inherits srv
  SrvCfg   slotSrv[WIFI_SLOTS];
  SrvCfg   srv;            // default server: USB network and the WiFi slots that inherit
  char     webPass[33];    // web UI password, also the setup AP password
  // live (encoder) values, read by the keyer task
  volatile uint8_t  wpm;
  volatile uint16_t toneHz;
  volatile uint8_t  vol;   // buzzer duty 0..50 %, 0 = off
  volatile char     mode;  // 'A' / 'B'
  volatile bool     swap;  // swap dit/dah paddle
  volatile bool     skEnable;   // straight key on PIN_SK
  volatile bool     hpEnable;   // tone on PIN_HP
  volatile bool     rot180;     // display upside down
  bool     usbNet;         // USB mode offered when a computer is plugged in: network (else serial)
};
extern Settings g_set;

void settings_load();
void settings_save();
void settings_defaults();
bool settings_parse_key(const char* hex, uint8_t out[16]);
void settings_key_hex(const uint8_t key[16], char out[33]);   // 32 hex chars
// Server settings of the network in use (any task): the joined WiFi slot's own
// settings, else the default (also over the USB network).
SrvCfg& srv_cur();

#define WPM_MIN 5
#define WPM_MAX 60
#define TONE_MIN 300
#define TONE_MAX 1200
#define VOL_MIN 0                // 0 = sidetone off
#define VOL_MAX 100              // 100 = 50 % duty, -2 dB per 5 (keyer.cpp)
#define DELAY_MAX 1000

// WiFi signal quality on the display
#define RSSI_GOOD  (-65)        // >= : green
#define RSSI_EDGE  (-75)        // >= : orange (at the edge), below: red (drop-outs likely)

// ---------------- keyer (keyer.cpp, core 1) ----------------
void     keyer_begin(TaskHandle_t notifyOnEdge);
void     keyer_set_tone(uint16_t hz);           // any task
// Edges for the next KEY packet: those of the last 500 ms (max 8), and always
// the key-down of a mark that still runs. A paddle mark's key-up is in the ring
// from the mark start on (time ahead of now). Returns count, fills idx0.
uint8_t  keyer_collect(uint32_t nowUs, uint32_t* ev, uint16_t* idx0);
uint32_t keyer_idle_us(uint32_t nowUs);         // time since the last edge, 0 while keyed (0xFFFFFFFF = never)
bool     keyer_key_down();
void     keyer_send_test();                     // play "TEST" (a paddle aborts it)
bool     keyer_msg_active();
// Last max chars of the element trace ("-.-. --.- / ..."), out needs max + 1 B.
uint8_t  keyer_trace(char* out, uint8_t max);
void     keyer_trace_clear();

// ---------------- WiFi (wlan.cpp, ui task) ----------------
// Saved networks are found with ONE scan of all channels; the strongest one
// is joined directly by channel + BSSID (no trying the slots one by one).
struct WlanNet { char ssid[33]; int8_t rssi; uint8_t ch; uint8_t bssid[6]; bool open; };
void        wlan_begin(bool setupMode);
void        wlan_service();
bool        wlan_setup_mode();          // forced setup (button at boot / nothing saved)
bool        wlan_ap_on();
const char* wlan_ap_name();
void        wlan_ap_restart();          // apply a new AP password
bool        wlan_is_ap_client(IPAddress local);   // request came in through the AP
void        wlan_connect(int8_t slot);  // -1 = best saved network in the air
int8_t      wlan_slot();                // slot of the joined network, -1 = none (any task)
const char* wlan_status();              // short text for the display
bool        wlan_scan_start();          // refresh the list for the web page
void        wlan_scan_dump();           // console: print the next scan raw
bool        wlan_scanning();
// After power-on with >= 2 saved networks in range, or any plus the USB network
// on offer, the join waits for a choice: wlan_choices() lists them (slot,
// RSSI; strongest first), wlan_connect(slot) joins.
bool        wlan_choosing();
bool        wlan_boot_decided();        // the power-on scan has decided (menu or join)
uint8_t     wlan_choices(int8_t* slot, int8_t* rssi, uint8_t max);
uint8_t     wlan_nets(WlanNet* out, uint8_t max);
void        wlan_suspend(bool off);     // radio off while the USB network carries the traffic

// ---------------- USB network (usbnet.cpp, ui task) ----------------
// USB is the Serial-JTAG console by default; network mode (CDC console + NCM
// Ethernet over TinyUSB) is chosen on the display when a computer appears.
void        usbnet_early();             // first in setup(): PHY back to Serial-JTAG, crash guard
void        usbnet_service();
bool        usbnet_offered();           // a computer is plugged in, not answered yet: menu item
bool        usbnet_choosing();          // USB network / serial menu of its own (plug-in after boot)
void        usbnet_choose(bool net);    // answer; true starts network mode (until reboot)
bool        usbnet_active();            // network mode running
bool        usbnet_link();              // network mode: the computer enabled the NCM interface
bool        usbnet_fallback();          // network mode: no STATUS over USB, USB down, WiFi on
bool        usbnet_up();                // USB link with an IP address (any task)
bool        usbnet_failed();            // network mode crashed last time, this boot stays Serial
IPAddress   usbnet_ip();
const char* usbnet_host_mac();          // MAC of the computer's interface (enx...)
void        usbnet_diag(char* out, size_t n);   // link counters for the console
Stream&     con();                      // serial console: Serial-JTAG or the TinyUSB CDC

// ---------------- serial console (console.cpp, ui task) ----------------
void console_service();

// ---------------- net (net.cpp, core 0) ----------------
struct LinkState {
  bool     wifi;           // STA connected
  bool     usb;            // USB network up (has an IP address)
  bool     peer;           // server address known
  bool     valid;          // a STATUS was ever received
  bool     fresh;          // last STATUS younger than 1 s
  uint8_t  flags;          // RKEY_SF_*
  uint8_t  civMode, seqLevel;
  uint32_t freqHz;
  uint16_t delayMs, lateEv, lostEv;
  bool     sessionOk;      // OI3 echoes our session
  int32_t  rttUs;          // last RTT, -1 = unknown
  int32_t  rttMinUs;       // min over ~5 s
  uint8_t  upLossPct, dnLossPct;   // 255 = unknown
  uint32_t badTag;         // STATUS packets with a bad tag
  uint32_t txPkts;
};
TaskHandle_t net_begin();                       // creates the task, returns its handle
void     net_get(LinkState* out);
void     net_set_peer(uint32_t ipNetOrder);     // 0 = unknown
uint16_t net_session();
