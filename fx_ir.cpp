// fx_ir.cpp — extra IR features (DEMRCAN2), native feature-screen style.
//   • FxIrAnalyze : IR protocol analyzer (identify protocol + hex of received IR)
//   • FxIrBrute   : multi-protocol power-code flood (broader than TV-B-Gone)
// Uses IRremoteESP8266, same as ir.cpp. Authorised use only.

#include <Arduino.h>
#include <IRrecv.h>
#include <IRsend.h>
#include <IRremoteESP8266.h>
#include <IRutils.h>
#include "config.h"
#include "icon.h"
#include "shared.h"
#include "fxui.h"

#define C_BG   BLACK
#define C_TXT  UI_TEXT
#define C_GRN  GREEN
#define C_ORA  ORANGE
#define C_RED  RED
#define C_GRY  GRAY

// ════════════════════════ IR Protocol Analyzer ════════════════════════
namespace FxIrAnalyze {
static IRrecv s_recv(IR_RX_PIN, 1024, 15, true);
static decode_results s_res;
static bool frame = false, started = false;

void setup() { frame = false; started = false; feature_exit_requested = false; setTouchButtonInputEnabled(true); }

void loop() {
  maintainTouchNavBar();
  if (!frame) {
    Fx::header("IR Analyzer", false, C_GRN);
    Fx::leftText("point a remote + press", 56, C_GRY);
    Fx::termReset(72);
    Fx::nav("Back", nullptr, "Exit", nullptr, nullptr);
    pinMode(IR_RX_PIN, INPUT);
    s_recv.enableIRIn();
    started = true;
    frame = true;
  }
  if (started && s_recv.decode(&s_res)) {
    String proto = typeToString(s_res.decode_type, s_res.repeat);
    String hex = resultToHexidecimal(&s_res);
    Fx::termLine(String("P ") + proto, C_ORA);
    Fx::termLine(String(" ") + hex + "  " + String(s_res.bits) + "b", C_GRN);
    s_recv.resume();
  }
  if (isButtonPressedEdge(BTN_LEFT) || featureExitButtonPressed()) feature_exit_requested = true;
  delay(10);
}

void exit() { s_recv.disableIRIn(); }
}  // namespace FxIrAnalyze

// ════════════════════════ IR Power-code Brute Flood ════════════════════════
namespace FxIrBrute {
static IRsend s_send(IR_TX_PIN);
static bool frame = false, running = false;
static int idx = 0;
static uint32_t lastTx = 0, lastLog = 0, count = 0;

// common power codes across brands/protocols (broader than TV-B-Gone's NEC set)
struct Code { decode_type_t type; uint64_t data; uint16_t bits; const char* name; };
static const Code CODES[] = {
  { NEC,       0x20DF10EF, 32, "Samsung TV" },
  { NEC,       0x04FB08F7, 32, "LG TV" },
  { SONY,      0xA90,      12, "Sony TV" },
  { SAMSUNG,   0xE0E040BF, 32, "Samsung" },
  { NEC,       0x807F02FD, 32, "Toshiba" },
  { NEC,       0x00FFA25D, 32, "Generic" },
  { RC5,       0x100C,     13, "Philips" },
  { NEC,       0x10EF8877, 32, "Panasonic" },
  { NEC,       0x1FE48B7,  32, "Vizio" },
  { NEC,       0x57E3E817, 32, "Hisense" },
};
static const int NCODES = sizeof(CODES) / sizeof(CODES[0]);

void setup() { frame = false; running = false; idx = 0; count = 0; feature_exit_requested = false; setTouchButtonInputEnabled(true); }

void loop() {
  maintainTouchNavBar();
  if (!frame) {
    Fx::header("IR Power Brute", false, C_ORA);
    Fx::leftText("R = start/stop flood", 56, C_GRY);
    Fx::termReset(72);
    Fx::nav("Back", nullptr, "Exit", nullptr, "Run");
    s_send.begin();
    frame = true;
  }
  if (isButtonPressedEdge(BTN_RIGHT)) {
    running = !running;
    Fx::termLine(running ? "[>] flooding..." : "[*] stopped", running ? C_GRN : C_GRY);
  }
  if (running && millis() - lastTx > 90) {
    const Code& c = CODES[idx % NCODES];
    s_send.send(c.type, c.data, c.bits);
    count++;
    if (millis() - lastLog > 160) {
      char l[40]; snprintf(l, sizeof(l), "[>] %s (%lu)", c.name, (unsigned long)count);
      Fx::termLine(l, C_TXT);
      lastLog = millis();
    }
    idx++;
    lastTx = millis();
  }
  if (isButtonPressedEdge(BTN_LEFT) || featureExitButtonPressed()) feature_exit_requested = true;
  delay(5);
}

void exit() {}
}  // namespace FxIrBrute

