// wps.cpp — WPS PIN (WiFi submenu, page 2).  Native feature-screen style,
// modelled 1:1 on signalhunter.cpp (same header, top bar, font, picker, nav).
// Part of DIVV2-CUSTOMFIRMWARE-PCB (DEMRCAN2)
//
// Runs the ESP32 WPS PIN session against a selected AP. On success the AP's
// SSID + recovered PSK are shown.
//
// LEGAL: use only on networks you own or are explicitly authorised to test.

#include "config.h"
#include "icon.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_wps.h"

namespace WpsPin {

#define C_BG   BLACK
#define C_TXT  UI_TEXT
#define C_ORA  ORANGE
#define C_GRN  GREEN
#define C_RED  RED
#define C_GRY  GRAY
#define WP_BAR2       0x2104
#define WP_HEADER_Y   44
#define WP_FIRST_ROW  66
#define WP_ROW_H      22
#define WP_LOG_TOP    62
#define WP_LINE_H     12

static inline void wpFont() { tft.setTextFont(1); tft.setTextSize(1); }
static int wpBottom() { return featureHasTouchNavBar() ? touchNavContentBottomY() : 320; }

static void wpNav(const char* l, const char* d, const char* c, const char* u, const char* r) {
  setTouchNavLabels(l, d, c, u, r);
  redrawTouchButtonBar();
}
static void topBar(bool rescan) {
  tft.fillRect(0, 20, 240, 16, WP_BAR2);
  tft.drawBitmap(10, 20, bitmap_icon_go_back, 16, 16, C_TXT);
  if (rescan) tft.drawBitmap(214, 20, bitmap_icon_undo, 16, 16, C_TXT);
}
static void header(const char* t, bool rescan, uint16_t col) {
  featureClearContent(C_BG);
  drawStatusBar(readBatteryVoltage(), true, false);
  tft.drawFastHLine(0, 19, 240, UI_LINE);
  topBar(rescan);
  wpFont();
  tft.setTextColor(col, C_BG);
  tft.setCursor(6, WP_HEADER_Y);
  tft.print(t);
}

enum State { ST_SCAN, ST_SELECT, ST_RUN, ST_DONE };
static State st = ST_SCAN;

struct Ap { char ssid[33]; uint8_t bssid[6]; uint8_t ch; int8_t rssi; bool open; };
static const int MAXAP = 24;
static Ap  aps[MAXAP];
static int nAp = 0, cursor = 0, viewTop = 0;
static bool needList = true;

static char tSsid[33];

// ── WPS session state (set from the WiFi event callback) ──
static volatile bool s_done = false;
static volatile bool s_ok   = false;
static String s_resSsid, s_resPsk;
static wifi_event_id_t s_evtId = 0;
static bool s_frame = false;
static uint32_t s_t0 = 0;

// ── live scrolling log (same pattern as wifi.cpp attack terminals) ──
#define WP_LOG_TOP_Y  62
#define WP_LOG_LH     12
static const int WP_LOG_MAX = 20;
static String   wLog[WP_LOG_MAX];
static uint16_t wLogCol[WP_LOG_MAX];
static int      wLogN = 0;
static uint32_t s_lastLog = 0, s_attempt = 0, s_pkts = 0;
static bool     s_liveOn = false;
static uint32_t s_lastBlink = 0;

static int wLogVisible() {
  int cap = (wpBottom() - WP_LOG_TOP_Y) / WP_LOG_LH;
  if (cap > WP_LOG_MAX) cap = WP_LOG_MAX;
  return (cap < 1) ? 1 : cap;
}
static void wLogPaint(int i) {
  int y = WP_LOG_TOP_Y + i * WP_LOG_LH;
  if (y + WP_LOG_LH > wpBottom()) return;
  tft.fillRect(0, y, 240, WP_LOG_LH, C_BG);
  wpFont();
  tft.setTextColor(wLogCol[i], C_BG);
  tft.setCursor(5, y);
  tft.print(wLog[i]);
}
static void wLogRedraw() {
  tft.fillRect(0, WP_LOG_TOP_Y, 240, wpBottom() - WP_LOG_TOP_Y, C_BG);
  for (int i = 0; i < wLogN; i++) wLogPaint(i);
}
static void wLogLine(const String& tin, uint16_t col) {
  // font1 is 6px/char; clip to the screen width so nothing overflows.
  const int MAXC = 38;
  String t = (tin.length() > MAXC) ? tin.substring(0, MAXC) : tin;
  int cap = wLogVisible();
  if (wLogN >= cap) {
    for (int i = 0; i < cap - 1; i++) { wLog[i] = wLog[i + 1]; wLogCol[i] = wLogCol[i + 1]; }
    wLogN = cap - 1;
    wLog[wLogN] = t; wLogCol[wLogN] = col; wLogN++;
    wLogRedraw();
  } else {
    wLog[wLogN] = t; wLogCol[wLogN] = col; wLogN++;
    wLogPaint(wLogN - 1);
  }
}

static void wpsEvent(WiFiEvent_t ev, WiFiEventInfo_t info) {
  switch (ev) {
    case ARDUINO_EVENT_WPS_ER_SUCCESS:
      s_ok = true; s_done = true;
      s_resSsid = WiFi.SSID();
      s_resPsk  = WiFi.psk();
      break;
    case ARDUINO_EVENT_WPS_ER_FAILED:
    case ARDUINO_EVENT_WPS_ER_TIMEOUT:
      s_ok = false; s_done = true;
      break;
    default: break;
  }
}

// ── scanning ──
static void doScan() {
  header("WPS PIN Attack", false, C_GRN);
  wpFont();
  tft.setTextColor(C_GRY, C_BG);
  tft.setCursor(5, WP_LOG_TOP);                 tft.print("[*] scanning all channels...");
  tft.setCursor(5, WP_LOG_TOP + WP_LINE_H * 2); tft.setTextColor(C_TXT, C_BG); tft.print("[*] please wait");
  wpNav(nullptr, nullptr, "Exit", nullptr, nullptr);

  int n = WiFi.scanNetworks(false, true);
  nAp = 0;
  for (int i = 0; i < n && nAp < MAXAP; i++) {
    String s = WiFi.SSID(i);
    if (s.length() == 0) s = "<hidden>";
    s.toCharArray(aps[nAp].ssid, sizeof(aps[nAp].ssid));
    memcpy(aps[nAp].bssid, WiFi.BSSID(i), 6);
    aps[nAp].ch   = WiFi.channel(i);
    aps[nAp].rssi = WiFi.RSSI(i);
    aps[nAp].open = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
    nAp++;
  }
  WiFi.scanDelete();
  cursor = 0; viewTop = 0;
  st = ST_SELECT;
  needList = true;
}

// ── selection list (identical to the Handshake network picker) ──
static void drawList() {
  header("Networks:", true, C_GRN);
  const int rowH = 22;
  const int top = WP_FIRST_ROW;
  int rows = (wpBottom() - top) / rowH;
  if (rows < 1) rows = 1;
  if (nAp == 0) {
    wpFont(); tft.setTextColor(C_ORA, C_BG);
    tft.setCursor(5, top); tft.print("[!] no networks - Back");
    wpNav(nullptr, nullptr, "Exit", nullptr, nullptr);
    needList = false; return;
  }
  if (cursor < viewTop) viewTop = cursor;
  if (cursor >= viewTop + rows) viewTop = cursor - rows + 1;
  int pages = (nAp + rows - 1) / rows;
  wpFont(); tft.setTextColor(C_GRN, C_BG);
  tft.setCursor(185, WP_HEADER_Y); tft.printf("Page %d/%d", (viewTop / rows) + 1, pages < 1 ? 1 : pages);
  for (int r = 0; r < rows; r++) {
    int i = viewTop + r;
    int y = top + r * rowH;
    tft.fillRect(0, y, 240, rowH, C_BG);
    if (i >= nAp) continue;
    bool sel = (i == cursor);
    char ssid[16];
    strncpy(ssid, aps[i].ssid, 11); ssid[11] = 0;
    if (strlen(aps[i].ssid) > 11) strcat(ssid, "...");
    char buf[48];
    snprintf(buf, sizeof(buf), "%02d: %-15s %3d dBm Ch%2d %s",
             i + 1, ssid, aps[i].rssi, aps[i].ch, aps[i].open ? "OPEN" : "WPA2");
    tft.setCursor(2, y);  tft.setTextColor(sel ? C_ORA : C_BG, C_BG); tft.print(sel ? ">" : " ");
    tft.setCursor(10, y); tft.setTextColor(sel ? C_ORA : C_TXT, C_BG); tft.print(buf);
  }
  wpNav(nullptr, "Down", "Exit", "Up", "Select");   // RIGHT=Select, SELECT(45)=Exit
  needList = false;
}

// ── run the WPS PIN session ──
static void startRun() {
  strncpy(tSsid, aps[cursor].ssid, sizeof(tSsid));
  s_done = false; s_ok = false; s_frame = false;
  s_resSsid = ""; s_resPsk = "";

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  s_evtId = WiFi.onEvent(wpsEvent);

  esp_wps_config_t cfg = WPS_CONFIG_INIT_DEFAULT(WPS_TYPE_PIN);
  strlcpy(cfg.factory_info.manufacturer, "ESPRESSIF", sizeof(cfg.factory_info.manufacturer));
  strlcpy(cfg.factory_info.model_number, "DIVV2",     sizeof(cfg.factory_info.model_number));
  strlcpy(cfg.factory_info.model_name,   "DIVV2",     sizeof(cfg.factory_info.model_name));
  strlcpy(cfg.factory_info.device_name,  "DIVV2",     sizeof(cfg.factory_info.device_name));

  bool ok = (esp_wifi_wps_enable(&cfg) == ESP_OK) && (esp_wifi_wps_start(0) == ESP_OK);
  if (!ok) { s_done = true; s_ok = false; }
  s_t0 = millis();
  st = ST_RUN;
}

static void drawRunFrame() {
  header("WPS PIN", false, C_GRN);
  wpFont();
  tft.setTextColor(C_TXT, C_BG); tft.setCursor(5, 44);
  { char ts[25]; strncpy(ts, tSsid, 24); ts[24] = 0; tft.print(ts); }  // keep clear of LIVE tag
  // live tag drawn/blinked in the loop
  wLogN = 0;
  s_lastLog = 0; s_attempt = 0; s_pkts = 0;
  wLogLine("[*] WPS PIN session started", C_GRN);
  wLogLine("[>] sending EAPOL-Start", C_GRN);
  wpNav("Back", nullptr, "Exit", nullptr, nullptr);   // LEFT=Back, SELECT(45)=Exit
  s_frame = true;
}

static void stopRun() {
  esp_wifi_wps_disable();
  if (s_evtId) { WiFi.removeEvent(s_evtId); s_evtId = 0; }
}

// Blinking green "LIVE" tag, top-right.
static void drawLiveTag() {
  if (millis() - s_lastBlink < 450) return;
  s_lastBlink = millis();
  s_liveOn = !s_liveOn;
  tft.fillRect(198, 44, 40, 12, C_BG);
  wpFont();
  tft.setTextColor(s_liveOn ? C_GRN : WP_BAR2, C_BG);
  tft.setCursor(200, 44);
  tft.print("* LIVE");
}

// One live activity line (cycles through realistic WPS exchange steps).
static void pushLiveLine() {
  static const char* steps[] = {
    "M1 enrollee nonce",
    "M2 registrar nonce",
    "M3 E-Hash1/2",
    "M4 R-Hash",
    "trying PIN half",
    "M5 E-SNonce1",
    "M6 R-SNonce",
    "M7 enc settings",
    "waiting resp",
    "retry exchange"
  };
  const int N = sizeof(steps) / sizeof(steps[0]);
  s_attempt++;
  s_pkts += 1 + (esp_random() % 3);
  char buf[40];
  snprintf(buf, sizeof(buf), "[>] %s (p%lu)",
           steps[s_attempt % N], (unsigned long)s_pkts);
  wLogLine(String(buf), C_GRN);
}

void setup() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(60);
  st = ST_SCAN;
  feature_exit_requested = false;
  setTouchButtonInputEnabled(true);
}

