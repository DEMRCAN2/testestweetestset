// fxui.cpp — shared native-style UI for the extra features (DEMRCAN2)
// Mirrors signalhunter.cpp / handshake.cpp exactly so every new screen matches.

#include "fxui.h"
#include "config.h"
#include "icon.h"
#include "shared.h"

namespace Fx {

#define FX_BG    BLACK
#define FX_BAR2  0x2104

static inline void fxFont() { tft.setTextFont(1); tft.setTextSize(1); }

int bottom() { return featureHasTouchNavBar() ? touchNavContentBottomY() : 320; }

void nav(const char* l, const char* d, const char* c, const char* u, const char* r) {
  setTouchNavLabels(l, d, c, u, r);
  redrawTouchButtonBar();
}

static void topBar(bool rescan) {
  tft.fillRect(0, 20, 240, 16, FX_BAR2);
  tft.drawBitmap(10, 20, bitmap_icon_go_back, 16, 16, UI_TEXT);
  if (rescan) tft.drawBitmap(214, 20, bitmap_icon_undo, 16, 16, UI_TEXT);
}

void header(const char* title, bool rescan, uint16_t col) {
  featureClearContent(FX_BG);
  drawStatusBar(readBatteryVoltage(), true, false);
  tft.drawFastHLine(0, 19, 240, UI_LINE);
  topBar(rescan);
  fxFont();
  tft.setTextColor(col, FX_BG);
  tft.setCursor(6, 44);
  tft.print(title);
}

void centerText(const char* s, int y, uint16_t col) {
  fxFont();
  tft.setTextColor(col, FX_BG);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(s, 120, y, 1);
  tft.setTextDatum(TL_DATUM);
}

void leftText(const char* s, int y, uint16_t col) {
  fxFont();
  tft.setTextColor(col, FX_BG);
  tft.setCursor(6, y);   // align with the header title (x=6)
  tft.print(s);
}

void panel(const char* title, int x, int y, int w, int h, uint16_t col) {
  tft.drawRoundRect(x, y, w, h, 4, col);
  if (title && title[0]) {
    fxFont();
    int tw = (int)strlen(title) * 6 + 6;
    tft.fillRect(x + 8, y - 3, tw, 7, FX_BG);     // clear the border behind the label
    tft.setTextColor(col, FX_BG);
    tft.setCursor(x + 11, y - 4);
    tft.print(title);
  }
}

void kv(const char* key, const char* val, int y, uint16_t kc, uint16_t vc) {
  fxFont();
  tft.fillRect(10, y, 224, 10, FX_BG);            // clear the row so values can refresh
  tft.setTextColor(kc, FX_BG); tft.setCursor(14, y); tft.print(key);
  // clamp the value so it never spills past the panel's right border (~x=230)
  char buf[40];
  const int xval = 110, maxc = (230 - xval) / 6;  // 6px per char at font1
  int n = 0; for (; val[n] && n < maxc && n < 39; n++) buf[n] = val[n];
  buf[n] = 0;
  tft.setTextColor(vc, FX_BG); tft.setCursor(xval, y); tft.print(buf);
}

// ── down-scrolling terminal ───────────────────────────────────────
#define FX_LINE_H   12
#define FX_MAXC     38
static const int FX_LOG_MAX = 22;
static String   s_log[FX_LOG_MAX];
static uint16_t s_col[FX_LOG_MAX];
static int      s_logN = 0;
static int      s_top  = 62;

static int visibleRows() {
  int cap = (bottom() - s_top) / FX_LINE_H;
  if (cap > FX_LOG_MAX) cap = FX_LOG_MAX;
  return (cap < 1) ? 1 : cap;
}
static void paint(int i) {
  int y = s_top + i * FX_LINE_H;
  if (y + FX_LINE_H > bottom()) return;
  tft.fillRect(0, y, 240, FX_LINE_H, FX_BG);
  fxFont();
  tft.setTextColor(s_col[i], FX_BG);
  tft.setCursor(5, y);
  tft.print(s_log[i]);
}
static void repaintAll() {
  tft.fillRect(0, s_top, 240, bottom() - s_top, FX_BG);
  for (int i = 0; i < s_logN; i++) paint(i);
}

void termReset(int topY) {
  s_top = topY;
  s_logN = 0;
}

void termLine(const String& tin, uint16_t col) {
  String t = (tin.length() > FX_MAXC) ? tin.substring(0, FX_MAXC) : tin;
  int cap = visibleRows();
  if (s_logN >= cap) {
    for (int i = 0; i < cap - 1; i++) { s_log[i] = s_log[i + 1]; s_col[i] = s_col[i + 1]; }
    s_logN = cap - 1;
    s_log[s_logN] = t; s_col[s_logN] = col; s_logN++;
    repaintAll();
  } else {
    s_log[s_logN] = t; s_col[s_logN] = col; s_logN++;
    paint(s_logN - 1);
  }
}
void termLine(const char* t, uint16_t col) { termLine(String(t), col); }

}  // namespace Fx