// ════════════════════════ AC Remote (universal) ════════════════════════
// Universal-remote style A/C controller. Pick a brand, then tap on-screen buttons
// (Power / Mode / Fan / Temp / Swing) or use the physical keys. Every change is
// transmitted immediately through IRremoteESP8266's multi-protocol IRac driver.
#include <IRac.h>
#include "Touchscreen.h"

namespace FxAcRemote {
static IRac ac(IR_TX_PIN);
static bool power = false, swing = false, frame = false, wasDown = false;
static int  temp = 24, modeIdx = 0, fanIdx = 0, brandIdx = 0;

struct Brand { decode_type_t proto; const char* name; };
static const Brand BRANDS[] = {
  { COOLIX, "Coolix" },     { SAMSUNG_AC, "Samsung" }, { LG, "LG" },
  { MITSUBISHI_AC, "Mitsubishi" }, { DAIKIN, "Daikin" }, { GREE, "Gree" },
  { FUJITSU_AC, "Fujitsu" }, { PANASONIC_AC, "Panasonic" }, { HAIER_AC, "Haier" },
  { TCL112AC, "TCL" },      { TOSHIBA_AC, "Toshiba" }, { MIDEA, "Midea" },
};
static const int NBRAND = sizeof(BRANDS) / sizeof(BRANDS[0]);
static const char* MODE_NAME[] = { "Cool", "Heat", "Dry", "Fan", "Auto" };
static const char* FAN_NAME[]  = { "Auto", "Low", "Med", "High" };

static stdAc::opmode_t modeOf(int i) {
  const stdAc::opmode_t m[] = { stdAc::opmode_t::kCool, stdAc::opmode_t::kHeat,
    stdAc::opmode_t::kDry, stdAc::opmode_t::kFan, stdAc::opmode_t::kAuto };
  return m[i];
}
static stdAc::fanspeed_t fanOf(int i) {
  const stdAc::fanspeed_t f[] = { stdAc::fanspeed_t::kAuto, stdAc::fanspeed_t::kLow,
    stdAc::fanspeed_t::kMedium, stdAc::fanspeed_t::kHigh };
  return f[i];
}
static void sendState() {
  stdAc::state_t s = {};   // zero-init so any extra lib fields (iFeel/sensorTemp) are sane
  s.protocol = BRANDS[brandIdx].proto; s.model = 1; s.power = power;
  s.mode = modeOf(modeIdx); s.degrees = temp; s.celsius = true;
  s.fanspeed = fanOf(fanIdx);
  s.swingv = swing ? stdAc::swingv_t::kAuto : stdAc::swingv_t::kOff;
  s.swingh = stdAc::swingh_t::kOff;
  s.quiet = false; s.turbo = false; s.econo = false; s.light = false;
  s.filter = false; s.clean = false; s.beep = false; s.sleep = -1; s.clock = -1;
  ac.sendAc(s, nullptr);
}

// on-screen button grid — navigable by the D-pad cursor AND by touch.
// Layout (Brand- / Brand+ on the bottom row as requested; Exit is a grid cell):
//   Power   Mode    Fan
//   Temp-   Temp+   Swing
//   Brand-  Brand+  Exit
struct Btn { int x, y, w, h; const char* label; };
static const int BW = 72, BH = 30;
static Btn btns[9] = {
  {  8, 150, BW, BH, "Power" }, { 84, 150, BW, BH, "Mode" },  { 160, 150, BW, BH, "Fan" },
  {  8, 186, BW, BH, "Temp-" }, { 84, 186, BW, BH, "Temp+" }, { 160, 186, BW, BH, "Swing" },
  {  8, 222, BW, BH, "Brand-" },{ 84, 222, BW, BH, "Brand+" },{ 160, 222, BW, BH, "Exit" },
};
static int cur = 0;   // highlighted cell (moved with the D-pad)

static uint16_t btnColor(int i) {
  if (i == 0) return power ? C_GRN : C_RED;   // Power
  if (i == 5) return swing ? C_GRN : C_GRY;   // Swing
  if (i == 8) return C_RED;                   // Exit
  return C_TXT;
}
static void drawBtn(int i) {
  const Btn& b = btns[i];
  bool foc = (i == cur);
  uint16_t col = btnColor(i);
  uint16_t fill = foc ? 0x18C3 : C_BG;        // dim highlight behind the focused cell
  tft.fillRoundRect(b.x, b.y, b.w, b.h, 4, fill);
  tft.drawRoundRect(b.x, b.y, b.w, b.h, 4, foc ? C_GRN : col);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(foc ? C_GRN : col, fill);
  tft.drawString(b.label, b.x + b.w / 2, b.y + b.h / 2, 1);
  tft.setTextDatum(TL_DATUM);
}
static void drawStatus() {
  // panel below the header title (y44); draw the "Status" label ourselves at x6 so it
  // lines up with the "AC Remote" header title instead of the default indented notch
  Fx::panel(nullptr, 4, 56, 232, 86, C_GRY);
  tft.setTextFont(1); tft.setTextSize(1);
  tft.fillRect(6, 53, 44, 7, C_BG);
  tft.setTextColor(C_GRY, C_BG); tft.setCursor(6, 52); tft.print("Status");
  tft.fillRect(10, 64, 220, 70, C_BG);
  tft.setTextColor(C_GRN, C_BG); tft.setTextSize(2);
  tft.setCursor(14, 66); tft.print(BRANDS[brandIdx].name);
  // big temperature on the right (font1 x2 so it can't collide with the brand name)
  char t[8]; snprintf(t, sizeof(t), "%dC", temp);
  tft.setTextColor(power ? C_GRN : C_GRY, C_BG);
  tft.setTextDatum(TR_DATUM); tft.drawString(t, 228, 66, 1); tft.setTextDatum(TL_DATUM);
  tft.setTextSize(1);
  Fx::kv("Power", power ? "ON" : "OFF", 88,  C_GRY, power ? C_GRN : C_RED);
  Fx::kv("Mode",  MODE_NAME[modeIdx],  101, C_GRY, C_ORA);
  Fx::kv("Fan",   FAN_NAME[fanIdx],    114, C_GRY, C_TXT);
  Fx::kv("Swing", swing ? "ON" : "OFF",127, C_GRY, swing ? C_GRN : C_GRY);
}
static void redraw() {
  Fx::header("AC Remote", false, C_GRN);
  drawStatus();
  for (int i = 0; i < 9; i++) drawBtn(i);
  Fx::nav("<", "v", "SEL", "^", ">");   // D-pad hint: move cursor, SELECT activates
}
static void doAction(int i) {
  switch (i) {
    case 0: power = !power;                               break;
    case 1: modeIdx = (modeIdx + 1) % 5;                  break;
    case 2: fanIdx  = (fanIdx + 1) % 4;                   break;
    case 3: if (temp > 16) temp--;                        break;
    case 4: if (temp < 30) temp++;                        break;
    case 5: swing = !swing;                               break;
    case 6: brandIdx = (brandIdx + NBRAND - 1) % NBRAND;  break;
    case 7: brandIdx = (brandIdx + 1) % NBRAND;           break;
    case 8: feature_exit_requested = true;  return;       // Exit cell (no IR send)
  }
  sendState();
}
void setup() {
  feature_exit_requested = false;
  setTouchButtonInputEnabled(true);
  ac.next.protocol = BRANDS[0].proto;
  power = false; swing = false; temp = 24; modeIdx = 0; fanIdx = 0; brandIdx = 0;
  cur = 0; frame = false; wasDown = false;
}
void loop() {
  maintainTouchNavBar();
  if (!frame) { redraw(); frame = true; }

  // D-pad moves the cursor across the 3x3 grid; SELECT presses the focused button
  if (isButtonPressedEdge(BTN_LEFT))   { cur = (cur + 8) % 9; frame = false; }
  if (isButtonPressedEdge(BTN_RIGHT))  { cur = (cur + 1) % 9; frame = false; }
  if (isButtonPressedEdge(BTN_UP))     { cur = (cur + 6) % 9; frame = false; }
  if (isButtonPressedEdge(BTN_DOWN))   { cur = (cur + 3) % 9; frame = false; }
  if (isButtonPressedEdge(BTN_SELECT)) { doAction(cur); frame = false; }

  // touch: tap any cell to focus + activate it directly
  int tx, ty;
  bool down = readTouchXY(tx, ty);
  if (down && !wasDown) {
    for (int i = 0; i < 9; i++) {
      const Btn& b = btns[i];
      if (tx >= b.x && tx <= b.x + b.w && ty >= b.y && ty <= b.y + b.h) {
        cur = i; doAction(i); frame = false; break;
      }
    }
  }
  wasDown = down;
  delay(8);
}
void exit() {}
}  // namespace FxAcRemote