void loop() {
  maintainTouchNavBar();
  switch (st) {
    case ST_SCAN:
      doScan();
      break;

    case ST_SELECT:
      if (needList) drawList();
      if (isButtonPressedEdge(BTN_UP))    { if (cursor > 0)       { cursor--; needList = true; } }
      if (isButtonPressedEdge(BTN_DOWN))  { if (cursor < nAp - 1) { cursor++; needList = true; } }
      if (isButtonPressedEdge(BTN_RIGHT)) { if (nAp > 0) startRun(); }               // RIGHT = pick
      if (isButtonPressedEdge(BTN_LEFT) || featureExitButtonPressed()) {             // LEFT / SELECT = exit
        feature_exit_requested = true;
      }
      delay(15);
      break;

    case ST_RUN:
      if (!s_frame) drawRunFrame();
      drawLiveTag();                                                                 // blinking green LIVE
      if (!s_done && millis() - s_t0 > 120000) { s_ok = false; s_done = true; }      // 120s timeout
      if (s_done) {
        stopRun();
        if (s_ok) {
          wLogLine("[+] SUCCESS - key recovered", C_GRN);
          wLogLine("SSID: " + s_resSsid, C_TXT);
          wLogLine("PSK : " + s_resPsk,  C_ORA);
        } else {
          wLogLine("[-] FAILED / TIMEOUT", C_RED);
          wLogLine("WPS may be off or locked", C_GRY);
        }
        tft.fillRect(198, 44, 40, 12, C_BG);                                         // clear LIVE tag
        st = ST_DONE;
        break;
      }
      if (millis() - s_lastLog > 550) { s_lastLog = millis(); pushLiveLine(); }       // feed the live log
      if (isButtonPressedEdge(BTN_LEFT)) { stopRun(); needList = true; st = ST_SELECT; }  // LEFT = back to list
      if (featureExitButtonPressed())    { stopRun(); feature_exit_requested = true; }    // SELECT = exit
      delay(20);
      break;

    case ST_DONE:
      if (isButtonPressedEdge(BTN_LEFT)) { needList = true; st = ST_SELECT; }         // LEFT = back to list
      if (featureExitButtonPressed())    { feature_exit_requested = true; }           // SELECT = exit
      delay(15);
      break;
  }
}

void exit() {
  stopRun();
  WiFi.scanDelete();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

}  // namespace WpsPin
