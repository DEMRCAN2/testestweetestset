#include "rfid.h"

#include <Adafruit_PN532.h>
#include <SPI.h>
#include <SD.h>
#include <Arduino.h>
#include <cstdio>
#include <cstring>

#include "SettingsStore.h"
#include "Touchscreen.h"
#include "icon.h"
#include "utils.h"
#include "shared.h"

#ifndef RFID_UID_CLONE
#define RFID_UID_CLONE 1
#endif

/** Passive listen max wait (ms). Old 60000 felt like “~1 minute” when no tag. Override in build flags if needed. */
#ifndef RFID_TAG_LISTEN_TIMEOUT_MS
#define RFID_TAG_LISTEN_TIMEOUT_MS 20000
#endif
/** Clone flow waits for source / blank tag (ms). */
#ifndef RFID_CLONE_PHASE_TIMEOUT_MS
#define RFID_CLONE_PHASE_TIMEOUT_MS 45000
#endif
/** Jam / disrupt: wait for external reader to poll target (ms). 0 = until Stop. */
#ifndef RFID_TARGET_WAIT_TIMEOUT_MS
#define RFID_TARGET_WAIT_TIMEOUT_MS 120000
#endif

static Adafruit_PN532 s_nfc(PN532_SCK, PN532_MISO, PN532_MOSI, PN532_SS);
static bool s_hwOk = false;
static char s_pn532VerStr[28] = "";
static bool s_rfidRetrySession = false;
static FeatureUI::Button s_rfFoot[2];

/* NullTag-style card family */
enum CardType { UNKNOWN, MIFARE_CLASSIC, MIFARE_ULTRALIGHT, NTAG, MIFARE_DESFIRE };

enum class RfidUiEvt { None, Back, Primary };

static void rfidAttachBus() {
  // Adafruit_PN532 is constructed for software SPI (bitbang). Do NOT call
  // SPI.begin(PN532_*) here: on DIV V2 the PN532 MOSI/MISO pins are swapped
  // vs the SD/CC1101 bus, and remapping hardware SPI that way leaves the SD
  // card dead until something else (e.g. SubGHz) re-inits the bus correctly.
  if (s_hwOk) {
    s_nfc.begin();
    s_nfc.SAMConfig();
    s_nfc.setPassiveActivationRetries(0xFF);
  }
}

/** Release PN532 bitbang pins and remount SD on the shared SPI bus. */
static void rfidRestoreBus() {
  restoreSdAfterSharedSpi();
}

static void rfidPn532VerStr(uint32_t ver) {
  if (!ver) {
    s_pn532VerStr[0] = '\0';
    return;
  }
  snprintf(s_pn532VerStr, sizeof(s_pn532VerStr), "PN532 0x%06lX", (unsigned long)ver);
}

static void rfidReleaseNavButtons() {
  delay(12);
  for (int i = 0; i < 80; i++) {
    if (!isButtonPressed(BTN_SELECT) && !isButtonPressed(BTN_LEFT) &&
        !isButtonPressed(BTN_RIGHT) && !isButtonPressed(BTN_UP) &&
        !isButtonPressed(BTN_DOWN)) {
      break;
    }
    delay(5);
  }
}

static constexpr int kRfidScreenH = 320;
static constexpr int16_t kRfidToolbarY = 20;
static constexpr int16_t kRfidToolbarH = 16;
static constexpr int kRfidToolbarBottom = kRfidToolbarY + kRfidToolbarH;
static constexpr int kRfidIconBackX = 10;
static constexpr int kRfidIconSize = 16;
static bool s_rfidUiDrawn = false;

static int rfidContentBottom() {
  return featureHasTouchNavBar() ? touchNavContentBottomY() : kRfidScreenH;
}

static void rfidClearBody(uint16_t color = FEATURE_BG) {
  if (featureHasTouchNavBar()) {
    featureClearContent(color);
  } else {
    tft.fillScreen(color);
  }
}

static void rfidRedrawNavChrome() {
  redrawTouchButtonBar();
  maintainTouchNavBar();
}

static bool rfidSessionExitRequested() { return feature_exit_requested; }

static void rfidPollToolbar() {
  if (!feature_active) {
    return;
  }
  static unsigned long s_lastToolbarCheck = 0;
  if (millis() - s_lastToolbarCheck < 50) {
    return;
  }
  s_lastToolbarCheck = millis();
  int x = 0;
  int y = 0;
  if (!readTouchXY(x, y)) {
    return;
  }
  if (y > kRfidToolbarY && y < kRfidToolbarBottom && x > kRfidIconBackX &&
      x < (kRfidIconBackX + kRfidIconSize)) {
    feature_exit_requested = true;
  }
}

static bool rfidPumpSessionUi() {
  if (rfidSessionExitRequested()) {
    return true;
  }
  maintainTouchNavBar();
  rfidPollToolbar();
  if (s_rfidUiDrawn) {
    tft.drawFastHLine(0, kRfidToolbarY, TFT_WIDTH, UI_LINE);
    tft.drawFastHLine(0, kRfidToolbarBottom, TFT_WIDTH, UI_LINE);
  }
  return false;
}

static RfidUiEvt rfidPollFooter(FeatureUI::Button* btns, int n, bool mapSelectToPrimary) {
  if (isButtonPressed(BTN_LEFT)) {
    rfidReleaseNavButtons();
    return RfidUiEvt::Back;
  }
  if (n == 1 && isButtonPressed(BTN_SELECT)) {
    rfidReleaseNavButtons();
    return RfidUiEvt::Back;
  }
  if (mapSelectToPrimary && n >= 2 && isButtonPressed(BTN_SELECT)) {
    if (!btns[1].disabled) {
      rfidReleaseNavButtons();
      return RfidUiEvt::Primary;
    }
  }
  if (featureHasTouchNavBar()) {
    if (isTouchNavButtonPressedEdge(BTN_LEFT)) {
      rfidReleaseNavButtons();
      return RfidUiEvt::Back;
    }
    if (isTouchNavButtonPressedEdge(BTN_SELECT)) {
      if (mapSelectToPrimary && n >= 2 && !btns[1].disabled) {
        rfidReleaseNavButtons();
        return RfidUiEvt::Primary;
      }
      rfidReleaseNavButtons();
      return RfidUiEvt::Back;
    }
    return RfidUiEvt::None;
  }
  int x = 0, y = 0;
  if (!readTouchXYDismiss(x, y) && !readTouchXY(x, y)) {
    return RfidUiEvt::None;
  }
  int h = FeatureUI::hit(btns, n, x, y);
  if (h < 0) {
    return RfidUiEvt::None;
  }
  if (btns[h].disabled) {
    return RfidUiEvt::None;
  }
  rfidReleaseNavButtons();
  if (h == 0) {
    return RfidUiEvt::Back;
  }
  return RfidUiEvt::Primary;
}

static constexpr int RF_PAD_X = 10;
static constexpr int RF_RESULT_LINE_PX = 17;
static constexpr int RF_BODY_LINE_PX = 18;
static constexpr int RF_TAG_H = 14;
static constexpr int RF_TAG_GAP = 4;
/** Ignored — kept so session code need not change. */
static constexpr int RF_DYN_TOP_MAIN = 0;
static constexpr int RF_DYN_TOP_PROG = 0;

/** IR Record / 2.4GHz Scanner rhythm */
static constexpr int kRfidToolbarGap = 8;
static constexpr int kRfidBoxHeaderH = 15;
static constexpr int kRfidLineHeight = 12;
static constexpr int kRfidStatusY = kRfidToolbarBottom + kRfidToolbarGap;
static constexpr int kRfidStatusBoxH = 91;
static constexpr int kRfidLogGap = 4;
static constexpr int kRfidLogBoxH = 49;
static constexpr int kRfidLogBoxTop = kRfidStatusY + kRfidStatusBoxH + kRfidLogGap;
static constexpr int kRfidLogStartY = kRfidLogBoxTop + kRfidBoxHeaderH;
static constexpr int kRfidLogEndY = kRfidLogBoxTop + kRfidLogBoxH - 2;
static constexpr int kRfidDetailTop = kRfidLogBoxTop + kRfidLogBoxH + 4;
static constexpr int kRfidStatusLineCount = 6;
static constexpr int kRfidStatusTextY = kRfidStatusY + kRfidBoxHeaderH;
static constexpr int kRfidMaxLogLines = 48;
static constexpr int kRfidDetailPadX = RF_PAD_X;
static constexpr int kRfidDetailInnerW = 220;
static constexpr int kRfidDetailHeaderH = 18;

static int rfidHintY() {
  if (featureHasTouchNavBar()) {
    return rfidContentBottom() - 16;
  }
  return TFT_HEIGHT - FeatureUI::FOOTER_H - 16;
}

static int rfidDetailBottom() {
  if (featureHasTouchNavBar()) {
    return rfidContentBottom() - 8;
  }
  return rfidHintY() - 8;
}

static int rfidEffectiveDetailTop() {
  const int bottom = rfidDetailBottom();
  const int minDetailH = 80;
  int top = kRfidDetailTop;
  if (bottom - top < minDetailH) {
    top = bottom - minDetailH;
    const int logBottom = kRfidLogBoxTop + kRfidLogBoxH;
    if (top < logBottom + 2) {
      top = logBottom + 2;
    }
  }
  return top;
}

static int rfidDetailBodyTop() { return rfidEffectiveDetailTop() + kRfidBoxHeaderH + 2; }

static int rfidDetailLinesPerPage() {
  const int bodyBottom = rfidDetailBottom() - 4;
  const int n = (bodyBottom - rfidDetailBodyTop()) / kRfidLineHeight;
  return n < 1 ? 1 : n;
}

static bool s_rfidBoxesDrawn = false;
static bool s_rfidStatusStaticDrawn = false;
static bool s_rfidDetailBoxVisible = false;
static char s_featureInfoTitle[32];
static char s_featureInfoBody[640];
static bool s_featureInfoAvailable = false;
static char s_listenCenterLabel[24];
static String s_rfidLogBuffer[kRfidMaxLogLines];
static uint16_t s_rfidLogColor[kRfidMaxLogLines];
static int s_rfidLogIndex = 0;
static String s_rfidStatusLineText[kRfidStatusLineCount];
static uint16_t s_rfidStatusLineColor[kRfidStatusLineCount];

static void rfidPrintWrappedPageBg(int x, int y, int maxWidth, const char* text, int lineStepPx,
                                   uint16_t fg, uint16_t bg, int firstLine, int maxLines);
static int rfidCountWrappedLines(int maxWidth, const char* text);
static bool rfidDetailTagNeedsPill(const char* tagLabel);

static constexpr int kRfidInfoHeaderH = 18;
static constexpr int kRfidInfoTitleH = 15;
static constexpr int kRfidInfoPanelPad = 8;
static constexpr int kRfidInfoLinePx = 16;
/** Match Activity / log box chrome (drawRoundRect at x=4, w=TFT_WIDTH-8). */
static constexpr int kRfidInfoBoxX = 4;
static constexpr int kRfidInfoBoxW = TFT_WIDTH - 8;
static constexpr int kRfidInfoInnerX = 6;
static constexpr int kRfidInfoInnerW = TFT_WIDTH - 12;
static constexpr int kRfidInfoTextW = TFT_WIDTH - RF_PAD_X * 2;

static int rfidInfoPanelPageCountForLines(const char* body, int linesPerPage) {
  int total = rfidCountWrappedLines(kRfidInfoTextW, body);
  int pageCount = (total + linesPerPage - 1) / linesPerPage;
  return pageCount < 1 ? 1 : pageCount;
}

static int rfidDetailOverlayTop() { return kRfidStatusY; }

static int rfidInfoContentTop(bool withFeatureTitle) {
  int y = rfidDetailOverlayTop() + kRfidInfoHeaderH + 1 + 5;
  if (withFeatureTitle) {
    y += kRfidInfoTitleH + 4;
  }
  return y + kRfidInfoPanelPad;
}

static int rfidInfoContentBottom() { return rfidDetailBottom() - 6; }

static int rfidInfoOverlayLinesPerPage(bool withFeatureTitle) {
  const int panelTop = rfidInfoContentTop(withFeatureTitle) - kRfidInfoPanelPad;
  const int panelH = rfidInfoContentBottom() - panelTop;
  const int innerH = panelH - kRfidInfoPanelPad * 2;
  const int n = innerH / kRfidInfoLinePx;
  return n < 1 ? 1 : n;
}

static void rfidDrawInfoPill(int x, int y, int w, const char* label) {
  if (w < 28) {
    w = 28;
  }
  tft.fillRoundRect(x, y, w, RF_TAG_H, 7, DARK_GRAY);
  tft.setTextColor(UI_ICON, DARK_GRAY);
  tft.setCursor(x + 6, y + 3);
  tft.print(label);
}

static String rfidFitInfoTitle(const char* title) {
  if (!title || !title[0]) {
    return String();
  }
  String t = title;
  const int maxW = TFT_WIDTH - RF_PAD_X * 2;
  const bool needsEllipsis = tft.textWidth(t) > maxW;
  while (t.length() > 0 && tft.textWidth(needsEllipsis ? t + "..." : t) > maxW) {
    t.remove(t.length() - 1);
  }
  if (needsEllipsis && t.length() > 0) {
    t += "...";
  }
  return t;
}

static void rfidDrawInfoOverlay(const char* featureTitle, const char* body, int page, int pageCount,
                                int linesPerPage) {
  const int top = rfidDetailOverlayTop();
  const int bottom = rfidDetailBottom();
  const bool showTitle = featureTitle && featureTitle[0];

  tft.fillRect(0, top - 2, TFT_WIDTH, bottom - top + 2, TFT_BLACK);
  tft.drawFastHLine(0, 19, TFT_WIDTH, UI_LINE);

  tft.setTextFont(1);
  tft.setTextSize(1);

  const int headerY = top + 3;
  tft.setTextColor(UI_TEXT, TFT_BLACK);
  tft.drawString("Info", RF_PAD_X, headerY);

  if (pageCount > 1) {
    char pageLabel[12];
    snprintf(pageLabel, sizeof(pageLabel), "%d/%d", page + 1, pageCount);
    const int pw = (int)tft.textWidth(pageLabel) + 14;
    rfidDrawInfoPill(TFT_WIDTH - RF_PAD_X - pw, headerY, pw, pageLabel);
  }

  int y = top + kRfidInfoHeaderH;
  tft.drawFastHLine(kRfidInfoBoxX, y, kRfidInfoBoxW, UI_LINE);
  y += 5;

  if (showTitle) {
    tft.setTextColor(UI_TEXT, TFT_BLACK);
    tft.drawString(rfidFitInfoTitle(featureTitle), RF_PAD_X, y);
    y += kRfidInfoTitleH;
    tft.drawFastHLine(kRfidInfoBoxX, y - 2, kRfidInfoBoxW, UI_LINE);
    y += 4;
  }

  const int panelY = y;
  const int panelH = bottom - panelY - 4;
  if (panelH > 8) {
    tft.drawRoundRect(kRfidInfoBoxX, panelY, kRfidInfoBoxW, panelH, 3, UI_LINE);
    if (panelH > 4) {
      tft.fillRect(kRfidInfoInnerX, panelY + 2, kRfidInfoInnerW, panelH - 4, DARK_GRAY);
    }
  }

  const int textX = RF_PAD_X;
  const int textY = panelY + kRfidInfoPanelPad;
  const int textBottom = panelY + panelH - kRfidInfoPanelPad;
  const int maxLinesInPanel = (textBottom - textY) / kRfidInfoLinePx;
  const int linesToDraw = (linesPerPage < maxLinesInPanel) ? linesPerPage : maxLinesInPanel;

  rfidPrintWrappedPageBg(textX, textY, kRfidInfoTextW, body, kRfidInfoLinePx, UI_TEXT, DARK_GRAY,
                         page * linesPerPage, linesToDraw);

  if (pageCount > 1 && panelH > 20) {
    tft.setTextColor(UI_DIM_TEXT, DARK_GRAY);
    if (page > 0) {
      tft.setCursor(kRfidInfoInnerX + 4, panelY + panelH - 12);
      tft.print("< Prev");
    }
    if (page < pageCount - 1) {
      const char* nextHint = "Next >";
      const int nw = tft.textWidth(nextHint);
      tft.setCursor(kRfidInfoInnerX + kRfidInfoInnerW - nw - 4, panelY + panelH - 12);
      tft.print(nextHint);
    }
  }
}

static void rfidDynamicBand(int topY, const char* line1, const char* line2);
static void rfidTryShowInfo();
static void rfidWaitTwoBoxDismiss();
static void rfidRunToolbar(const char* title);
static void rfidDrawTextBoxes();
static void rfidResetUiState();
static void rfidPrint(const String& text, uint16_t color, bool extraSpace = false);
static void rfidDrawStatusLineIfChanged(int line, const String& text, uint16_t color);

/** Dim one-line caption for NFC Status (listen/progress); cleared in rfidFeatureSetup. */
static char s_rfidBandAux[72];

static void rfidFeatureSetup(const char* title) {
  applyThemeToPalette(settings().theme);
  rfidResetUiState();
  rfidClearBody(TFT_BLACK);
  drawStatusBar(readBatteryVoltage(), true);
  s_rfidBandAux[0] = '\0';
  rfidRunToolbar(title);
  rfidDrawTextBoxes();
  rfidRedrawNavChrome();
}

static void rfidSetDialogNavLabels(const char* primaryLabel) {
  setTouchNavLabels("Back", nullptr, primaryLabel, nullptr, nullptr);
  redrawTouchButtonBar();
}

static void rfidSetListenNavLabels(const char* actionLabel, bool withInfo = false) {
  setTouchNavLabels(nullptr, nullptr, actionLabel, nullptr, withInfo ? "Info" : nullptr);
  redrawTouchButtonBar();
}

static void rfidSetInfoOverlayNavLabels(int pageCount) {
  if (pageCount > 1) {
    setTouchNavLabels("Back", "Prev", "Back", "Next", nullptr);
  } else {
    setTouchNavLabels("Back", nullptr, "Back", nullptr, nullptr);
  }
  redrawTouchButtonBar();
}

static void rfidSetTimeoutNavLabels(bool withInfo) {
  setTouchNavLabels("Exit", nullptr, "Ready", nullptr, withInfo ? "Info" : nullptr);
  redrawTouchButtonBar();
}

static void rfidDrawShellFooter1(const char* actionLabel) {
  FeatureUI::layoutFooter1(s_rfFoot[0], actionLabel, FeatureUI::ButtonStyle::Secondary);
  if (actionLabel && actionLabel[0]) {
    strncpy(s_listenCenterLabel, actionLabel, sizeof(s_listenCenterLabel) - 1);
    s_listenCenterLabel[sizeof(s_listenCenterLabel) - 1] = '\0';
  } else {
    s_listenCenterLabel[0] = '\0';
  }
  if (featureHasTouchNavBar()) {
    rfidSetListenNavLabels(actionLabel, s_featureInfoAvailable);
  } else {
    FeatureUI::drawFooterBg();
    FeatureUI::drawButton(s_rfFoot[0]);
  }
}

static void rfidDrawShellFooter2(const char* primaryLabel, FeatureUI::ButtonStyle primaryStyle,
                                 bool primaryDisabled) {
  FeatureUI::layoutFooter2(s_rfFoot, "Back", FeatureUI::ButtonStyle::Secondary, primaryLabel,
                             primaryStyle, false, primaryDisabled);
  if (featureHasTouchNavBar()) {
    rfidSetDialogNavLabels(primaryLabel);
  } else {
    FeatureUI::drawFooterBg();
    FeatureUI::drawButton(s_rfFoot[0]);
    FeatureUI::drawButton(s_rfFoot[1]);
  }
}

static void rfidSetBandAux(const char* s) {
  if (!s || !s[0]) {
    s_rfidBandAux[0] = '\0';
    return;
  }
  strncpy(s_rfidBandAux, s, sizeof(s_rfidBandAux) - 1);
  s_rfidBandAux[sizeof(s_rfidBandAux) - 1] = '\0';
}

/** IR Record-style toolbar: DARK_GRAY bar, title left, back icon. */
static void rfidRunToolbar(const char* title) {
  if (s_rfidUiDrawn) {
    return;
  }
  tft.fillRect(0, kRfidToolbarY, TFT_WIDTH, kRfidToolbarH, DARK_GRAY);
  tft.drawBitmap(kRfidIconBackX, kRfidToolbarY, bitmap_icon_go_back, kRfidIconSize, kRfidIconSize,
                 UI_ICON);
  tft.setTextColor(UI_TEXT, DARK_GRAY);
  tft.setTextSize(1);
  if (title && title[0]) {
    const int titleX = 35;
    const int maxTitleW = TFT_WIDTH - titleX - 8;
    String t = title;
    const bool needsEllipsis = tft.textWidth(t) > maxTitleW;
    while (t.length() > 0 && tft.textWidth(needsEllipsis ? t + "..." : t) > maxTitleW) {
      t.remove(t.length() - 1);
    }
    if (needsEllipsis) {
      t += "...";
    }
    tft.setCursor(titleX, kRfidToolbarY + 4);
    tft.print(t);
  }
  tft.drawFastHLine(0, 19, TFT_WIDTH, UI_LINE);
  tft.drawFastHLine(0, kRfidToolbarBottom, TFT_WIDTH, UI_LINE);
  s_rfidUiDrawn = true;
}

static void rfidUpdateToolbarTitle(const char* title) {
  s_rfidUiDrawn = false;
  rfidRunToolbar(title);
}

static void rfidPrintWrappedStepBg(int x, int y, int maxWidth, const char* text, int lineStepPx,
                                   uint16_t fg, uint16_t bg, int bottomY = TFT_HEIGHT) {
  String message = text ? text : "";
  int cursorY = y;
  bool clipped = false;

  while (message.length() > 0) {
    if (cursorY > bottomY - lineStepPx) {
      clipped = true;
      break;
    }

    int nl = message.indexOf('\n');
    String paragraph = (nl >= 0) ? message.substring(0, nl) : message;
    message = (nl >= 0) ? message.substring(nl + 1) : "";

    if (paragraph.length() == 0) {
      cursorY += lineStepPx;
      continue;
    }

    while (paragraph.length() > 0) {
      if (cursorY > bottomY - lineStepPx) {
        clipped = true;
        break;
      }

      int lineEnd = (int)paragraph.length();
      while (tft.textWidth(paragraph.substring(0, lineEnd)) > maxWidth && lineEnd > 1) {
        lineEnd--;
      }
      if (lineEnd < (int)paragraph.length()) {
        int lastSpace = paragraph.substring(0, lineEnd).lastIndexOf(' ');
        if (lastSpace > 0) {
          lineEnd = lastSpace;
        }
      }

      tft.setTextColor(fg, bg);
      tft.setCursor(x, cursorY);
      tft.print(paragraph.substring(0, lineEnd));
      paragraph = paragraph.substring(lineEnd);
      paragraph.trim();
      cursorY += lineStepPx;
    }
  }

  if (clipped && bottomY >= y + lineStepPx) {
    tft.setTextColor(UI_DIM_TEXT, bg);
    tft.setCursor(x, bottomY - lineStepPx);
    tft.print("...");
  }
}

static void rfidPrintWrappedStep(int x, int y, int maxWidth, const char* text, int lineStepPx) {
  rfidPrintWrappedStepBg(x, y, maxWidth, text, lineStepPx, UI_TEXT, FEATURE_BG);
}

static int rfidCountWrappedLines(int maxWidth, const char* text) {
  String message = text ? text : "";
  int total = 0;
  while (message.length() > 0) {
    int nl = message.indexOf('\n');
    String paragraph = (nl >= 0) ? message.substring(0, nl) : message;
    message = (nl >= 0) ? message.substring(nl + 1) : "";

    if (paragraph.length() == 0) {
      total++;
      continue;
    }

    while (paragraph.length() > 0) {
      int lineEnd = (int)paragraph.length();
      while (tft.textWidth(paragraph.substring(0, lineEnd)) > maxWidth && lineEnd > 1) {
        lineEnd--;
      }
      if (lineEnd < (int)paragraph.length()) {
        int lastSpace = paragraph.substring(0, lineEnd).lastIndexOf(' ');
        if (lastSpace > 0) {
          lineEnd = lastSpace;
        }
      }
      paragraph = paragraph.substring(lineEnd);
      paragraph.trim();
      total++;
    }
  }
  return total > 0 ? total : 1;
}

static void rfidPrintWrappedPageBg(int x, int y, int maxWidth, const char* text, int lineStepPx,
                                   uint16_t fg, uint16_t bg, int firstLine, int maxLines) {
  String message = text ? text : "";
  int lineNo = 0;
  int drawn = 0;
  while (message.length() > 0 && drawn < maxLines) {
    int nl = message.indexOf('\n');
    String paragraph = (nl >= 0) ? message.substring(0, nl) : message;
    message = (nl >= 0) ? message.substring(nl + 1) : "";

    if (paragraph.length() == 0) {
      if (lineNo >= firstLine) {
        drawn++;
      }
      lineNo++;
      continue;
    }

    while (paragraph.length() > 0 && drawn < maxLines) {
      int lineEnd = (int)paragraph.length();
      while (tft.textWidth(paragraph.substring(0, lineEnd)) > maxWidth && lineEnd > 1) {
        lineEnd--;
      }
      if (lineEnd < (int)paragraph.length()) {
        int lastSpace = paragraph.substring(0, lineEnd).lastIndexOf(' ');
        if (lastSpace > 0) {
          lineEnd = lastSpace;
        }
      }

      if (lineNo >= firstLine) {
        tft.setTextColor(fg, bg);
        tft.setCursor(x, y + drawn * lineStepPx);
        tft.print(paragraph.substring(0, lineEnd));
        drawn++;
      }
      paragraph = paragraph.substring(lineEnd);
      paragraph.trim();
      lineNo++;
    }
  }
}

static String rfidFitStatusText(const String& text) {
  const int maxWidth = TFT_WIDTH - 16;
  tft.setTextSize(1);
  if (tft.textWidth(text) <= maxWidth) {
    return text;
  }
  String out = text;
  while (out.length() > 1 && tft.textWidth(out + "...") > maxWidth) {
    out.remove(out.length() - 1);
  }
  if (out.length() > 0) {
    out += "...";
  }
  return out;
}

static constexpr int kRfidLogTextX = 10;
static constexpr int kRfidLogTextW = TFT_WIDTH - kRfidLogTextX * 2;

static String rfidFitLogText(const String& text) {
  tft.setTextSize(1);
  if (tft.textWidth(text) <= kRfidLogTextW) {
    return text;
  }
  String out = text;
  while (out.length() > 1 && tft.textWidth(out + "...") > kRfidLogTextW) {
    out.remove(out.length() - 1);
  }
  if (out.length() > 0) {
    out += "...";
  }
  return out;
}

static void rfidScrollLog() {
  for (int i = 0; i < kRfidMaxLogLines - 1; i++) {
    s_rfidLogBuffer[i] = s_rfidLogBuffer[i + 1];
    s_rfidLogColor[i] = s_rfidLogColor[i + 1];
  }
}

static int rfidLogAreaBottom() {
  if (s_rfidDetailBoxVisible) {
    return kRfidLogEndY;
  }
  const int logH = rfidDetailBottom() - kRfidLogBoxTop;
  return kRfidLogBoxTop + logH - 3;
}

static int rfidLogBoxDrawHeight() {
  if (s_rfidDetailBoxVisible) {
    return kRfidLogBoxH;
  }
  return rfidDetailBottom() - kRfidLogBoxTop;
}

static void rfidSetDetailBoxVisible(bool visible) {
  if (s_rfidDetailBoxVisible == visible) {
    return;
  }
  s_rfidDetailBoxVisible = visible;
  s_rfidBoxesDrawn = false;
}

static int rfidLogVisibleLines() {
  const int h = rfidLogAreaBottom() - kRfidLogStartY;
  if (h <= 0 || kRfidLineHeight <= 0) {
    return 1;
  }
  return h / kRfidLineHeight;
}

static void rfidRedrawActivityLog() {
  const int visible = rfidLogVisibleLines();
  const int logBottom = rfidLogAreaBottom();
  tft.fillRect(6, kRfidLogStartY, TFT_WIDTH - 12, logBottom - kRfidLogStartY, TFT_BLACK);
  if (visible <= 0 || s_rfidLogIndex <= 0) {
    return;
  }
  const int start = (s_rfidLogIndex > visible) ? (s_rfidLogIndex - visible) : 0;
  for (int row = 0; row < visible; row++) {
    const int bufIndex = start + row;
    if (bufIndex >= s_rfidLogIndex) {
      break;
    }
    if (s_rfidLogBuffer[bufIndex].length() == 0) {
      continue;
    }
    const int yPos = kRfidLogStartY + row * kRfidLineHeight;
    tft.setTextSize(1);
    tft.setTextColor(s_rfidLogColor[bufIndex], TFT_BLACK);
    tft.setCursor(kRfidLogTextX, yPos);
    tft.print(rfidFitLogText(s_rfidLogBuffer[bufIndex]));
  }
}

static void rfidAppendLogLine(const String& line, uint16_t color) {
  if (line.length() == 0) {
    return;
  }
  if (s_rfidLogIndex >= kRfidMaxLogLines) {
    rfidScrollLog();
    s_rfidLogIndex = kRfidMaxLogLines - 1;
  }
  s_rfidLogBuffer[s_rfidLogIndex] = rfidFitLogText(line);
  s_rfidLogColor[s_rfidLogIndex] = color;
  s_rfidLogIndex++;
}

static void rfidPrint(const String& text, uint16_t color, bool extraSpace) {
  tft.setTextSize(1);
  String remaining = text;
  while (remaining.length() > 0) {
    const int nl = remaining.indexOf('\n');
    if (nl >= 0) {
      rfidAppendLogLine(remaining.substring(0, nl), color);
      remaining = remaining.substring(nl + 1);
      continue;
    }
    if (tft.textWidth(remaining) <= kRfidLogTextW) {
      rfidAppendLogLine(remaining, color);
      break;
    }
    int end = (int)remaining.length();
    while (end > 1 && tft.textWidth(remaining.substring(0, end)) > kRfidLogTextW) {
      end--;
    }
    if (end < (int)remaining.length()) {
      const int sp = remaining.substring(0, end).lastIndexOf(' ');
      if (sp > 0) {
        end = sp;
      }
    }
    String line = remaining.substring(0, end);
    line.trim();
    remaining = remaining.substring(end);
    remaining.trim();
    if (line.length() == 0 && remaining.length() > 0) {
      line = rfidFitLogText(remaining);
      remaining = "";
    }
    rfidAppendLogLine(line, color);
  }
  if (extraSpace && s_rfidLogIndex < kRfidMaxLogLines) {
    s_rfidLogBuffer[s_rfidLogIndex] = "";
    s_rfidLogColor[s_rfidLogIndex] = TFT_WHITE;
    s_rfidLogIndex++;
  }
  rfidRedrawActivityLog();
}

static void rfidDrawStatusLine(int line, const String& text, uint16_t color) {
  const int y = kRfidStatusTextY + line * kRfidLineHeight;
  const String fitted = rfidFitStatusText(text);
  tft.fillRect(8, y, TFT_WIDTH - 16, kRfidLineHeight, TFT_BLACK);
  tft.setTextSize(1);
  tft.setTextColor(color, TFT_BLACK);
  tft.setCursor(8, y);
  tft.print(fitted);
}

static void rfidDrawStatusLineIfChanged(int line, const String& text, uint16_t color) {
  if (line < 0 || line >= kRfidStatusLineCount) {
    return;
  }
  if (s_rfidStatusLineText[line] == text && s_rfidStatusLineColor[line] == color) {
    return;
  }
  s_rfidStatusLineText[line] = text;
  s_rfidStatusLineColor[line] = color;
  rfidDrawStatusLine(line, text, color);
}

/** Repaint NFC Status lines after overlay/box chrome cleared the framebuffer. */
static void rfidRepaintStatusFromCache() {
  for (int i = 0; i < kRfidStatusLineCount; i++) {
    if (s_rfidStatusLineText[i].length() > 0) {
      rfidDrawStatusLine(i, s_rfidStatusLineText[i], s_rfidStatusLineColor[i]);
    }
  }
}

static void rfidDrawTextBoxes() {
  const int detailBottom = rfidDetailBottom();
  const int detailTop = rfidEffectiveDetailTop();
  const int logH = rfidLogBoxDrawHeight();
  tft.fillRect(0, kRfidStatusY - 2, TFT_WIDTH, detailBottom - kRfidStatusY + 2, TFT_BLACK);
  tft.drawFastHLine(0, 19, TFT_WIDTH, UI_LINE);
  tft.drawRoundRect(4, kRfidLogBoxTop, TFT_WIDTH - 8, logH, 3, UI_LINE);
  tft.setTextSize(1);
  tft.setTextColor(UI_DIM_TEXT, TFT_BLACK);
  tft.drawString("NFC Status", 8, kRfidStatusY + 3);
  tft.drawString("Activity", 8, kRfidLogBoxTop + 3);
  if (s_rfidDetailBoxVisible) {
    const int detailH = detailBottom - detailTop;
    if (detailH > 8) {
      tft.drawRoundRect(4, detailTop, TFT_WIDTH - 8, detailH, 3, UI_LINE);
    }
    tft.drawString("Tag Details", 8, detailTop + 3);
  } else {
    const int innerH = logH - kRfidBoxHeaderH - 2;
    if (innerH > 0) {
      tft.fillRect(6, kRfidLogBoxTop + kRfidBoxHeaderH, TFT_WIDTH - 12, innerH, TFT_BLACK);
    }
  }
  s_rfidBoxesDrawn = true;
}

static void rfidDrawStaticStatusLines() {
  if (s_rfidStatusStaticDrawn) {
    return;
  }
  rfidDrawStatusLineIfChanged(4, "Protocol: ISO14443A", UI_DIM_TEXT);
  if (s_pn532VerStr[0] != '\0') {
    rfidDrawStatusLineIfChanged(5, String("Reader: ") + s_pn532VerStr, UI_DIM_TEXT);
  } else {
    rfidDrawStatusLineIfChanged(5, "Reader: PN532", UI_DIM_TEXT);
  }
  s_rfidStatusStaticDrawn = true;
}

static void rfidResetUiState() {
  s_rfidUiDrawn = false;
  s_rfidBoxesDrawn = false;
  s_rfidStatusStaticDrawn = false;
  s_rfidDetailBoxVisible = false;
  s_featureInfoAvailable = false;
  s_featureInfoTitle[0] = '\0';
  s_featureInfoBody[0] = '\0';
  s_listenCenterLabel[0] = '\0';
  s_rfidLogIndex = 0;
  for (int i = 0; i < kRfidMaxLogLines; i++) {
    s_rfidLogBuffer[i] = "";
    s_rfidLogColor[i] = 0;
  }
  for (int i = 0; i < kRfidStatusLineCount; i++) {
    s_rfidStatusLineText[i] = "";
    s_rfidStatusLineColor[i] = 0;
  }
}

static char s_dynPrev1[72];
static char s_dynPrev2[72];
static char s_dynPrevAux[72];
static char s_dynPrevPill[16];
static char s_dynPillLabel[16] = "LIVE";
static uint16_t s_dynPillColor = UI_WARN;

static unsigned s_listenSec = 0xFFFFFFFFu;
static uint8_t s_listenSpin = 0;
static unsigned long s_listenSpinMs = 0;

static void rfidListenShellReset() {
  s_listenSec = 0xFFFFFFFFu;
  s_listenSpin = 0;
  s_listenSpinMs = 0;
}

static void rfidDynClearPrev() {
  s_dynPrev1[0] = '\0';
  s_dynPrev2[0] = '\0';
  s_dynPrevAux[0] = '\0';
  s_dynPrevPill[0] = '\0';
}

static void rfidSetDynamicPill(const char* label, uint16_t color) {
  if (!label) {
    return;
  }
  strncpy(s_dynPillLabel, label, sizeof(s_dynPillLabel) - 1);
  s_dynPillLabel[sizeof(s_dynPillLabel) - 1] = '\0';
  s_dynPillColor = color;
}

static void rfidSetFeatureInfo(const char* title, const char* body) {
  if (title && title[0]) {
    strncpy(s_featureInfoTitle, title, sizeof(s_featureInfoTitle) - 1);
    s_featureInfoTitle[sizeof(s_featureInfoTitle) - 1] = '\0';
  }
  if (!body) {
    body = "";
  }
  strncpy(s_featureInfoBody, body, sizeof(s_featureInfoBody) - 1);
  s_featureInfoBody[sizeof(s_featureInfoBody) - 1] = '\0';
  s_featureInfoAvailable = s_featureInfoBody[0] != '\0';
}

static int rfidInfoPanelPageCount(const char* body) {
  return rfidInfoPanelPageCountForLines(body, rfidDetailLinesPerPage());
}

static bool rfidDetailTagNeedsPill(const char* tagLabel) {
  if (!tagLabel || !tagLabel[0]) {
    return false;
  }
  return strcmp(tagLabel, "INFO") != 0 && strcmp(tagLabel, "PROGRESS") != 0 &&
         strcmp(tagLabel, "SCAN") != 0 && strcmp(tagLabel, "RESULT") != 0;
}

static void rfidDrawInfoPanel(const char* tagLabel, const char* body, int page, int pageCount,
                              int linesPerPage) {
  const int detailBottom = rfidDetailBottom();
  const int detailTop = rfidEffectiveDetailTop();
  const int bodyTop = rfidDetailBodyTop();
  tft.fillRect(5, detailTop + kRfidBoxHeaderH, TFT_WIDTH - 10, detailBottom - detailTop - kRfidBoxHeaderH - 1,
               TFT_BLACK);
  tft.setTextFont(1);
  const int tagTop = detailTop + kRfidBoxHeaderH + 2;
  int textTop = bodyTop;
  if (pageCount > 1) {
    tft.fillRoundRect(kRfidDetailPadX, tagTop, 62, RF_TAG_H, 7, DARK_GRAY);
    tft.setTextColor(UI_ICON, DARK_GRAY);
    tft.setCursor(kRfidDetailPadX + 6, tagTop + 3);
    tft.printf("%d/%d", page + 1, pageCount);
    textTop = tagTop + RF_TAG_H + RF_TAG_GAP;
  } else if (rfidDetailTagNeedsPill(tagLabel)) {
    int pillW = (int)tft.textWidth(tagLabel) + 14;
    if (pillW < 48) {
      pillW = 48;
    }
    tft.fillRoundRect(kRfidDetailPadX, tagTop, pillW, RF_TAG_H, 7, DARK_GRAY);
    tft.setTextColor(UI_ICON, DARK_GRAY);
    tft.setCursor(kRfidDetailPadX + 6, tagTop + 3);
    tft.print(tagLabel);
    textTop = tagTop + RF_TAG_H + RF_TAG_GAP;
  }
  rfidPrintWrappedPageBg(kRfidDetailPadX, textTop, kRfidDetailInnerW, body, kRfidLineHeight, UI_TEXT,
                         TFT_BLACK, page * linesPerPage, linesPerPage);
}

static void rfidRefreshInfoPanel(const char* tagLabel, const char* body) {
  (void)tagLabel;
  (void)body;
}

static void rfidDrawHint(bool twoActions, int padX = RF_PAD_X) {
  if (featureHasTouchNavBar()) {
    return;
  }
  const int hintY = rfidHintY();
  tft.fillRect(0, hintY - 3, TFT_WIDTH, 17, FEATURE_BG);
  tft.setTextFont(1);
  tft.setTextColor(UI_DIM_TEXT, FEATURE_BG);
  tft.setCursor(padX, hintY);
  tft.print(twoActions ? "LEFT: Back   SELECT: action" : "LEFT / SELECT: close");
}

static void rfidDynamicBand(int topY, const char* line1, const char* line2) {
  (void)topY;
  const char* l1 = line1 ? line1 : "";
  const char* l2 = line2 ? line2 : "";
  if (strcmp(s_dynPrev1, l1) == 0 && strcmp(s_dynPrev2, l2) == 0 &&
      strcmp(s_dynPrevAux, s_rfidBandAux) == 0 && strcmp(s_dynPrevPill, s_dynPillLabel) == 0) {
    return;
  }

  rfidDrawStaticStatusLines();
  const String modeLine = String("Mode: ") + s_dynPillLabel;
  rfidDrawStatusLineIfChanged(0, modeLine, s_dynPillColor);
  rfidDrawStatusLineIfChanged(1, l1, UI_TEXT);
  rfidDrawStatusLineIfChanged(2, l2, UI_DIM_TEXT);
  if (s_rfidBandAux[0]) {
    rfidDrawStatusLineIfChanged(3, s_rfidBandAux, UI_DIM_TEXT);
  }

  strncpy(s_dynPrev1, l1, sizeof(s_dynPrev1) - 1);
  s_dynPrev1[sizeof(s_dynPrev1) - 1] = '\0';
  strncpy(s_dynPrev2, l2, sizeof(s_dynPrev2) - 1);
  s_dynPrev2[sizeof(s_dynPrev2) - 1] = '\0';
  strncpy(s_dynPrevAux, s_rfidBandAux, sizeof(s_dynPrevAux) - 1);
  s_dynPrevAux[sizeof(s_dynPrevAux) - 1] = '\0';
  strncpy(s_dynPrevPill, s_dynPillLabel, sizeof(s_dynPrevPill) - 1);
  s_dynPrevPill[sizeof(s_dynPrevPill) - 1] = '\0';
}

static void rfidRedrawListenChrome() {
  rfidSetDetailBoxVisible(false);
  rfidDrawTextBoxes();
  rfidRepaintStatusFromCache();
  rfidRedrawActivityLog();
  if (featureHasTouchNavBar() && s_listenCenterLabel[0]) {
    rfidSetListenNavLabels(s_listenCenterLabel, s_featureInfoAvailable);
  }
}

/** Wait for Exit on 2-box chrome; feature info stays on Info nav. */
static void rfidWaitTwoBoxDismiss() {
  rfidSetDetailBoxVisible(false);
  rfidDrawShellFooter1("Exit");
  rfidDrawTextBoxes();
  rfidRepaintStatusFromCache();
  rfidRedrawActivityLog();
  if (featureHasTouchNavBar()) {
    rfidSetListenNavLabels("Exit", s_featureInfoAvailable);
  }

  for (;;) {
    if (rfidPumpSessionUi()) {
      return;
    }
    rfidTryShowInfo();
    if (rfidPollFooter(s_rfFoot, 1, false) != RfidUiEvt::None) {
      return;
    }
    delay(8);
  }
}

/** Timeout dismiss: Exit leaves, Ready retries. @return true when Ready pressed. */
static bool rfidWaitTimeoutDismiss() {
  rfidSetDetailBoxVisible(false);
  FeatureUI::layoutFooter2(s_rfFoot, "Exit", FeatureUI::ButtonStyle::Secondary, "Ready",
                           FeatureUI::ButtonStyle::Primary, false, false);
  rfidDrawTextBoxes();
  rfidRepaintStatusFromCache();
  rfidRedrawActivityLog();
  if (featureHasTouchNavBar()) {
    rfidSetTimeoutNavLabels(s_featureInfoAvailable);
  } else {
    FeatureUI::drawFooterBg();
    FeatureUI::drawButton(s_rfFoot[0]);
    FeatureUI::drawButton(s_rfFoot[1]);
  }

  for (;;) {
    if (rfidPumpSessionUi()) {
      return false;
    }
    rfidTryShowInfo();
    RfidUiEvt e = rfidPollFooter(s_rfFoot, 2, true);
    if (e == RfidUiEvt::Primary) {
      return true;
    }
    if (e == RfidUiEvt::Back) {
      return false;
    }
    delay(8);
  }
}

/** Timeout — stay on 2-box chrome; feature info on Info nav. @return true to retry. */
static bool rfidDismissTimeoutPanel(const char* statusLine, const char* message) {
  rfidSetDynamicPill("WARN", UI_WARN);
  rfidSetBandAux(nullptr);
  rfidDynClearPrev();
  rfidDynamicBand(0, statusLine, "No tag detected");

  String logLine = message;
  const int nl = logLine.indexOf('\n');
  if (nl >= 0) {
    logLine = logLine.substring(0, nl);
  }
  rfidPrint(String("[!] ") + logLine, UI_WARN, false);
  return rfidWaitTimeoutDismiss();
}

static void rfidShowInfoPanel() {
  const bool showTitle = s_featureInfoTitle[0] != '\0';
  const int linesPerPage = rfidInfoOverlayLinesPerPage(showTitle);
  const int pageCount = rfidInfoPanelPageCountForLines(s_featureInfoBody, linesPerPage);
  int page = 0;
  bool redraw = false;
  rfidSetInfoOverlayNavLabels(pageCount);
  rfidDrawInfoOverlay(s_featureInfoTitle, s_featureInfoBody, page, pageCount, linesPerPage);

  for (;;) {
    if (rfidPumpSessionUi()) {
      rfidRedrawListenChrome();
      return;
    }
    if (redraw) {
      rfidDrawInfoOverlay(s_featureInfoTitle, s_featureInfoBody, page, pageCount, linesPerPage);
      redraw = false;
    }

    if (isButtonPressed(BTN_LEFT)) {
      rfidReleaseNavButtons();
      break;
    }
    if (pageCount == 1 && isButtonPressed(BTN_SELECT)) {
      rfidReleaseNavButtons();
      break;
    }
    if (pageCount > 1 && isButtonPressed(BTN_UP) && page < pageCount - 1) {
      rfidReleaseNavButtons();
      page++;
      redraw = true;
      continue;
    }
    if (pageCount > 1 && isButtonPressed(BTN_DOWN) && page > 0) {
      rfidReleaseNavButtons();
      page--;
      redraw = true;
      continue;
    }

    if (featureHasTouchNavBar()) {
      if (isTouchNavButtonPressedEdge(BTN_LEFT) || isTouchNavButtonPressedEdge(BTN_SELECT)) {
        rfidReleaseNavButtons();
        break;
      }
      if (pageCount > 1 && isTouchNavButtonPressedEdge(BTN_UP) && page < pageCount - 1) {
        rfidReleaseNavButtons();
        page++;
        redraw = true;
        continue;
      }
      if (pageCount > 1 && isTouchNavButtonPressedEdge(BTN_DOWN) && page > 0) {
        rfidReleaseNavButtons();
        page--;
        redraw = true;
        continue;
      }
    }

    delay(8);
  }

  rfidRedrawListenChrome();
}

static void rfidTryShowInfo() {
  if (!s_featureInfoAvailable || !s_featureInfoBody[0]) {
    return;
  }

  bool open = false;
  if (featureHasTouchNavBar()) {
    if (isTouchNavButtonPressedEdge(BTN_RIGHT)) {
      rfidReleaseNavButtons();
      open = true;
    }
  } else if (isButtonPressed(BTN_RIGHT)) {
    rfidReleaseNavButtons();
    open = true;
  }
  if (!open) {
    return;
  }

  rfidShowInfoPanel();
}

static void rfidListenTick(const char* statusLine, unsigned long t0) {
  const char* spin = "|/-\\";
  unsigned sec = (unsigned)((millis() - t0) / 1000UL);
  char detail[40];
  if (sec != s_listenSec) {
    s_listenSec = sec;
    snprintf(detail, sizeof(detail), "%u s", sec);
  } else {
    if (millis() - s_listenSpinMs > 320) {
      s_listenSpin = (uint8_t)((s_listenSpin + 1) % 4);
      s_listenSpinMs = millis();
    }
    snprintf(detail, sizeof(detail), "%u s  %c", sec, spin[s_listenSpin]);
  }
  rfidDynamicBand(0, statusLine, detail);
}

/** Full chrome once — listening: NFC Status + Activity (info via nav button). */
static void rfidShellListen(const char* title, const char* footerLabel, const char* infoBody) {
  rfidListenShellReset();
  rfidDynClearPrev();
  rfidSetDynamicPill("SCAN", UI_WARN);
  rfidFeatureSetup(title);
  rfidSetDetailBoxVisible(false);
  const char* sub = (s_pn532VerStr[0] != '\0') ? s_pn532VerStr : nullptr;
  rfidSetBandAux(sub);
  const char* info = (infoBody && infoBody[0]) ? infoBody : "Waiting for tag...";
  rfidSetFeatureInfo(title, info);
  rfidDrawShellFooter1(footerLabel);
  rfidDrawHint(false);
  rfidDrawStaticStatusLines();
  rfidDynamicBand(0, "Ready", "");
  rfidPrint("[*] Waiting for tag...", UI_DIM_TEXT, false);
}

/** Full chrome once — progress: NFC Status + Activity (info via nav button). */
static void rfidShellProgress(const char* mainTitle, const char* stepLine, const char* footerLabel,
                              const char* infoBody = nullptr) {
  rfidListenShellReset();
  rfidDynClearPrev();
  rfidSetDynamicPill("WORK", UI_OK);
  rfidFeatureSetup(mainTitle);
  rfidSetDetailBoxVisible(false);
  rfidDrawTextBoxes();
  rfidSetBandAux(stepLine);
  const char* info = (infoBody && infoBody[0]) ? infoBody : stepLine;
  rfidSetFeatureInfo(mainTitle, info);
  rfidDrawShellFooter1(footerLabel);
  rfidDrawHint(false);
  rfidDrawStaticStatusLines();
  rfidDynamicBand(0, stepLine, "");
  rfidPrint(String("[!] ") + stepLine, UI_TEXT, false);
  rfidRedrawNavChrome();
}

/** Switch listen → progress without wiping chrome or activity log. */
static void rfidTransitionToProgress(const char* title, const char* stepLine, const char* footerLabel,
                                     const char* infoBody) {
  (void)infoBody;
  if (title && title[0]) {
    rfidUpdateToolbarTitle(title);
  }
  rfidListenShellReset();
  rfidDynClearPrev();
  rfidSetDynamicPill("WORK", UI_OK);
  rfidSetDetailBoxVisible(false);
  rfidSetBandAux(stepLine);
  rfidDrawShellFooter1(footerLabel);
  rfidDrawTextBoxes();
  rfidDrawStaticStatusLines();
  rfidDynamicBand(0, stepLine, "");
  rfidPrint(String("[!] ") + stepLine, UI_TEXT, false);
}

static void rfidLayoutFull(const char* title, const char* subtitleOrNull, const char* body,
                           bool twoButtons, const char* primaryLabel,
                           FeatureUI::ButtonStyle primaryStyle, bool primaryDisabled) {
  applyThemeToPalette(settings().theme);
  rfidResetUiState();
  rfidClearBody(TFT_BLACK);
  drawStatusBar(readBatteryVoltage(), true);
  s_rfidBandAux[0] = '\0';
  rfidRunToolbar(title);

  const int boxY = kRfidStatusY;
  const int boxBottom = rfidDetailBottom();
  const int boxH = boxBottom - boxY;
  if (boxH > 12) {
    tft.drawRoundRect(4, boxY, TFT_WIDTH - 8, boxH, 3, UI_LINE);
    tft.setTextSize(1);
    tft.setTextColor(UI_DIM_TEXT, TFT_BLACK);
    tft.drawString("Details", 8, boxY + 3);
    const int innerX = kRfidDetailPadX;
    const int innerW = kRfidDetailInnerW;
    const bool hasSub = subtitleOrNull && subtitleOrNull[0];
    int tagTop = boxY + kRfidBoxHeaderH + 4;
    int bodyTop = tagTop + RF_TAG_H + RF_TAG_GAP;
    if (hasSub) {
      tft.setTextFont(1);
      tft.setTextColor(UI_DIM_TEXT, TFT_BLACK);
      String sub = subtitleOrNull;
      const bool wasLong = tft.textWidth(sub) > innerW;
      while (sub.length() > 0 && tft.textWidth(wasLong ? sub + "..." : sub) > innerW) {
        sub.remove(sub.length() - 1);
      }
      if (wasLong) {
        sub += "...";
      }
      tft.setCursor(innerX, boxY + kRfidBoxHeaderH + 2);
      tft.print(sub);
      tagTop = boxY + kRfidBoxHeaderH + 16;
      bodyTop = tagTop + RF_TAG_H + RF_TAG_GAP;
    }
    const char* tag = (primaryStyle == FeatureUI::ButtonStyle::Danger) ? "CAUTION" : "DETAILS";
    tft.setTextFont(1);
    tft.fillRoundRect(innerX, tagTop, 52, RF_TAG_H, 7, DARK_GRAY);
    tft.setTextColor(UI_ICON, DARK_GRAY);
    tft.setCursor(innerX + 6, tagTop + 3);
    tft.print(tag);
    rfidPrintWrappedStepBg(innerX, bodyTop, innerW, body, RF_BODY_LINE_PX, UI_TEXT, TFT_BLACK,
                           boxBottom - 4);
  }

  rfidRedrawNavChrome();

  if (twoButtons && primaryLabel) {
    rfidDrawShellFooter2(primaryLabel, primaryStyle, primaryDisabled);
    rfidDrawHint(true);
  } else {
    rfidDrawShellFooter1("Back");
    rfidDrawHint(false);
  }
}

static bool rfidSubtitleIsFailure(const char* sub) {
  if (!sub || !sub[0]) {
    return false;
  }
  return strstr(sub, "fail") || strstr(sub, "Fail") || strstr(sub, "Timeout") ||
         strstr(sub, "Skipped") || strstr(sub, "No tag") || strstr(sub, "Unsupported") ||
         strstr(sub, "Aborted") || strstr(sub, "Stopped") || strstr(sub, "No write") ||
         strstr(sub, "lost") || strstr(sub, "Lost") || strstr(sub, "Incomplete");
}

/** Result dismiss: Exit only on success; Exit + Ready when failed. */
static void rfidWaitResultDismiss(bool offerRetry) {
  if (offerRetry) {
    if (rfidWaitTimeoutDismiss()) {
      s_rfidRetrySession = true;
    }
    return;
  }
  rfidWaitTwoBoxDismiss();
}

static void rfidPresentResult(const char* title, const char* sub, const char* body,
                              const char* detailTag = "RESULT", const char* pillLabel = nullptr) {
  (void)detailTag;
  if (!s_rfidBoxesDrawn) {
    rfidFeatureSetup(title ? title : "RFID");
  } else if (title && title[0]) {
    rfidUpdateToolbarTitle(title);
  }

  rfidListenShellReset();
  rfidDynClearPrev();

  const bool failed = rfidSubtitleIsFailure(sub);
  if (pillLabel && pillLabel[0]) {
    rfidSetDynamicPill(pillLabel, failed ? UI_WARN : UI_OK);
  } else {
    rfidSetDynamicPill(failed ? "WARN" : "DONE", failed ? UI_WARN : UI_OK);
  }
  rfidSetBandAux(nullptr);
  rfidDrawStaticStatusLines();
  rfidDynamicBand(0, title ? title : "Done", sub && sub[0] ? sub : "Complete");
  if (sub && sub[0]) {
    rfidPrint(String("[") + (failed ? "!" : "+") + "] " + sub, failed ? UI_WARN : UI_OK, false);
  }
  if (body && body[0]) {
    String remaining = body;
    int lines = 0;
    while (remaining.length() > 0 && lines < 8) {
      const int nl = remaining.indexOf('\n');
      String line = (nl >= 0) ? remaining.substring(0, nl) : remaining;
      remaining = (nl >= 0) ? remaining.substring(nl + 1) : "";
      line.trim();
      if (line.length() > 0) {
        rfidPrint(line, failed ? UI_WARN : UI_TEXT, false);
        lines++;
      }
    }
  }
  rfidWaitResultDismiss(failed);
}

static void rfidResultAndDismiss(const char* title, const char* sub, const char* body) {
  rfidPresentResult(title, sub, body);
}

/** @return true = primary (right) action, false = back */
static bool rfidRunTwoButtonDialog(const char* title, const char* sub, const char* body,
                                   const char* primaryLabel, FeatureUI::ButtonStyle primaryStyle) {
  rfidLayoutFull(title, sub, body, true, primaryLabel, primaryStyle, false);
  for (;;) {
    if (rfidPumpSessionUi()) {
      return false;
    }
    RfidUiEvt e = rfidPollFooter(s_rfFoot, 2, true);
    if (e == RfidUiEvt::Back) {
      return false;
    }
    if (e == RfidUiEvt::Primary) {
      return true;
    }
    delay(8);
  }
}

/** 2-box confirm: Back cancels, primary continues. */
static bool rfidRunTwoBoxConfirm(const char* title, const char* statusLine, const char* statusDetail,
                                 const char* activityMsg, const char* infoBody,
                                 const char* primaryLabel) {
  rfidListenShellReset();
  rfidDynClearPrev();
  rfidSetDynamicPill("READY", UI_OK);
  rfidFeatureSetup(title);
  rfidSetDetailBoxVisible(false);
  rfidSetFeatureInfo(title, infoBody ? infoBody : statusLine);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, statusLine, statusDetail ? statusDetail : "");
  if (activityMsg && activityMsg[0]) {
    rfidPrint(activityMsg, UI_TEXT, false);
  }
  rfidDrawShellFooter2(primaryLabel, FeatureUI::ButtonStyle::Primary, false);
  rfidDrawHint(true);

  for (;;) {
    if (rfidPumpSessionUi()) {
      return false;
    }
    rfidTryShowInfo();
    RfidUiEvt e = rfidPollFooter(s_rfFoot, 2, true);
    if (e == RfidUiEvt::Back) {
      return false;
    }
    if (e == RfidUiEvt::Primary) {
      return true;
    }
    delay(8);
  }
}

static bool rfidPollListenUi() {
  if (rfidPumpSessionUi()) {
    return true;
  }
  rfidTryShowInfo();
  return rfidPollFooter(s_rfFoot, 1, false) != RfidUiEvt::None;
}

static bool rfidPollCancel() {
  return rfidPollListenUi();
}

static bool tryMagicBackdoor() {
  uint8_t commands[][2] = {{0x40, 0x00}, {0x43, 0x00}};
  uint8_t response[32];
  uint8_t responseLength = 32;
  for (int i = 0; i < 2; i++) {
    if (s_nfc.inDataExchange(commands[i], sizeof(commands[i]), response, &responseLength)) {
      return true;
    }
  }
  return false;
}

/** True if the same ISO14443A tag is still on the coil (short poll). */
static bool rfidTagStillPresent(const uint8_t* uid, uint8_t uidLen) {
  uint8_t uidNow[7] = {0};
  uint8_t lenNow = 0;
  if (!s_nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uidNow, &lenNow, 80)) {
    return false;
  }
  if (lenNow != uidLen) {
    return false;
  }
  return memcmp(uid, uidNow, uidLen) == 0;
}

static bool rfidDumpTagLost(const uint8_t* uid, uint8_t uidLen, unsigned blockOrPage) {
  if (rfidTagStillPresent(uid, uidLen)) {
    return false;
  }
  rfidRestoreBus();
  char body[160];
  snprintf(body, sizeof(body),
           "Tag left the field during dump\n(at block/page %u).\n\n"
           "Keep the tag on the coil until reading finishes.",
           blockOrPage);
  rfidResultAndDismiss("Dump", "Tag lost", body);
  return true;
}

static CardType detectCardType(uint8_t* uid, uint8_t uidLength) {
  if (uidLength != 4 && uidLength != 7) {
    return UNKNOWN;
  }
  uint8_t keyA[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  if (s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, 0, 0, keyA)) {
    return MIFARE_CLASSIC;
  }
  uint8_t data[16];
  if (s_nfc.mifareultralight_ReadPage(4, data)) {
    uint8_t cmd[] = {0x60};
    uint8_t response[32];
    uint8_t responseLength = 32;
    if (s_nfc.inDataExchange(cmd, sizeof(cmd), response, &responseLength) &&
        responseLength >= 8) {
      if (response[0] == 0x00 && response[1] == 0x04) {
        return NTAG;
      }
    }
    return MIFARE_ULTRALIGHT;
  }
  uint8_t cmd[] = {0x5A, 0x00, 0x00, 0x00};
  uint8_t response[32];
  uint8_t responseLength = 32;
  if (s_nfc.inDataExchange(cmd, sizeof(cmd), response, &responseLength) && responseLength > 0) {
    return MIFARE_DESFIRE;
  }
  return UNKNOWN;
}

static const char* cardTypeStr(CardType t) {
  switch (t) {
    case MIFARE_CLASSIC:
      return "MIFARE Classic";
    case MIFARE_ULTRALIGHT:
      return "Ultralight";
    case NTAG:
      return "NTAG";
    case MIFARE_DESFIRE:
      return "DESFire";
    default:
      return "Unknown";
  }
}

static void uidToHex(char* out, size_t outLen, uint8_t* uid, uint8_t uidLen) {
  size_t pos = 0;
  out[0] = '\0';
  for (uint8_t i = 0; i < uidLen && i < 7u && pos + 3 < outLen; i++) {
    pos += (size_t)snprintf(out + pos, outLen - pos, "%02X", uid[i]);
  }
}

static void formatClassicBlock0(char* out, size_t outLen, const uint8_t* d) {
  snprintf(out, outLen,
           "Sector 0 block 0 (read with key A = FF FF FF FF FF FF):\n"
           "%02X %02X %02X %02X %02X %02X %02X %02X\n"
           "%02X %02X %02X %02X %02X %02X %02X %02X",
           d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8], d[9], d[10], d[11], d[12], d[13],
           d[14], d[15]);
}

namespace RfidNfc {

bool begin() {
  if (s_hwOk) {
    return true;
  }
  rfidAttachBus();
  s_nfc.begin();
  uint32_t ver = s_nfc.getFirmwareVersion();
  if (!ver) {
    rfidPn532VerStr(0);
    restoreSdAfterSharedSpi();
    return false;
  }
  rfidPn532VerStr(ver);
  s_nfc.SAMConfig();
  s_nfc.setPassiveActivationRetries(0xFF);
  s_hwOk = true;
  restoreSdAfterSharedSpi();
  return true;
}

bool hardwareOk() { return s_hwOk; }

/** Clear retry flag before starting a session (menu loop). */
void clearSessionRetry() { s_rfidRetrySession = false; }

/** @return true once if the user chose Ready on a failure result screen. */
bool consumeSessionRetry() {
  if (!s_rfidRetrySession) {
    return false;
  }
  s_rfidRetrySession = false;
  return true;
}

void resetCloneBuffer() {}

static bool rfidTargetSendResponse(const uint8_t* payload, uint8_t payloadLen) {
  uint8_t tx[64];
  if (payloadLen + 1u > sizeof(tx)) {
    payloadLen = (uint8_t)(sizeof(tx) - 1u);
  }
  tx[0] = 0x8E;
  memcpy(tx + 1, payload, payloadLen);
  return s_nfc.setDataTarget(tx, (uint8_t)(payloadLen + 1u)) != 0;
}

/** Wait until an external reader polls us in ISO14443A target mode. */
static bool rfidTargetWaitReader(const char* tickMsg, unsigned long timeoutMs, uint8_t* rx,
                                 uint8_t* rxLen, bool showWaitLog) {
  for (;;) {
    unsigned long t0 = millis();
    if (showWaitLog) {
      rfidListenShellReset();
      rfidPrint("[*] Waiting for external reader...", UI_DIM_TEXT, false);
    }

    for (;;) {
      if (rfidPumpSessionUi()) {
        return false;
      }
      if (rfidPollCancel()) {
        return false;
      }
      rfidListenTick(tickMsg, t0);

      if (s_nfc.AsTarget()) {
        const uint8_t maxLen = *rxLen;
        *rxLen = maxLen;
        if (s_nfc.getDataTarget(rx, rxLen)) {
          return true;
        }
      }

      if (timeoutMs > 0 && (millis() - t0) >= timeoutMs) {
        char tmsg[128];
        snprintf(tmsg, sizeof(tmsg),
                 "No external reader in %lu s.\nTap Ready to wait again.",
                 timeoutMs / 1000UL);
        if (!rfidDismissTimeoutPanel("Timeout", tmsg)) {
          return false;
        }
        rfidPrint("[*] Ready — waiting for reader...", UI_DIM_TEXT, false);
        break;
      }
      delay(25);
    }
  }
}

static bool rfidListenIso14443a(const char* title, const char* footer, uint8_t* uid,
                                uint8_t* uidLenOut, unsigned long timeoutMs, const char* tickMsg,
                                const char* infoBody = nullptr) {
  const char* info = (infoBody && infoBody[0]) ? infoBody : tickMsg;
  for (;;) {
    unsigned long t0 = millis();
    rfidShellListen(title, footer, info);
    for (;;) {
      if (rfidPumpSessionUi()) {
        return false;
      }
      rfidListenTick(tickMsg, t0);
      if (rfidPollCancel()) {
        return false;
      }
      if (s_nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, uidLenOut, 150)) {
        return true;
      }
      if (millis() - t0 > timeoutMs) {
        char tmsg[96];
        snprintf(tmsg, sizeof(tmsg),
                 "No ISO14443A tag in %lu s.\nTap Ready to listen again.",
                 (unsigned long)(timeoutMs / 1000UL));
        if (!rfidDismissTimeoutPanel("Timeout", tmsg)) {
          return false;
        }
        rfidPrint("[*] Ready — listening again...", UI_DIM_TEXT, false);
        break;
      }
      delay(12);
    }
  }
}

void sessionErase() {
  static const char kIntro[] =
      "Clears MIFARE Classic data block 4 (16 bytes to 00) using default key A.\n\n"
      "Ultralight / NTAG are not erased by this mode.\n\n"
      "Hold a Classic tag on the coil.";

  rfidAttachBus();
  uint8_t uid[7] = {0};
  uint8_t uidLength = 0;
  if (!rfidListenIso14443a("Erase", "Cancel", uid, &uidLength, (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Classic tag — block 4 erase", kIntro)) {
    rfidRestoreBus();
    return;
  }

  char uidStr[24] = "";
  uidToHex(uidStr, sizeof(uidStr), uid, uidLength);
  rfidSetDynamicPill("OK", UI_OK);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Tag detected", uidStr);
  rfidPrint(String("[+] Tag detected ") + uidStr, UI_OK, false);

  CardType ct = detectCardType(uid, uidLength);
  if (ct != MIFARE_CLASSIC) {
    rfidRestoreBus();
    rfidPresentResult("Erase", "Skipped", "This erase only targets MIFARE Classic.");
    return;
  }

  uint8_t keyA[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t emptyBlock[16] = {0};
  if (!s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, 4, 0, keyA)) {
    rfidRestoreBus();
    rfidResultAndDismiss("Erase", "Auth failed", "Could not authenticate block 4 with key A.");
    return;
  }
  if (!s_nfc.mifareclassic_WriteDataBlock(4, emptyBlock)) {
    rfidRestoreBus();
    rfidResultAndDismiss("Erase", "Write failed", "Block 4 write was rejected.");
    return;
  }

  rfidRestoreBus();
  char body[180];
  snprintf(body, sizeof(body), "UID %s\nBlock 4 cleared (16 bytes zero).", uidStr);
  rfidResultAndDismiss("Erase", "Done", body);
}

void sessionDump() {
  static const char kIntro[] =
      "Reads Classic blocks 0–63 or UL/NTAG user pages.\n\n"
      "Summary here; full hex prints on Serial Monitor.\n\n"
      "Present tag on the coil.";

  rfidAttachBus();
  uint8_t uid[7] = {0};
  uint8_t uidLength = 0;
  if (!rfidListenIso14443a("Dump", "Cancel", uid, &uidLength, (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Present tag to dump", kIntro)) {
    rfidRestoreBus();
    return;
  }

  char uidStr[24] = "";
  uidToHex(uidStr, sizeof(uidStr), uid, uidLength);
  CardType ct = detectCardType(uid, uidLength);
  rfidSetDynamicPill("OK", UI_OK);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Tag detected", uidStr);
  rfidPrint(String("[+] Tag detected ") + uidStr, UI_OK, false);

  uint8_t keyA[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t data[16];
  int blocksWithData = 0;
  int blocksRead = 0;
  int segmentsExpected = 0;
  static uint8_t dumpBuf[1024]; memset(dumpBuf, 0, sizeof(dumpBuf)); int dumpLen = 0;

  if (ct == MIFARE_CLASSIC) {
    segmentsExpected = 64;
    rfidTransitionToProgress("Dump", "Reading Classic blocks", "Cancel",
                             "Reading MIFARE Classic blocks 0–63.\nFull hex on Serial Monitor.");
    Serial.println(F("\n--- RFID Dump Classic ---"));
    for (uint8_t block = 0; block < 64; block++) {
      char l2[48];
      snprintf(l2, sizeof(l2), "Block %u / 63", (unsigned)block);
      rfidDynamicBand(RF_DYN_TOP_PROG, "Dumping MIFARE Classic", l2);
      char infoLine[72];
      snprintf(infoLine, sizeof(infoLine), "Reading block %u of 63.\nFull hex on Serial Monitor.",
               (unsigned)block);
      rfidRefreshInfoPanel("PROGRESS", infoLine);
      if (rfidPollCancel()) {
        rfidRestoreBus();
        if (!rfidSessionExitRequested()) {
          rfidResultAndDismiss("Dump", "Stopped", "Dump aborted.");
        }
        return;
      }
      const bool ok = s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, block, 0, keyA) &&
                      s_nfc.mifareclassic_ReadDataBlock(block, data);
      if (ok) {
        blocksRead++;
        memcpy(dumpBuf + block * 16, data, 16);
        if ((int)(block + 1) * 16 > dumpLen) dumpLen = (block + 1) * 16;
        bool nz = false;
        for (int i = 0; i < 16; i++) {
          if (data[i] != 0) {
            nz = true;
          }
        }
        if (nz) {
          blocksWithData++;
        }
        Serial.printf("B%u:", (unsigned)block);
        for (int i = 0; i < 16; i++) {
          Serial.printf(" %02X", data[i]);
        }
        Serial.println();
      } else if (rfidDumpTagLost(uid, uidLength, (unsigned)block)) {
        return;
      }
      delay(25);
    }
  } else if (ct == MIFARE_ULTRALIGHT || ct == NTAG) {
    uint8_t maxPages = (ct == MIFARE_ULTRALIGHT) ? 16u : 36u;
    segmentsExpected = (int)maxPages - 4;
    rfidTransitionToProgress("Dump", "Reading user pages", "Cancel",
                             "Reading Ultralight / NTAG user pages.\nFull hex on Serial Monitor.");
    Serial.println(F("\n--- RFID Dump Ultralight / NTAG ---"));
    for (uint8_t page = 4; page < maxPages; page++) {
      char l2[48];
      snprintf(l2, sizeof(l2), "Page %u / %u", (unsigned)page, (unsigned)(maxPages - 1));
      rfidDynamicBand(RF_DYN_TOP_PROG, "Dumping pages", l2);
      char infoLine[72];
      snprintf(infoLine, sizeof(infoLine), "Reading page %u of %u.\nFull hex on Serial Monitor.",
               (unsigned)page, (unsigned)(maxPages - 1));
      rfidRefreshInfoPanel("PROGRESS", infoLine);
      if (rfidPollCancel()) {
        rfidRestoreBus();
        if (!rfidSessionExitRequested()) {
          rfidResultAndDismiss("Dump", "Stopped", "Dump aborted.");
        }
        return;
      }
      uint8_t pg[4];
      if (s_nfc.mifareultralight_ReadPage(page, pg)) {
        blocksRead++;
        memcpy(dumpBuf + page * 4, pg, 4);
        if ((int)(page + 1) * 4 > dumpLen) dumpLen = (page + 1) * 4;
        bool nz = false;
        for (int i = 0; i < 4; i++) {
          if (pg[i] != 0) {
            nz = true;
          }
        }
        if (nz) {
          blocksWithData++;
        }
        Serial.printf("P%u:", (unsigned)page);
        for (int i = 0; i < 4; i++) {
          Serial.printf(" %02X", pg[i]);
        }
        Serial.println();
      } else if (rfidDumpTagLost(uid, uidLength, (unsigned)page)) {
        return;
      }
      delay(18);
    }
  } else {
    rfidRestoreBus();
    rfidResultAndDismiss("Dump", "Unsupported",
                         "Dump targets Classic or Ultralight/NTAG.\nTag did not match.");
    return;
  }

  const bool tagGoneAtEnd = segmentsExpected > 0 && blocksRead > 0 && blocksRead < segmentsExpected &&
                            !rfidTagStillPresent(uid, uidLength);

  rfidRestoreBus();

  if (blocksRead == 0) {
    rfidResultAndDismiss("Dump", "Read failed", "No blocks/pages could be read.\nCheck tag position and keys.");
    return;
  }

  // save the dump to SD /dumps/<uid>.bin + .txt (hex)
  if (dumpLen > 0) {
    restoreSdAfterSharedSpi();
    if (!SD.exists("/dumps")) SD.mkdir("/dumps");
    String base = String("/dumps/") + uidStr;
    File bf = SD.open((base + ".bin").c_str(), FILE_WRITE);
    if (bf) { bf.write(dumpBuf, dumpLen); bf.close(); }
    File tf = SD.open((base + ".txt").c_str(), FILE_WRITE);
    if (tf) {
      tf.print("UID: "); tf.println(uidStr);
      tf.print("Type: "); tf.println(cardTypeStr(ct));
      int per = (ct == MIFARE_CLASSIC) ? 16 : 4;
      for (int off = 0; off + per <= dumpLen; off += per) {
        char ln[72]; int p = 0;
        p += snprintf(ln + p, sizeof(ln) - p, "%03d:", off / per);
        for (int i = 0; i < per; i++) p += snprintf(ln + p, sizeof(ln) - p, " %02X", dumpBuf[off + i]);
        tf.println(ln);
      }
      tf.close();
    }
    rfidPrint(String("[+] saved /dumps/") + uidStr, UI_OK, false);
  }

  if (tagGoneAtEnd) {
    char body[160];
    snprintf(body, sizeof(body),
             "UID: %s\nType: %s\n\nOnly %d of %d blocks read before tag left the field.",
             uidStr, cardTypeStr(ct), blocksRead, segmentsExpected);
    rfidResultAndDismiss("Dump", "Tag lost", body);
    return;
  }

  char body[420];
  const bool partial = segmentsExpected > 0 && blocksRead < segmentsExpected;
  snprintf(body, sizeof(body),
           "UID: %s\nType: %s\n\n"
           "Segments read OK: %d%s\nBlocks/pages with any non-zero byte: %d\n\n"
           "%sOpen Serial Monitor for full hex.",
           uidStr, cardTypeStr(ct), blocksRead,
           partial ? " (partial — some blocks need other keys)" : "",
           blocksWithData, partial ? "Some blocks were skipped (auth/key).\n" : "");
  rfidResultAndDismiss("Dump", "Done", body);
}

void sessionDecodeAccess() {
  static const char kIntro[] =
      "Reads MIFARE Classic sector 1 trailer (block 7) and shows raw access bytes.\n"
      "Uses default keys A/B.\n\n"
      "Present a Classic tag on the coil.";

  rfidAttachBus();
  uint8_t uid[7] = {0};
  uint8_t uidLength = 0;
  if (!rfidListenIso14443a("Decode Access", "Cancel", uid, &uidLength,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS, "Classic tag", kIntro)) {
    rfidRestoreBus();
    return;
  }

  char uidStr[24] = "";
  uidToHex(uidStr, sizeof(uidStr), uid, uidLength);
  rfidSetDynamicPill("OK", UI_OK);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Tag detected", uidStr);
  rfidPrint(String("[+] Tag detected ") + uidStr, UI_OK, false);

  CardType ct = detectCardType(uid, uidLength);
  if (ct != MIFARE_CLASSIC) {
    rfidRestoreBus();
    rfidPresentResult("Decode Access", "Skipped", "Only MIFARE Classic sector trailers.");
    return;
  }

  uint8_t keyA[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t keyB[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t blk[16] = {0};
  bool authenticated = false;
  (void)tryMagicBackdoor();
  if (s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, 7, 0, keyA)) {
    authenticated = true;
  } else if (s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, 7, 1, keyB)) {
    authenticated = true;
  }

  if (!authenticated || !s_nfc.mifareclassic_ReadDataBlock(7, blk)) {
    rfidRestoreBus();
    rfidResultAndDismiss("Decode Access", "Failed", "Could not read block 7 (sector 1 trailer).");
    return;
  }

  uint8_t a6 = blk[6], a7 = blk[7], a8 = blk[8];
  uint8_t c1 = (uint8_t)((a7 >> 5) & 0x01);
  uint8_t c2 = (uint8_t)((a8 >> 1) & 0x01);
  uint8_t c3 = (uint8_t)((a8 >> 5) & 0x01);
  uint8_t accessCond = (uint8_t)((c1 << 2) | (c2 << 1) | c3);

  rfidRestoreBus();

  char body[420];
  snprintf(body, sizeof(body),
           "UID %s\nSector 1 trailer (block 7):\n"
           "%02X %02X %02X %02X %02X %02X %02X %02X\n"
           "%02X %02X %02X %02X %02X %02X %02X %02X\n\n"
           "Access bytes [6..8]: %02X %02X %02X\n"
           "Condition bits C1..C3 (nibble-style): %u %u %u → code %u\n\n"
           "(Interpret with MFC access-bit tables for your sector.)",
           uidStr, blk[0], blk[1], blk[2], blk[3], blk[4], blk[5], blk[6], blk[7], blk[8], blk[9],
           blk[10], blk[11], blk[12], blk[13], blk[14], blk[15], a6, a7, a8, (unsigned)c1,
           (unsigned)c2, (unsigned)c3, (unsigned)accessCond);
  rfidResultAndDismiss("Decode Access", "Block 7", body);
}

void sessionJamReader() {
  static const char kIntro[] =
      "Puts the PN532 into ISO14443A target mode and sends rapid replies toward "
      "an external reader.\n\nKeep antennas close to the reader coil.\n\n"
      "Stop ends the session.";

  rfidAttachBus();
  rfidShellProgress("Jam Reader", "Preparing target mode...", "Stop", kIntro);

  uint8_t rx[64];
  uint8_t rxLen = sizeof(rx);
  if (!rfidTargetWaitReader("Waiting for reader", RFID_TARGET_WAIT_TIMEOUT_MS, rx, &rxLen, true)) {
    rfidRestoreBus();
    return;
  }

  rfidSetDynamicPill("JAM", UI_WARN);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Jam active", "Flooding external reader");
  rfidPrint("[+] Reader detected", UI_OK, false);

  static const uint8_t kJamResp[] = {0xFF, 0xFF, 0xFF, 0xFF};
  unsigned long lastUiMs = 0;
  bool pendingRx = true;

  for (;;) {
    if (rfidPumpSessionUi()) {
      break;
    }
    if (rfidPollCancel()) {
      break;
    }

    if (pendingRx) {
      if (!rfidTargetSendResponse(kJamResp, sizeof(kJamResp))) {
        rfidDynamicBand(0, "Jam active", "Waiting for reader...");
        pendingRx = rfidTargetWaitReader("Waiting for reader", 0, rx, &rxLen, false);
        if (!pendingRx) {
          break;
        }
        rfidPrint("[+] Reader reconnected", UI_OK, false);
        continue;
      }
      pendingRx = false;
    }

    rxLen = sizeof(rx);
    if (s_nfc.getDataTarget(rx, &rxLen)) {
      pendingRx = true;
      const unsigned long now = millis();
      if (now - lastUiMs >= 200) {
        rfidDynamicBand(0, "Jam active", "Reader RF collision / flood");
        lastUiMs = now;
      }
    } else {
      const unsigned long now = millis();
      if (now - lastUiMs >= 200) {
        rfidDynamicBand(0, "Jam active", "Waiting for reader...");
        lastUiMs = now;
      }
      pendingRx = rfidTargetWaitReader("Waiting for reader", 0, rx, &rxLen, false);
      if (!pendingRx) {
        break;
      }
      rfidPrint("[+] Reader reconnected", UI_OK, false);
    }
    delay(5);
  }

  s_nfc.SAMConfig();
  s_nfc.setPassiveActivationRetries(0xFF);
  rfidRestoreBus();
  if (rfidSessionExitRequested()) {
    return;
  }
  rfidResultAndDismiss("Jam Reader", "Stopped", "SAM reconfigured; reader mode restored.");
}

void sessionDisruptEmulate() {
  static const char kIntro[] =
      "Target mode: cycles payloads (FF / 00 / random) on each exchange.\n"
      "Use only on gear you own or are permitted to test.\n\n"
      "Stop ends the session.";

  rfidAttachBus();
  rfidShellProgress("Disrupt Emulate", "Preparing target mode...", "Stop", kIntro);

  uint8_t rx[64];
  uint8_t rxLen = sizeof(rx);
  if (!rfidTargetWaitReader("Waiting for reader", RFID_TARGET_WAIT_TIMEOUT_MS, rx, &rxLen, true)) {
    rfidRestoreBus();
    return;
  }

  rfidSetDynamicPill("TX", UI_WARN);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Disrupt active", "FF / 00 / random payloads");
  rfidPrint("[+] Reader detected", UI_OK, false);

  uint8_t txPayload[16];
  uint8_t cycle = 0;
  unsigned long lastUiMs = 0;
  bool pendingRx = true;

  for (;;) {
    if (rfidPumpSessionUi()) {
      break;
    }
    if (rfidPollCancel()) {
      break;
    }

    if (pendingRx) {
      if (cycle % 3 == 0) {
        memset(txPayload, 0xFF, sizeof(txPayload));
      } else if (cycle % 3 == 1) {
        memset(txPayload, 0x00, sizeof(txPayload));
      } else {
        for (unsigned i = 0; i < sizeof(txPayload); i++) {
          txPayload[i] = (uint8_t)(random(256));
        }
      }
      cycle++;

      if (!rfidTargetSendResponse(txPayload, sizeof(txPayload))) {
        rfidDynamicBand(0, "Disrupt active", "Waiting for reader...");
        pendingRx = rfidTargetWaitReader("Waiting for reader", 0, rx, &rxLen, false);
        if (!pendingRx) {
          break;
        }
        rfidPrint("[+] Reader reconnected", UI_OK, false);
        continue;
      }
      pendingRx = false;
    }

    rxLen = sizeof(rx);
    if (s_nfc.getDataTarget(rx, &rxLen)) {
      pendingRx = true;
      const unsigned long now = millis();
      if (now - lastUiMs >= 200) {
        rfidDynamicBand(0, "Disrupt active", "FF / 00 / random payloads");
        lastUiMs = now;
      }
    } else {
      const unsigned long now = millis();
      if (now - lastUiMs >= 200) {
        rfidDynamicBand(0, "Disrupt active", "Waiting for reader...");
        lastUiMs = now;
      }
      pendingRx = rfidTargetWaitReader("Waiting for reader", 0, rx, &rxLen, false);
      if (!pendingRx) {
        break;
      }
      rfidPrint("[+] Reader reconnected", UI_OK, false);
    }
    delay(5);
  }

  s_nfc.SAMConfig();
  s_nfc.setPassiveActivationRetries(0xFF);
  rfidRestoreBus();
  if (rfidSessionExitRequested()) {
    return;
  }
  rfidResultAndDismiss("Disrupt Emulate", "Stopped", "SAM reconfigured.");
}

void sessionCardReader() {
  static const char kIntro[] =
      "Passive ISO14443A read.\n\n"
      "Hold the tag flat on the coil. UID, tag type, and memory samples appear here after scan.";

  uint8_t uid[7] = {0};
  uint8_t uidLength = 0;
  rfidAttachBus();

  if (!rfidListenIso14443a("Card Reader", "Cancel", uid, &uidLength,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Listening — present ISO14443A tag", kIntro)) {
    rfidRestoreBus();
    return;
  }

  char uidStr[24] = "";
  uidToHex(uidStr, sizeof(uidStr), uid, uidLength);
  CardType ct = detectCardType(uid, uidLength);

  char classicBlk[200] = "";
  if (ct == MIFARE_CLASSIC) {
    uint8_t keyA[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    uint8_t data[16];
    if (s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, 0, 0, keyA) &&
        s_nfc.mifareclassic_ReadDataBlock(0, data)) {
      formatClassicBlock0(classicBlk, sizeof(classicBlk), data);
    } else {
      snprintf(classicBlk, sizeof(classicBlk),
               "Sector 0 block 0 was not readable using default key A (FF FF FF FF FF FF).");
    }
  }

  char ulSample[240] = "";
  if (ct == MIFARE_ULTRALIGHT || ct == NTAG) {
    uint8_t pg[4][4];
    bool ok = true;
    for (int pi = 0; pi < 4; pi++) {
      if (!s_nfc.mifareultralight_ReadPage((uint8_t)(4 + pi), pg[pi])) {
        ok = false;
      }
    }
    if (ok) {
      snprintf(ulSample, sizeof(ulSample),
               "User memory sample (pages 4–7, 4 bytes each):\n"
               "P4  %02X %02X %02X %02X\n"
               "P5  %02X %02X %02X %02X\n"
               "P6  %02X %02X %02X %02X\n"
               "P7  %02X %02X %02X %02X",
               pg[0][0], pg[0][1], pg[0][2], pg[0][3], pg[1][0], pg[1][1], pg[1][2], pg[1][3],
               pg[2][0], pg[2][1], pg[2][2], pg[2][3], pg[3][0], pg[3][1], pg[3][2], pg[3][3]);
    } else {
      snprintf(ulSample, sizeof(ulSample), "Pages 4–7 could not all be read.");
    }
  }

  const char* fw = s_pn532VerStr[0] ? s_pn532VerStr : "PN532 (version not cached)";
  char body[640];
  snprintf(body, sizeof(body),
           "Reader IC: %s\n\n"
           "UID (hex): %s\n"
           "UID length: %u bytes\n"
           "Detected type: %s\n"
           "Type code (internal): %d\n",
           fw, uidStr, (unsigned)uidLength, cardTypeStr(ct), (int)ct);

  if (ct == MIFARE_CLASSIC && classicBlk[0]) {
    size_t len = strlen(body);
    snprintf(body + len, sizeof(body) - len, "\n%s", classicBlk);
  }
  if ((ct == MIFARE_ULTRALIGHT || ct == NTAG) && ulSample[0]) {
    size_t len = strlen(body);
    snprintf(body + len, sizeof(body) - len, "\n\n%s", ulSample);
  }
  if (ct == MIFARE_DESFIRE) {
    size_t len = strlen(body);
    snprintf(body + len, sizeof(body) - len, "\n\n"
             "DESFire / ISO-DEP-style tag detected.\n"
             "This tool only dumps UID here; full DESFire ops need other APDUs.");
  }
  if (ct == UNKNOWN) {
    size_t len = strlen(body);
    snprintf(body + len, sizeof(body) - len, "\n\n"
             "Family could not be determined from quick probes.");
  }

  rfidRestoreBus();

  rfidSetDynamicPill("OK", UI_OK);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Tag detected", uidStr);
  rfidPrint(String("[+] ") + cardTypeStr(ct) + "  " + uidStr, UI_OK, false);
  if (ct == MIFARE_CLASSIC && classicBlk[0]) {
    rfidPrint(classicBlk, UI_DIM_TEXT, false);
  }
  (void)body;
  rfidWaitTwoBoxDismiss();
}

static uint8_t s_srcData[16][3][16];
static uint8_t s_srcPages[ESP32DIV_RFID_SRC_PAGES][4];

void sessionClone() {
  uint8_t uid[7] = {0};
  uint8_t uidLength = 0;
  uint8_t keyA[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t keyB[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t keyZero[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  uint8_t data[16];
  uint8_t srcUidCopy[7];

#if RFID_UID_CLONE
  const char* introFoot =
      "Default keys (A/B) and zero.\nUID byte clone on Gen2 \"magic\" cards when detected.";
#else
  const char* introFoot = "Default keys (A/B) and zero. UID block may stay factory.";
#endif

  char introBody[220];
  snprintf(introBody, sizeof(introBody),
           "Two-tag flow: read source, confirm, then write a blank of the same type.\n\n%s\n\n"
           "Step 1/4: present the SOURCE tag on the coil.",
           introFoot);

  rfidAttachBus();
  if (!rfidListenIso14443a("Clone", "Cancel", uid, &uidLength,
                           (unsigned long)RFID_CLONE_PHASE_TIMEOUT_MS,
                           "Step 1/4 — Present SOURCE tag", introBody)) {
    rfidRestoreBus();
    return;
  }

  memcpy(srcUidCopy, uid, uidLength);
  char uidStr[24] = "";
  uidToHex(uidStr, sizeof(uidStr), uid, uidLength);
  rfidSetDynamicPill("OK", UI_OK);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Source tag detected", uidStr);
  rfidPrint(String("[+] Source ") + uidStr, UI_OK, false);

  CardType srcType = detectCardType(uid, uidLength);
  if (srcType == UNKNOWN) {
    rfidRestoreBus();
    rfidResultAndDismiss("Clone", "Unsupported", "Could not classify tag.\nNeed Classic, Ultralight, or NTAG.");
    return;
  }

  memset(s_srcData, 0, sizeof(s_srcData));
  memset(s_srcPages, 0, sizeof(s_srcPages));
  bool readOk = true;

  if (srcType == MIFARE_CLASSIC) {
    rfidTransitionToProgress("Clone", "Step 2/4 — Read source", "Cancel",
                             "Reading source Classic data blocks 0–47.");
    for (uint8_t sector = 0; sector < 16 && readOk; sector++) {
      char l1[48];
      char l2[48];
      snprintf(l1, sizeof(l1), "Classic — reading data blocks");
      snprintf(l2, sizeof(l2), "Sector %u / 15", (unsigned)sector);
      rfidDynamicBand(RF_DYN_TOP_PROG, l1, l2);
      char infoLine[64];
      snprintf(infoLine, sizeof(infoLine), "Reading sector %u of 15.", (unsigned)sector);
      rfidRefreshInfoPanel("PROGRESS", infoLine);
      if (rfidPollCancel()) {
        rfidRestoreBus();
        return;
      }
      for (uint8_t block = 0; block < 3; block++) {
        uint8_t blockNum = (uint8_t)(sector * 4 + block);
        bool auth =
            s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, blockNum, 0, keyA);
        if (!auth) {
          auth = s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, blockNum, 1, keyB);
        }
        if (auth) {
          if (s_nfc.mifareclassic_ReadDataBlock(blockNum, data)) {
            memcpy(s_srcData[sector][block], data, 16);
          } else {
            readOk = false;
          }
        } else {
          readOk = false;
        }
        delay(18);
      }
    }
  } else if (srcType == MIFARE_ULTRALIGHT || srcType == NTAG) {
    uint8_t maxPages = (srcType == MIFARE_ULTRALIGHT) ? 16u : 36u;
    rfidTransitionToProgress("Clone", "Step 2/4 — Read source", "Cancel",
                             "Reading source Ultralight / NTAG user pages.");
    for (uint8_t page = 4; page < maxPages; page++) {
      char l2[40];
      snprintf(l2, sizeof(l2), "Page %u / %u", (unsigned)page, (unsigned)(maxPages - 1));
      rfidDynamicBand(RF_DYN_TOP_PROG, "Ultralight / NTAG — user pages", l2);
      char infoLine[64];
      snprintf(infoLine, sizeof(infoLine), "Reading page %u of %u.", (unsigned)page,
               (unsigned)(maxPages - 1));
      rfidRefreshInfoPanel("PROGRESS", infoLine);
      if (rfidPollCancel()) {
        rfidRestoreBus();
        return;
      }
      if (s_nfc.mifareultralight_ReadPage(page, data)) {
        memcpy(s_srcPages[page], data, 4);
      } else {
        readOk = false;
      }
      delay(12);
    }
  }

  rfidRestoreBus();

  if (!readOk) {
    rfidResultAndDismiss("Clone", "Read failed", "Some blocks/pages did not read.\nCheck keys or tag damage.");
    return;
  }

  static const char kConfirmInfo[] =
      "Source data is stored in device memory.\n\n"
      "Remove the source tag from the coil, then tap Clone to present a blank tag "
      "of the same type.\n\n"
      "Back cancels without writing anything.";

  char confirmDetail[56];
  snprintf(confirmDetail, sizeof(confirmDetail), "%s  %s", uidStr, cardTypeStr(srcType));
  char confirmLog[128];
  snprintf(confirmLog, sizeof(confirmLog),
           "[+] Source copied (%s, %s).\n[*] Remove source — tap Clone.",
           uidStr, cardTypeStr(srcType));

  if (!rfidRunTwoBoxConfirm("Clone", "Step 3/4 — Confirm clone", confirmDetail, confirmLog,
                            kConfirmInfo, "Clone")) {
    return;
  }

  static const char kBlankInfo[] =
      "Step 4/4: present a blank tag of the same type as the source.\n\n"
      "Writing starts automatically after the blank tag is detected.";

  rfidAttachBus();
  if (!rfidListenIso14443a("Clone", "Cancel", uid, &uidLength,
                           (unsigned long)RFID_CLONE_PHASE_TIMEOUT_MS,
                           "Step 4/4 — Present BLANK tag", kBlankInfo)) {
    rfidRestoreBus();
    return;
  }

  char blankUidStr[24] = "";
  uidToHex(blankUidStr, sizeof(blankUidStr), uid, uidLength);
  rfidSetDynamicPill("OK", UI_OK);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Blank tag detected", blankUidStr);
  rfidPrint(String("[+] Blank ") + blankUidStr, UI_OK, false);

  CardType blankType = detectCardType(uid, uidLength);
  if (blankType != srcType) {
    rfidRestoreBus();
    rfidResultAndDismiss("Clone", "Type mismatch", "Blank must match source family.");
    return;
  }

  bool cloneOk = true;
  int blocksDone = 0;
#if RFID_UID_CLONE
  bool gen2MagicDetected = false;
#endif

  if (blankType == MIFARE_CLASSIC) {
    bool magic = tryMagicBackdoor();
#if RFID_UID_CLONE
    gen2MagicDetected = magic;
#else
    (void)magic;
#endif
    bool uidWritten = false;
#if RFID_UID_CLONE
    if (magic) {
      bool ok = s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, 0, 0, keyA);
      if (!ok) {
        ok = s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, 0, 1, keyB);
      }
      if (!ok) {
        ok = s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, 0, 0, keyZero);
      }
      if (ok) {
        uint8_t block0Data[16];
        memcpy(block0Data, srcUidCopy, uidLength);
        block0Data[4] =
            (uint8_t)(block0Data[0] ^ block0Data[1] ^ block0Data[2] ^ block0Data[3]);
        memcpy(&block0Data[5], &s_srcData[0][0][5], 11);
        if (s_nfc.mifareclassic_WriteDataBlock(0, block0Data)) {
          blocksDone++;
          uidWritten = true;
        } else {
          cloneOk = false;
        }
      } else {
        cloneOk = false;
      }
    }
#else
    (void)magic;
    (void)uidWritten;
#endif
    rfidTransitionToProgress("Clone", "Writing — Classic", "Cancel",
                             "Writing copied Classic blocks to blank tag.");
    for (uint8_t sector = 0; sector < 16; sector++) {
      char l2[40];
      snprintf(l2, sizeof(l2), "Sector %u / 15", (unsigned)sector);
      rfidDynamicBand(RF_DYN_TOP_PROG, "Writing copied blocks", l2);
      char infoLine[64];
      snprintf(infoLine, sizeof(infoLine), "Writing sector %u of 15.", (unsigned)sector);
      rfidRefreshInfoPanel("PROGRESS", infoLine);
      if (rfidPollCancel()) {
        rfidRestoreBus();
        if (!rfidSessionExitRequested()) {
          rfidResultAndDismiss("Clone", "Stopped", "Clone aborted mid-write.");
        }
        return;
      }
      for (uint8_t block = 0; block < 3; block++) {
        uint8_t blockNum = (uint8_t)(sector * 4 + block);
#if RFID_UID_CLONE
        if (magic && uidWritten && sector == 0 && block == 0) {
          continue;
        }
#endif
        bool auth =
            s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, blockNum, 0, keyA);
        if (!auth) {
          auth = s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, blockNum, 1, keyB);
        }
        if (!auth) {
          auth = s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, blockNum, 0, keyZero);
        }
        if (auth) {
          if (s_nfc.mifareclassic_WriteDataBlock(blockNum, s_srcData[sector][block])) {
            blocksDone++;
          } else {
            cloneOk = false;
          }
        } else {
          cloneOk = false;
        }
        delay(28);
      }
    }
  } else if (blankType == MIFARE_ULTRALIGHT || blankType == NTAG) {
    uint8_t maxPages = (blankType == MIFARE_ULTRALIGHT) ? 16u : 36u;
    rfidTransitionToProgress("Clone", "Writing — Ultralight / NTAG", "Cancel",
                             "Writing copied pages to blank tag.");
    for (uint8_t page = 4; page < maxPages; page++) {
      char l2[40];
      snprintf(l2, sizeof(l2), "Page %u / %u", (unsigned)page, (unsigned)(maxPages - 1));
      rfidDynamicBand(RF_DYN_TOP_PROG, "Writing copied pages", l2);
      char infoLine[64];
      snprintf(infoLine, sizeof(infoLine), "Writing page %u of %u.", (unsigned)page,
               (unsigned)(maxPages - 1));
      rfidRefreshInfoPanel("PROGRESS", infoLine);
      if (rfidPollCancel()) {
        rfidRestoreBus();
        if (!rfidSessionExitRequested()) {
          rfidResultAndDismiss("Clone", "Stopped", "Clone aborted mid-write.");
        }
        return;
      }
      if (s_nfc.mifareultralight_WritePage(page, s_srcPages[page])) {
        blocksDone++;
      } else {
        cloneOk = false;
      }
      delay(18);
    }
  }

  rfidRestoreBus();

  char summary[512];
  const char* fw = s_pn532VerStr[0] ? s_pn532VerStr : "PN532";
#if RFID_UID_CLONE
  snprintf(summary, sizeof(summary),
           "%s\n\n"
           "Source UID: %s\n"
           "Blank UID:    %s\n"
           "Tag type:     %s\n"
           "Reader IC:    %s\n\n"
           "Approx. write ops OK: %d\n"
           "Gen2 magic UID path: %s",
           cloneOk ? "Clone finished." : "Clone finished with some errors.",
           uidStr, blankUidStr, cardTypeStr(srcType), fw, blocksDone,
           gen2MagicDetected ? "detected (UID block attempted)" : "not detected");
#else
  snprintf(summary, sizeof(summary),
           "%s\n\n"
           "Source UID: %s\n"
           "Blank UID:    %s\n"
           "Tag type:     %s\n"
           "Reader IC:    %s\n\n"
           "Approx. write ops OK: %d",
           cloneOk ? "Clone finished." : "Clone finished with some errors.",
           uidStr, blankUidStr, cardTypeStr(srcType), fw, blocksDone);
#endif

  rfidResultAndDismiss("Clone", "Done", summary);
}

void sessionTagDisrupt() {
  static const char kIntro[] =
      "Writes sector trailer blocks on MIFARE Classic (default key A).\n"
      "Bad access bits can brick a tag.\n\n"
      "Only use tags you own or are allowed to modify.\n\n"
      "Present a Classic tag (~12 s window).";

  uint8_t uid[7] = {0};
  uint8_t uidLength = 0;
  uint8_t maliciousData[16];
  uint8_t key[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  static const uint8_t sectorTrailers[] = {3,  7,  11, 15, 19, 23, 27, 31,
                                           35, 39, 43, 47, 51, 55, 59, 63};
  bool any = false;
  int trailersOk = 0;
  int authFail = 0;

  rfidAttachBus();
  if (!rfidListenIso14443a("Tag Disrupt", "Cancel", uid, &uidLength, 12000UL,
                           "Classic tag — hold on coil (~12 s window)", kIntro)) {
    rfidRestoreBus();
    return;
  }

  CardType ct = detectCardType(uid, uidLength);
  char uidStr[24] = "";
  uidToHex(uidStr, sizeof(uidStr), uid, uidLength);
  rfidSetDynamicPill("OK", UI_OK);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Tag detected", uidStr);
  rfidPrint(String("[+] Tag detected ") + uidStr, UI_OK, false);

  if (ct != MIFARE_CLASSIC) {
    rfidRestoreBus();
    char msg[120];
    snprintf(msg, sizeof(msg), "Tag types as %s.\nDisrupt targets Classic trailers only.",
             cardTypeStr(ct));
    rfidResultAndDismiss("Tag Disrupt", "Skipped", msg);
    return;
  }

  rfidTransitionToProgress("Tag Disrupt", "Writing sector trailers", "Cancel",
                           "Rotating trailer write patterns.\n16 sector trailers targeted.");
  rfidSetDynamicPill("WRITE", UI_WARN);
  for (uint8_t i = 0; i < 16; i++) {
    uint8_t block = sectorTrailers[i];
    char l2[48];
    snprintf(l2, sizeof(l2), "Trailer block %u — sector %u", (unsigned)block, (unsigned)i);
    rfidDynamicBand(RF_DYN_TOP_PROG, "Rotating trailer pattern", l2);
    char infoLine[72];
    snprintf(infoLine, sizeof(infoLine), "Writing trailer block %u (sector %u).", (unsigned)block,
             (unsigned)i);
    rfidRefreshInfoPanel("PROGRESS", infoLine);
    if (rfidPollCancel()) {
      rfidRestoreBus();
      if (!rfidSessionExitRequested()) {
        rfidResultAndDismiss("Tag Disrupt", "Stopped", "Aborted mid-write.");
      }
      return;
    }

    if (i % 3 == 0) {
      memset(maliciousData, 0xFF, 16);
    } else if (i % 3 == 1) {
      memset(maliciousData, 0x00, 16);
    } else {
      for (uint8_t j = 0; j < 16; j++) {
        maliciousData[j] = (uint8_t)random(256);
      }
    }
    maliciousData[6] = 0x00;
    maliciousData[7] = 0x00;
    maliciousData[8] = 0x00;

    if (!s_nfc.mifareclassic_AuthenticateBlock(uid, uidLength, block, 0, key)) {
      authFail++;
    } else if (s_nfc.mifareclassic_WriteDataBlock(block, maliciousData)) {
      any = true;
      trailersOk++;
    }
    delay(35);
  }

  rfidRestoreBus();

  char msg[320];
  const char* fw = s_pn532VerStr[0] ? s_pn532VerStr : "PN532";
  snprintf(msg, sizeof(msg),
           "Tag UID: %s\n"
           "Reader IC: %s\n\n"
           "Sector trailers touched: %d / 16\n"
           "Key A auth failures:    %d\n\n"
           "%s\n\n"
           "Patterns alternate FF / 00 / random on trailers.\n"
           "Access bits may brick the tag.",
           uidStr, fw, trailersOk, authFail,
           any ? "At least one trailer write succeeded." : "No trailer writes succeeded.");

  rfidResultAndDismiss("Tag Disrupt", any ? "Finished" : "No writes", msg);
}

// ───────────────────────── Page-2 NFC tools (DEMRCAN2) ─────────────────────────

// Dictionary attack: try common keys (key A) against every sector trailer of a
// MIFARE Classic tag and report which sectors open.
void sessionKeyCheck() {
  static const char kIntro[] =
      "Tries a dictionary of common keys (key A) against each MIFARE Classic sector.\n\n"
      "Reports which sectors open with a known key.\n\n"
      "Hold a Classic tag on the coil.";

  rfidAttachBus();
  uint8_t uid[7] = {0};
  uint8_t uidLength = 0;
  if (!rfidListenIso14443a("Key Check", "Cancel", uid, &uidLength,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Classic dictionary attack", kIntro)) {
    rfidRestoreBus();
    return;
  }

  char uidStr[24] = "";
  uidToHex(uidStr, sizeof(uidStr), uid, uidLength);
  rfidSetDynamicPill("SCAN", UI_OK);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Dictionary attack", uidStr);
  rfidPrint(String("[+] Tag ") + uidStr, UI_OK, false);

  if (detectCardType(uid, uidLength) != MIFARE_CLASSIC) {
    rfidRestoreBus();
    rfidPresentResult("Key Check", "Skipped", "Dictionary check targets MIFARE Classic only.");
    return;
  }

  static const uint8_t DICT[][6] = {
      {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5},
      {0xD3, 0xF7, 0xD3, 0xF7, 0xD3, 0xF7}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
      {0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5}, {0x4D, 0x3A, 0x99, 0xC3, 0x51, 0xDD},
      {0x1A, 0x98, 0x2C, 0x7E, 0x45, 0x9A}, {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF},
      {0x71, 0x4C, 0x5C, 0x88, 0x6E, 0x97}, {0x58, 0x7E, 0xE5, 0xF9, 0x35, 0x0F},
      {0xA0, 0x47, 0x8C, 0xC3, 0x90, 0x91}, {0x53, 0x3C, 0xB6, 0xC7, 0x23, 0xF6},
      {0x8F, 0xD0, 0xA4, 0xF2, 0x56, 0xE9}};
  const int NKEYS = sizeof(DICT) / sizeof(DICT[0]);
  const int SECTORS = 16;   // MIFARE Classic 1K
  int found = 0;

  // extra keys from SD /nfc_keys.txt (one 12-hex-char key per line)
  static uint8_t sdk[48][6]; int nsd = 0;
  { restoreSdAfterSharedSpi();
    File kf = SD.open("/nfc_keys.txt", FILE_READ);
    if (kf) {
      while (kf.available() && nsd < 48) {
        String ln = kf.readStringUntil('\n'); ln.trim();
        if (ln.length() >= 12) {
          for (int i = 0; i < 6; i++) sdk[nsd][i] = (uint8_t)strtol(ln.substring(i*2, i*2+2).c_str(), nullptr, 16);
          nsd++;
        }
      }
      kf.close();
    }
    rfidAttachBus();   // hand the bus back to the PN532
  }
  if (nsd) { char l[28]; snprintf(l, sizeof(l), "[*] +%d keys from SD", nsd); rfidPrint(l, UI_TEXT, false); }

  // nested: a key that opened one sector is tried first on the rest
  uint8_t fk[16][6]; int nfk = 0;

  for (int s = 0; s < SECTORS; s++) {
    if (rfidPumpSessionUi() || feature_exit_requested) break;
    uint8_t trailer = (uint8_t)(s * 4 + 3);
    bool got = false; uint8_t winKey[6];
    for (int src = 0; src < 3 && !got; src++) {          // found -> dict -> SD
      int cnt = (src == 0) ? nfk : (src == 1) ? NKEYS : nsd;
      for (int k = 0; k < cnt && !got; k++) {
        uint8_t u2[7] = {0}; uint8_t l2 = 0;
        if (!s_nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, u2, &l2, 60)) continue;
        uint8_t key[6];
        if (src == 0) memcpy(key, fk[k], 6);
        else if (src == 1) memcpy(key, DICT[k], 6);
        else memcpy(key, sdk[k], 6);
        if (s_nfc.mifareclassic_AuthenticateBlock(u2, l2, trailer, 0, key)) { memcpy(winKey, key, 6); got = true; }
      }
    }
    if (got) {
      char l[48];
      snprintf(l, sizeof(l), "S%02d  %02X%02X%02X%02X%02X%02X", s,
               winKey[0], winKey[1], winKey[2], winKey[3], winKey[4], winKey[5]);
      rfidPrint(l, UI_OK, false);
      found++;
      bool dup = false; for (int i = 0; i < nfk; i++) if (memcmp(fk[i], winKey, 6) == 0) dup = true;
      if (!dup && nfk < 16) { memcpy(fk[nfk], winKey, 6); nfk++; }
    } else {
      char l[20]; snprintf(l, sizeof(l), "S%02d  --", s); rfidPrint(l, UI_DIM_TEXT, false);
    }
  }

  rfidRestoreBus();
  char body[112];
  snprintf(body, sizeof(body), "UID %s\n%d/%d sectors opened with the dictionary.",
           uidStr, found, SECTORS);
  rfidResultAndDismiss("Key Check", "Done", body);
}

// Read NDEF from an NTAG / Ultralight tag and decode the first Text or URI record.
void sessionNdefRead() {
  static const char kIntro[] =
      "Reads NDEF data from NTAG / Ultralight tags and decodes the first Text or URI record.\n\n"
      "Hold an NTAG / Ultralight tag on the coil.";

  rfidAttachBus();
  uint8_t uid[7] = {0};
  uint8_t uidLength = 0;
  if (!rfidListenIso14443a("NDEF Read", "Cancel", uid, &uidLength,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "NTAG / Ultralight NDEF", kIntro)) {
    rfidRestoreBus();
    return;
  }

  char uidStr[24] = "";
  uidToHex(uidStr, sizeof(uidStr), uid, uidLength);
  rfidSetDynamicPill("READ", UI_OK);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Reading NDEF", uidStr);
  rfidPrint(String("[+] Tag ") + uidStr, UI_OK, false);

  CardType ct = detectCardType(uid, uidLength);
  if (ct != NTAG && ct != MIFARE_ULTRALIGHT) {
    rfidRestoreBus();
    rfidPresentResult("NDEF Read", "Skipped", "Needs an NTAG / Ultralight tag.");
    return;
  }

  uint8_t data[180];
  int nbytes = 0;
  for (int page = 4; page < 4 + 44; page++) {
    uint8_t pg[4];
    if (!s_nfc.mifareultralight_ReadPage(page, pg)) break;
    if (nbytes + 4 > (int)sizeof(data)) break;
    memcpy(data + nbytes, pg, 4);
    nbytes += 4;
  }

  // locate the NDEF-message TLV (0x03)
  int i = 0, ndefOff = -1, ndefLen = -1;
  while (i < nbytes) {
    uint8_t t = data[i];
    if (t == 0x00) { i++; continue; }      // NULL TLV
    if (t == 0xFE) break;                   // terminator
    if (i + 1 >= nbytes) break;
    int len = data[i + 1], hdr = 2;
    if (len == 0xFF) {                       // 3-byte length
      if (i + 3 >= nbytes) break;
      len = (data[i + 2] << 8) | data[i + 3];
      hdr = 4;
    }
    if (t == 0x03) { ndefLen = len; ndefOff = i + hdr; break; }
    i += hdr + len;
  }

  if (ndefOff < 0 || ndefLen <= 0 || ndefOff >= nbytes) {
    rfidRestoreBus();
    rfidResultAndDismiss("NDEF Read", "Empty", "No NDEF message found on tag.");
    return;
  }

  // first record header
  int p = ndefOff;
  uint8_t flags = data[p];
  bool sr = flags & 0x10;                    // short record
  uint8_t tnf = flags & 0x07;
  int typeLen = (p + 1 < nbytes) ? data[p + 1] : 0;
  int payLen, q;
  if (sr) { payLen = (p + 2 < nbytes) ? data[p + 2] : 0; q = p + 3; }
  else {
    payLen = (p + 5 < nbytes) ? ((data[p + 2] << 24) | (data[p + 3] << 16) |
                                 (data[p + 4] << 8) | data[p + 5]) : 0;
    q = p + 6;
  }
  uint8_t typeByte = (typeLen > 0 && q < nbytes) ? data[q] : 0;
  q += typeLen;

  String out;
  if (typeByte == 'T' && q < nbytes) {       // Text record
    int status = data[q];
    int langLen = status & 0x3F;
    int txtStart = q + 1 + langLen;
    int txtLen = payLen - 1 - langLen;
    for (int j = 0; j < txtLen && (txtStart + j) < nbytes && j < 90; j++)
      out += (char)data[txtStart + j];
    rfidPrint(String("TXT: ") + out, UI_OK, false);
  } else if (typeByte == 'U' && q < nbytes) { // URI record
    static const char *PFX[] = {"", "http://www.", "https://www.", "http://",
                                "https://", "tel:", "mailto:"};
    int code = data[q];
    out = (code >= 0 && code < 7) ? String(PFX[code]) : String("");
    for (int j = 1; j < payLen && (q + j) < nbytes && j < 100; j++)
      out += (char)data[q + j];
    rfidPrint(String("URI: ") + out, UI_OK, false);
  } else {
    char l[40];
    snprintf(l, sizeof(l), "TNF %u type 0x%02X (binary)", tnf, typeByte);
    out = "non-text record";
    rfidPrint(l, UI_DIM_TEXT, false);
  }

  rfidRestoreBus();
  char body[180];
  snprintf(body, sizeof(body), "UID %s\nNDEF %d bytes\n%.100s", uidStr, ndefLen, out.c_str());
  rfidResultAndDismiss("NDEF Read", "Done", body);
}

// Read-only identification: tech, UID, and a rough MIFARE Classic capacity probe.
void sessionTagInfo() {
  static const char kIntro[] =
      "Identifies tag technology, UID and rough capacity (read-only).\n\n"
      "Hold any ISO14443A tag on the coil.";

  rfidAttachBus();
  uint8_t uid[7] = {0};
  uint8_t uidLength = 0;
  if (!rfidListenIso14443a("Tag Info", "Cancel", uid, &uidLength,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Identify tag", kIntro)) {
    rfidRestoreBus();
    return;
  }

  char uidStr[24] = "";
  uidToHex(uidStr, sizeof(uidStr), uid, uidLength);
  rfidSetDynamicPill("ID", UI_OK);
  rfidSetBandAux(nullptr);
  rfidDynamicBand(0, "Tag detected", uidStr);
  rfidPrint(String("[+] UID ") + uidStr, UI_OK, false);

  CardType ct = detectCardType(uid, uidLength);
  const char *tn = "Unknown / ISO14443A";
  switch (ct) {
    case MIFARE_CLASSIC:    tn = "MIFARE Classic"; break;
    case MIFARE_ULTRALIGHT: tn = "MIFARE Ultralight"; break;
    case NTAG:              tn = "NTAG2xx"; break;
    case MIFARE_DESFIRE:    tn = "MIFARE DESFire"; break;
    default: break;
  }
  rfidPrint(String("[*] Type : ") + tn, UI_TEXT, false);
  rfidPrint(String("[*] UID  : ") + (int)uidLength + " bytes", UI_TEXT, false);

  String cap = "";
  if (ct == MIFARE_CLASSIC) {
    uint8_t key[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    uint8_t u2[7] = {0};
    uint8_t l2 = 0;
    bool is4k = false;
    if (s_nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, u2, &l2, 60))
      is4k = s_nfc.mifareclassic_AuthenticateBlock(u2, l2, 64, 0, key);  // sector 16 => 4K
    cap = is4k ? "~4K (>=16 sectors)" : "~1K (16 sectors)";
    rfidPrint(String("[*] Size : ") + cap, UI_TEXT, false);
  }

  rfidRestoreBus();
  char body[160];
  snprintf(body, sizeof(body), "UID %s\nType: %s%s%s", uidStr, tn,
           cap.length() ? "\nCapacity: " : "", cap.c_str());
  rfidResultAndDismiss("Tag Info", "Done", body);
}

// ─────────────────── NFC Emulate (NDEF Type-4 tag) ───────────────────
// PN532 target mode can't emulate MIFARE Classic crypto1, but it emulates an
// ISO14443-4 (Type-4) tag reliably. This serves an NDEF record (a URL by
// default) that any phone/reader can read — the real, working form of PN532
// "card emulation". Edit kEmuUrl below to change the payload.

static const char kEmuUrl[] = "demrcan.netlify.app";   // served with https:// prefix

// Build the NDEF file (NLEN + URI record) and the Capability Container.
static uint8_t s_emuNdef[64];
static int     s_emuNdefLen = 0;
static uint8_t s_emuCC[15] = {
    0x00, 0x0F,             // CCLEN
    0x20,                   // mapping version 2.0
    0x00, 0xFF,             // MLe (max R-APDU data)
    0x00, 0xFF,             // MLc (max C-APDU data)
    0x04, 0x06,             // NDEF-File Control TLV: T=04, L=06
    0xE1, 0x04,             // NDEF file ID
    0x00, 0xFF,             // max NDEF size
    0x00,                   // read access (granted)
    0xFF                    // write access (denied => read-only tag)
};

// What the emulated tag currently serves (for the status band).
static char s_emuLabel[40] = "";

// URI prefix table (NFC Forum) — lets a stored URL keep its scheme byte so the
// served record is compact and reader-friendly instead of raw "https://..." text.
static uint8_t rfidUriPrefix(const String& url, int* skip) {
    struct { uint8_t code; const char* p; } T[] = {
        {0x01, "http://www."}, {0x02, "https://www."}, {0x03, "http://"},
        {0x04, "https://"},    {0x05, "tel:"},         {0x06, "mailto:"} };
    for (auto& e : T) { int l = strlen(e.p); if (url.startsWith(e.p)) { *skip = l; return e.code; } }
    *skip = 0; return 0x00;
}

// Build the NDEF file served in emulation. Reads /emu.txt from SD if present so the
// payload can be changed on-device without recompiling:
//   line 1: "url" or "text"
//   line 2: the payload (a URL, or UTF-8 text)
// Falls back to kEmuUrl as an https URI record.
static void rfidBuildEmuNdef() {
    String kind = "url";
    String payload = kEmuUrl;
    restoreSdAfterSharedSpi();
    if (SD.exists("/emu.txt")) {
        File f = SD.open("/emu.txt", FILE_READ);
        if (f) {
            String k = f.readStringUntil('\n'); k.trim(); k.toLowerCase();
            String p = f.readStringUntil('\n'); p.trim();
            f.close();
            if (p.length() > 0) { kind = (k == "text") ? "text" : "url"; payload = p; }
        }
    }

    uint8_t msg[60];
    int n = 0;
    if (kind == "text") {
        // NDEF Text record: status byte (UTF-8, lang "en") + "en" + text.
        int tlen = payload.length();
        if (tlen > 48) tlen = 48;
        int plLen = 1 + 2 + tlen;                 // status + "en" + text
        msg[n++] = 0xD1; msg[n++] = 0x01; msg[n++] = (uint8_t)plLen; msg[n++] = 0x54; // 'T'
        msg[n++] = 0x02;                          // status: UTF-8, lang length 2
        msg[n++] = 'e'; msg[n++] = 'n';
        for (int i = 0; i < tlen && n < (int)sizeof(msg); i++) msg[n++] = (uint8_t)payload[i];
        snprintf(s_emuLabel, sizeof(s_emuLabel), "TXT: %.30s", payload.c_str());
    } else {
        int skip = 0; uint8_t pfx = rfidUriPrefix(payload, &skip);
        String body = payload.substring(skip);
        int blen = body.length(); if (blen > 46) blen = 46;
        msg[n++] = 0xD1; msg[n++] = 0x01; msg[n++] = (uint8_t)(blen + 1); msg[n++] = 0x55; // 'U'
        msg[n++] = pfx;
        for (int i = 0; i < blen && n < (int)sizeof(msg); i++) msg[n++] = (uint8_t)body[i];
        snprintf(s_emuLabel, sizeof(s_emuLabel), "URL: %.30s", payload.c_str());
    }

    s_emuNdefLen = 0;
    s_emuNdef[s_emuNdefLen++] = 0x00;           // NLEN hi
    s_emuNdef[s_emuNdefLen++] = (uint8_t)n;      // NLEN lo
    for (int i = 0; i < n && s_emuNdefLen < (int)sizeof(s_emuNdef); i++)
        s_emuNdef[s_emuNdefLen++] = msg[i];
}

// Respond to one Type-4 C-APDU. sel: 0=none,1=CC,2=NDEF. Returns response length.
static int rfidEmuHandleApdu(const uint8_t* c, int clen, uint8_t* r, int* sel) {
    static const uint8_t AID[] = {0xD2, 0x76, 0x00, 0x00, 0x85, 0x01, 0x01};
    int n = 0;
    if (clen >= 2 && c[0] == 0x00 && c[1] == 0xA4) {           // SELECT
        if (c[2] == 0x04 && clen >= 5 && c[4] == 0x07 && clen >= 12 &&
            memcmp(c + 5, AID, 7) == 0) {
            *sel = 0;                                           // NDEF app selected
            r[n++] = 0x90; r[n++] = 0x00; return n;
        }
        if (c[2] == 0x00 && c[3] == 0x0C && clen >= 7 && c[4] == 0x02) {
            uint16_t fid = (c[5] << 8) | c[6];
            if (fid == 0xE103) { *sel = 1; r[n++] = 0x90; r[n++] = 0x00; return n; }
            if (fid == 0xE104) { *sel = 2; r[n++] = 0x90; r[n++] = 0x00; return n; }
        }
        r[n++] = 0x6A; r[n++] = 0x82; return n;                 // file not found
    }
    if (clen >= 5 && c[0] == 0x00 && c[1] == 0xB0) {           // READ BINARY
        int off = (c[2] << 8) | c[3];
        int le = c[4];
        const uint8_t* src = nullptr; int srcLen = 0;
        if (*sel == 1) { src = s_emuCC;   srcLen = sizeof(s_emuCC); }
        else if (*sel == 2) { src = s_emuNdef; srcLen = s_emuNdefLen; }
        if (!src) { r[n++] = 0x6A; r[n++] = 0x82; return n; }
        for (int i = 0; i < le && (off + i) < srcLen && n < 60; i++) r[n++] = src[off + i];
        r[n++] = 0x90; r[n++] = 0x00; return n;
    }
    r[n++] = 0x6A; r[n++] = 0x00; return n;                     // unsupported
}

void sessionEmulate() {
    static const char kIntro[] =
        "Emulates an NDEF (Type-4) tag the PN532 can reliably present.\n"
        "Serves a URL or Text record; edit /emu.txt on SD to change it.\n\n"
        "MIFARE Classic crypto can't be emulated by PN532 hardware.\n\n"
        "Stop ends the session.";

    rfidBuildEmuNdef();
    rfidAttachBus();
    rfidShellProgress("NFC Emulate", "Preparing NDEF tag...", "Stop", kIntro);

    uint8_t rx[64];
    uint8_t rxLen = sizeof(rx);
    if (!rfidTargetWaitReader("Waiting for reader", RFID_TARGET_WAIT_TIMEOUT_MS, rx, &rxLen, true)) {
        rfidRestoreBus();
        return;
    }

    rfidSetDynamicPill("EMU", UI_OK);
    rfidSetBandAux(nullptr);
    rfidDynamicBand(0, "NDEF tag active", s_emuLabel);
    rfidPrint("[+] Reader detected", UI_OK, false);

    int sel = 0;
    bool haveCmd = true;
    unsigned long lastUi = 0;

    for (;;) {
        if (rfidPumpSessionUi() || rfidPollCancel()) break;

        if (haveCmd && rxLen > 0) {
            uint8_t resp[64];
            int rlen = rfidEmuHandleApdu(rx, rxLen, resp, &sel);
            if (rlen > 0) {
                if (sel == 2 && rx[1] == 0xB0) rfidPrint("[>] NDEF read", UI_OK, false);
                else if (rx[1] == 0xA4)        rfidPrint("[>] SELECT", UI_DIM_TEXT, false);
                if (!rfidTargetSendResponse(resp, (uint8_t)rlen)) {
                    rfidDynamicBand(0, "NDEF tag", "Waiting for reader...");
                    haveCmd = rfidTargetWaitReader("Waiting for reader", 0, rx, &rxLen, false);
                    if (!haveCmd) break;
                    rfidPrint("[+] Reader reconnected", UI_OK, false);
                    continue;
                }
            }
            haveCmd = false;
        }

        rxLen = sizeof(rx);
        if (s_nfc.getDataTarget(rx, &rxLen)) {
            haveCmd = true;
        } else {
            const unsigned long now = millis();
            if (now - lastUi >= 300) { rfidDynamicBand(0, "NDEF tag active", s_emuLabel); lastUi = now; }
            haveCmd = rfidTargetWaitReader("Waiting for reader", 0, rx, &rxLen, false);
            if (!haveCmd) break;
            rfidPrint("[+] Reader reconnected", UI_OK, false);
        }
        delay(5);
    }

    s_nfc.SAMConfig();
    s_nfc.setPassiveActivationRetries(0xFF);
    rfidRestoreBus();
    if (rfidSessionExitRequested()) return;
    rfidResultAndDismiss("NFC Emulate", "Stopped", "NDEF tag emulation ended.");
}

// ─────────────────── UID Write (copy UID to a magic/gen1a card) ───────────────────
// Reads a 4-byte UID from a SOURCE card, then writes it to block 0 of a MAGIC
// (gen1a) MIFARE Classic card — the Classic UID copy that emulation can't do.
void sessionUidWrite() {
  static const char kIntro[] =
      "Copies a 4-byte UID onto a magic (gen1a) MIFARE Classic card.\n\n"
      "Step 1: present the SOURCE card.\n"
      "Step 2: present the MAGIC card.";

  rfidAttachBus();
  uint8_t suid[7] = {0}; uint8_t slen = 0;
  if (!rfidListenIso14443a("UID Write 1/2", "Cancel", suid, &slen,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Present SOURCE card", kIntro)) { rfidRestoreBus(); return; }
  if (slen != 4) {
    rfidRestoreBus();
    rfidPresentResult("UID Write", "Unsupported", "Source must have a 4-byte UID.");
    return;
  }
  char s1[24]; uidToHex(s1, sizeof(s1), suid, slen);
  rfidSetDynamicPill("SRC", UI_OK);
  rfidDynamicBand(0, "Source captured", s1);
  rfidPrint(String("[+] src UID ") + s1, UI_OK, false);

  uint8_t muid[7] = {0}; uint8_t mlen = 0;
  if (!rfidListenIso14443a("UID Write 2/2", "Cancel", muid, &mlen,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Present MAGIC card", "Now present the blank/magic card.")) {
    rfidRestoreBus(); return;
  }
  rfidPrint("[*] writing block 0...", UI_TEXT, false);

  uint8_t keyA[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t keyZ[6] = {0, 0, 0, 0, 0, 0};
  uint8_t blk0[16];
  bool rd = false;
  if (s_nfc.mifareclassic_AuthenticateBlock(muid, mlen, 0, 0, keyA))
    rd = s_nfc.mifareclassic_ReadDataBlock(0, blk0);
  if (!rd && s_nfc.mifareclassic_AuthenticateBlock(muid, mlen, 0, 0, keyZ))
    rd = s_nfc.mifareclassic_ReadDataBlock(0, blk0);
  if (!rd) { memset(blk0, 0, 16); blk0[5] = 0x08; blk0[6] = 0x04; blk0[7] = 0x00; }

  blk0[0] = suid[0]; blk0[1] = suid[1]; blk0[2] = suid[2]; blk0[3] = suid[3];
  blk0[4] = suid[0] ^ suid[1] ^ suid[2] ^ suid[3];   // BCC

  bool wr = false;
  if (s_nfc.mifareclassic_AuthenticateBlock(muid, mlen, 0, 0, keyA))
    wr = s_nfc.mifareclassic_WriteDataBlock(0, blk0);
  if (!wr && s_nfc.mifareclassic_AuthenticateBlock(muid, mlen, 0, 0, keyZ))
    wr = s_nfc.mifareclassic_WriteDataBlock(0, blk0);

  rfidRestoreBus();
  if (wr) {
    char body[120];
    snprintf(body, sizeof(body), "Wrote UID %s to magic card.\nBCC %02X.", s1, blk0[4]);
    rfidResultAndDismiss("UID Write", "Done", body);
  } else {
    rfidResultAndDismiss("UID Write", "Failed",
                         "Block 0 write rejected.\nNeeds a gen1a / magic card.");
  }
}

// ─────────────────── Dump Restore (write a saved /dumps/*.bin back) ───────────────────
// Closes the capture→restore loop: lists saved MIFARE Classic dumps on the SD card,
// lets the user pick one with UP/DOWN/SELECT (touch or physical), then writes every
// data block back onto a magic (gen1a) card, including block 0 (UID). Sector trailers
// are skipped so the card keys are never corrupted.
void sessionDumpRestore() {
  // 1) scan /dumps for .bin files
  restoreSdAfterSharedSpi();
  static const int MAXF = 40;
  static String files[MAXF];
  int nFiles = 0;
  if (SD.exists("/dumps")) {
    File d = SD.open("/dumps");
    if (d) {
      for (;;) {
        File f = d.openNextFile();
        if (!f) break;
        if (!f.isDirectory()) {
          String nm = f.name();
          int sl = nm.lastIndexOf('/'); if (sl >= 0) nm = nm.substring(sl + 1);
          String ext = nm.substring(nm.lastIndexOf('.') + 1); ext.toLowerCase();
          if (ext == "bin" && nFiles < MAXF) files[nFiles++] = nm;
        }
        f.close();
      }
      d.close();
    }
  }
  if (nFiles == 0) {
    rfidPresentResult("Dump Restore", "Empty",
                      "No /dumps/*.bin found.\nRun Dump on a tag first.");
    return;
  }

  // 2) file picker
  int sel = 0, viewTop = 0;
  const int rowH = 20, top = 70;
  int rows = (TFT_HEIGHT - 40 - top) / rowH; if (rows < 1) rows = 1;
  bool redraw = true;
  for (;;) {
    if (redraw) {
      tft.fillScreen(TFT_BLACK);
      tft.setTextFont(1); tft.setTextSize(2);
      tft.setTextColor(UI_OK, TFT_BLACK);
      tft.setCursor(6, 10); tft.print("Dump Restore");
      tft.setTextSize(1);
      tft.setTextColor(UI_DIM_TEXT, TFT_BLACK);
      tft.setCursor(6, 44); tft.print("/dumps  - pick a saved card");
      if (sel < viewTop) viewTop = sel;
      if (sel >= viewTop + rows) viewTop = sel - rows + 1;
      for (int r = 0; r < rows; r++) {
        int i = viewTop + r, y = top + r * rowH;
        tft.fillRect(0, y, TFT_WIDTH, rowH, TFT_BLACK);
        if (i >= nFiles) continue;
        bool s = (i == sel);
        char nm[30]; strncpy(nm, files[i].c_str(), 29); nm[29] = 0;
        tft.setCursor(6, y + 4);
        tft.setTextColor(s ? UI_OK : UI_TEXT, TFT_BLACK);
        tft.print(s ? "> " : "  "); tft.print(nm);
      }
      tft.setTextColor(UI_DIM_TEXT, TFT_BLACK);
      tft.setCursor(6, TFT_HEIGHT - 26);
      tft.print("UP/DOWN  SELECT=write  LEFT=exit");
      redraw = false;
    }
    if (isTouchNavButtonPressedEdge(BTN_UP))   { sel = (sel - 1 + nFiles) % nFiles; redraw = true; }
    if (isTouchNavButtonPressedEdge(BTN_DOWN)) { sel = (sel + 1) % nFiles;          redraw = true; }
    if (isTouchNavButtonPressedEdge(BTN_LEFT)) { return; }
    if (isTouchNavButtonPressedEdge(BTN_SELECT)) break;
    delay(15);
  }

  // 3) load the chosen dump into RAM
  static uint8_t dumpBuf[1024];
  memset(dumpBuf, 0, sizeof(dumpBuf));
  int dumpLen = 0;
  restoreSdAfterSharedSpi();
  {
    String path = String("/dumps/") + files[sel];
    File f = SD.open(path.c_str(), FILE_READ);
    if (!f) { rfidPresentResult("Dump Restore", "Read error", "Could not open the .bin file."); return; }
    dumpLen = (int)f.read(dumpBuf, sizeof(dumpBuf));
    f.close();
  }
  if (dumpLen < 16 || (dumpLen % 16) != 0 || dumpLen > 1024) {
    rfidPresentResult("Dump Restore", "Unsupported",
                      "Only 16-byte-block MIFARE\nClassic dumps can be restored.");
    return;
  }
  int blocks = dumpLen / 16;   // e.g. 64 for a 1K card

  // 4) present the magic card and write blocks back
  rfidAttachBus();
  uint8_t muid[7] = {0}; uint8_t mlen = 0;
  String intro = String("Loaded ") + files[sel] + "\n" + String(blocks) +
                 " blocks.\n\nPresent the MAGIC card to write.";
  if (!rfidListenIso14443a("Dump Restore", "Cancel", muid, &mlen,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Present MAGIC card", intro.c_str())) {
    rfidRestoreBus(); return;
  }

  rfidTransitionToProgress("Dump Restore", "Writing blocks", "Cancel",
                           "Writing data blocks to the magic card.\nTrailers are skipped.");
  uint8_t keyA[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t keyZ[6] = {0, 0, 0, 0, 0, 0};
  int written = 0, failed = 0;

  for (int b = 0; b < blocks; b++) {
    if (rfidPollCancel()) {
      rfidRestoreBus();
      if (!rfidSessionExitRequested()) rfidResultAndDismiss("Dump Restore", "Stopped", "Restore aborted.");
      return;
    }
    if ((b % 4) == 3) continue;        // never overwrite sector trailers (keeps keys/ACs safe)

    char l2[48]; snprintf(l2, sizeof(l2), "Block %d / %d", b, blocks - 1);
    rfidDynamicBand(RF_DYN_TOP_PROG, "Restoring dump", l2);

    uint8_t blk[16]; memcpy(blk, dumpBuf + b * 16, 16);
    if (b == 0) {                      // fix BCC on the UID block so the card validates
      blk[4] = blk[0] ^ blk[1] ^ blk[2] ^ blk[3];
    }
    bool wr = false;
    if (s_nfc.mifareclassic_AuthenticateBlock(muid, mlen, b, 0, keyA))
      wr = s_nfc.mifareclassic_WriteDataBlock(b, blk);
    if (!wr && s_nfc.mifareclassic_AuthenticateBlock(muid, mlen, b, 0, keyZ))
      wr = s_nfc.mifareclassic_WriteDataBlock(b, blk);
    if (wr) written++; else failed++;
    delay(15);
  }

  rfidRestoreBus();
  sdLogLine("restore", files[sel] + " blocks=" + (int)written + " fail=" + (int)failed);
  char body[140];
  snprintf(body, sizeof(body), "Wrote %d blocks (%d failed).\nSource: %s",
           written, failed, files[sel].c_str());
  rfidResultAndDismiss("Dump Restore", written > 0 ? "Done" : "Failed", body);
}

// ─────────────────── NDEF Write (write a URL/Text to a blank NTAG) ───────────────────
// Builds an NDEF message (URL or Text) and writes it to an NTAG21x / Ultralight tag as
// a TLV block starting at page 4 (4 bytes per page). Payload comes from /emu.txt on SD
// (same file the emulator uses) or a default URL. This is the permanent counterpart to
// NFC Emulate — a real programmed tag a phone can read forever.
void sessionNdefWrite() {
  // 1) read payload from SD *before* grabbing the NFC bus
  String kind = "url", payload = kEmuUrl;
  restoreSdAfterSharedSpi();
  if (SD.exists("/emu.txt")) {
    File f = SD.open("/emu.txt", FILE_READ);
    if (f) {
      String k = f.readStringUntil('\n'); k.trim(); k.toLowerCase();
      String p = f.readStringUntil('\n'); p.trim();
      f.close();
      if (p.length() > 0) { kind = (k == "text") ? "text" : "url"; payload = p; }
    }
  }

  // 2) build the NDEF record
  uint8_t rec[80]; int rn = 0;
  if (kind == "text") {
    int tlen = payload.length(); if (tlen > 60) tlen = 60;
    rec[rn++] = 0xD1; rec[rn++] = 0x01; rec[rn++] = (uint8_t)(1 + 2 + tlen); rec[rn++] = 0x54;
    rec[rn++] = 0x02; rec[rn++] = 'e'; rec[rn++] = 'n';
    for (int i = 0; i < tlen; i++) rec[rn++] = (uint8_t)payload[i];
  } else {
    int skip = 0; uint8_t pfx = rfidUriPrefix(payload, &skip);
    String body = payload.substring(skip);
    int blen = body.length(); if (blen > 60) blen = 60;
    rec[rn++] = 0xD1; rec[rn++] = 0x01; rec[rn++] = (uint8_t)(blen + 1); rec[rn++] = 0x55;
    rec[rn++] = pfx;
    for (int i = 0; i < blen; i++) rec[rn++] = (uint8_t)body[i];
  }
  // TLV wrap: 0x03 <len> <record...> 0xFE  (terminator), padded to a 4-byte page
  uint8_t tlv[96]; int tn = 0;
  tlv[tn++] = 0x03; tlv[tn++] = (uint8_t)rn;
  for (int i = 0; i < rn; i++) tlv[tn++] = rec[i];
  tlv[tn++] = 0xFE;
  while (tn % 4) tlv[tn++] = 0x00;

  // 3) present the tag and write it
  rfidAttachBus();
  uint8_t uid[7] = {0}; uint8_t ulen = 0;
  if (!rfidListenIso14443a("NDEF Write", "Cancel", uid, &ulen,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Present NTAG / Ultralight",
                           "Writes an NDEF (URL/Text) to a\nblank NTAG21x. Edit /emu.txt\nto change the content.")) {
    rfidRestoreBus(); return;
  }
  CardType ct = detectCardType(uid, ulen);
  if (ct != NTAG && ct != MIFARE_ULTRALIGHT) {
    rfidRestoreBus();
    rfidResultAndDismiss("NDEF Write", "Unsupported",
                         "Needs an NTAG21x / Ultralight tag.\nClassic uses UID Write / Clone.");
    return;
  }

  rfidTransitionToProgress("NDEF Write", "Writing pages", "Cancel",
                           "Writing the NDEF record to tag pages.");
  int pages = tn / 4, ok = 0;
  for (int p = 0; p < pages; p++) {
    uint8_t pg[4] = { tlv[p*4], tlv[p*4+1], tlv[p*4+2], tlv[p*4+3] };
    if (s_nfc.ntag2xx_WritePage(4 + p, pg)) ok++;
    char l2[40]; snprintf(l2, sizeof(l2), "page %d / %d", 4 + p, 4 + pages - 1);
    rfidDynamicBand(RF_DYN_TOP_PROG, "Writing NDEF", l2);
    delay(12);
  }

  rfidRestoreBus();
  char body[140];
  snprintf(body, sizeof(body), "Wrote %d/%d pages.\n%s", ok, pages,
           (kind == "text") ? "Text record." : "URL record.");
  rfidResultAndDismiss("NDEF Write", ok == pages ? "Done" : (ok ? "Partial" : "Failed"), body);
}

// ─────────────────── EMV Reader (read a bank card's public data) ───────────────────
// Read-only: activates a contactless EMV card, selects the PPSE then the first payment
// application, runs GPO and reads records, scanning the TLV for the PAN (tag 5A) and
// expiry (5F24) that are already printed on the card face. Nothing is written or saved.
static int emvApdu(const uint8_t* cmd, uint8_t clen, uint8_t* resp, uint8_t* rlen) {
  *rlen = 40;
  if (!s_nfc.inDataExchange((uint8_t*)cmd, clen, resp, rlen)) return 0;
  return *rlen;   // includes SW1 SW2 at the end
}
// scan a buffer for an EMV tag; copies value into out, returns its length (0 if absent)
static int emvFindTag(const uint8_t* buf, int n, uint16_t tag, uint8_t* out, int outMax) {
  for (int i = 0; i + 1 < n; i++) {
    bool one = (tag <= 0xFF);
    if (one && buf[i] == (uint8_t)tag) {
      int len = buf[i+1]; if (len <= 0 || i + 2 + len > n || len > outMax) continue;
      memcpy(out, buf + i + 2, len); return len;
    }
    if (!one && buf[i] == (uint8_t)(tag >> 8) && buf[i+1] == (uint8_t)(tag & 0xFF)) {
      if (i + 2 >= n) continue; int len = buf[i+2]; if (len <= 0 || i + 3 + len > n || len > outMax) continue;
      memcpy(out, buf + i + 3, len); return len;
    }
  }
  return 0;
}
void sessionEmvRead() {
  rfidAttachBus();
  uint8_t uid[7] = {0}; uint8_t ulen = 0;
  if (!rfidListenIso14443a("EMV Reader", "Cancel", uid, &ulen,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Present bank card",
                           "Read-only. Shows the card number and\nexpiry already printed on the card.\nNothing is written or saved.")) {
    rfidRestoreBus(); return;
  }
  rfidTransitionToProgress("EMV Reader", "Reading card", "Cancel", "Selecting payment application...");

  uint8_t resp[64]; uint8_t rl = 0;
  // SELECT PPSE "2PAY.SYS.DDF01"
  static const uint8_t SEL_PPSE[] = {0x00,0xA4,0x04,0x00,0x0E,'2','P','A','Y','.','S','Y','S','.','D','D','F','0','1',0x00};
  uint8_t aid[16]; int aidLen = 0;
  if (emvApdu(SEL_PPSE, sizeof(SEL_PPSE), resp, &rl) >= 2)
    aidLen = emvFindTag(resp, rl, 0x4F, aid, sizeof(aid));
  if (aidLen <= 0) {
    rfidRestoreBus();
    rfidResultAndDismiss("EMV Reader", "No app", "Card didn't answer PPSE.\nNot a contactless EMV card?");
    return;
  }
  // SELECT AID
  uint8_t selAid[6 + 16]; int si = 0;
  selAid[si++]=0x00; selAid[si++]=0xA4; selAid[si++]=0x04; selAid[si++]=0x00; selAid[si++]=(uint8_t)aidLen;
  for (int i=0;i<aidLen;i++) selAid[si++]=aid[i];
  selAid[si++]=0x00;
  emvApdu(selAid, si, resp, &rl);

  // GPO with an empty PDOL (83 00)
  static const uint8_t GPO[] = {0x80,0xA8,0x00,0x00,0x02,0x83,0x00,0x00};
  uint8_t pan[12]; int panLen = 0; uint8_t exp[4]; int expLen = 0;
  if (emvApdu(GPO, sizeof(GPO), resp, &rl) >= 2) {
    if (!panLen) panLen = emvFindTag(resp, rl, 0x5A, pan, sizeof(pan));
    if (!expLen) expLen = emvFindTag(resp, rl, 0x5F24, exp, sizeof(exp));
  }
  // READ RECORD sweep (SFI 1..3, record 1..4) looking for PAN/expiry in the AFL data
  for (uint8_t sfi = 1; sfi <= 3 && (!panLen || !expLen); sfi++) {
    for (uint8_t rec = 1; rec <= 4 && (!panLen || !expLen); rec++) {
      if (rfidPollCancel()) { rfidRestoreBus(); return; }
      uint8_t rr[5] = {0x00,0xB2,rec,(uint8_t)((sfi<<3)|0x04),0x00};
      if (emvApdu(rr, sizeof(rr), resp, &rl) >= 2) {
        if (!panLen) panLen = emvFindTag(resp, rl, 0x5A, pan, sizeof(pan));
        if (!expLen) expLen = emvFindTag(resp, rl, 0x5F24, exp, sizeof(exp));
      }
    }
  }

  rfidRestoreBus();
  if (!panLen) {
    rfidResultAndDismiss("EMV Reader", "Partial", "Card answered but PAN was not\nexposed (common on newer cards).");
    return;
  }
  // format PAN (BCD, drop trailing 'F' nibble padding) in groups of 4
  char panStr[32]; int pc = 0;
  for (int i = 0; i < panLen && pc < 28; i++) {
    char hi = "0123456789ABCDEF"[pan[i] >> 4];
    char lo = "0123456789ABCDEF"[pan[i] & 0xF];
    if (hi != 'F') { panStr[pc++] = hi; if (pc % 5 == 4 && pc < 28) panStr[pc++] = ' '; }
    if (lo != 'F') { panStr[pc++] = lo; if (pc % 5 == 4 && pc < 28) panStr[pc++] = ' '; }
  }
  panStr[pc] = 0;
  char body[140];
  if (expLen >= 2)
    snprintf(body, sizeof(body), "PAN: %s\nExpiry: %02X/%02X", panStr, exp[1], exp[0]);
  else
    snprintf(body, sizeof(body), "PAN: %s\nExpiry: n/a", panStr);
  rfidResultAndDismiss("EMV Reader", "Read", body);
}

// ─────────────────── Full Clone (crack keys, read all, write to magic card) ───────────────────
// One-shot MIFARE Classic cloner: present the source card, the dictionary cracks each
// sector's key and reads every block into RAM, then present a magic (gen1a) card and it
// writes the whole dump back (block 0 UID included, sector trailers skipped). For your
// own cards / authorised testing only.
void sessionFullClone() {
  static const uint8_t KD[][6] = {
    {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF}, {0xA0,0xA1,0xA2,0xA3,0xA4,0xA5},
    {0xD3,0xF7,0xD3,0xF7,0xD3,0xF7}, {0x00,0x00,0x00,0x00,0x00,0x00},
    {0xB0,0xB1,0xB2,0xB3,0xB4,0xB5}, {0x4D,0x3A,0x99,0xC3,0x51,0xDD},
    {0x1A,0x98,0x2C,0x7E,0x45,0x9A}, {0xAA,0xBB,0xCC,0xDD,0xEE,0xFF},
  };
  const int NKD = 8;

  rfidAttachBus();
  uint8_t uid[7] = {0}; uint8_t ulen = 0;
  if (!rfidListenIso14443a("Full Clone", "Cancel", uid, &ulen,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS,
                           "Present SOURCE card",
                           "Cracks the keys, reads every sector,\nthen writes it all to a magic card.")) {
    rfidRestoreBus(); return;
  }
  if (detectCardType(uid, ulen) != MIFARE_CLASSIC) {
    rfidRestoreBus();
    rfidResultAndDismiss("Full Clone", "Unsupported", "Only MIFARE Classic 1K can be\nfull-cloned here.");
    return;
  }

  static uint8_t buf[1024]; memset(buf, 0, sizeof(buf));
  static bool have[64];     for (int i = 0; i < 64; i++) have[i] = false;
  const int blocks = 64;    // 1K
  int got = 0;

  rfidTransitionToProgress("Full Clone", "Reading source", "Cancel",
                           "Trying keys and reading every block...");
  for (int b = 0; b < blocks; b++) {
    if (rfidPollCancel()) {
      rfidRestoreBus();
      if (!rfidSessionExitRequested()) rfidResultAndDismiss("Full Clone", "Stopped", "Clone aborted.");
      return;
    }
    char l2[40]; snprintf(l2, sizeof(l2), "read block %d / %d", b, blocks - 1);
    rfidDynamicBand(RF_DYN_TOP_PROG, "Reading source", l2);
    uint8_t data[16];
    for (int k = 0; k < NKD; k++) {
      uint8_t u2[7]; uint8_t ul2 = 0;                       // re-activate (PN532 drops the card on a failed auth)
      if (!s_nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, u2, &ul2, 250)) break;
      if ((s_nfc.mifareclassic_AuthenticateBlock(u2, ul2, b, 0, (uint8_t*)KD[k]) ||
           s_nfc.mifareclassic_AuthenticateBlock(u2, ul2, b, 1, (uint8_t*)KD[k])) &&
          s_nfc.mifareclassic_ReadDataBlock(b, data)) {
        memcpy(buf + b * 16, data, 16); have[b] = true; got++; break;
      }
    }
  }
  if (got == 0) {
    rfidRestoreBus();
    rfidResultAndDismiss("Full Clone", "No keys", "Could not crack any sector with\nthe built-in key dictionary.");
    return;
  }

  // present the magic card and write the dump back
  uint8_t muid[7] = {0}; uint8_t mlen = 0;
  char intro[80]; snprintf(intro, sizeof(intro), "Read %d/%d blocks.\nPresent the MAGIC card to write.", got, blocks);
  if (!rfidListenIso14443a("Full Clone", "Cancel", muid, &mlen,
                           (unsigned long)RFID_TAG_LISTEN_TIMEOUT_MS, "Present MAGIC card", intro)) {
    rfidRestoreBus(); return;
  }
  rfidTransitionToProgress("Full Clone", "Writing clone", "Cancel", "Writing blocks to the magic card.");
  uint8_t keyFF[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
  int wrote = 0;
  for (int b = 0; b < blocks; b++) {
    if (!have[b] || (b % 4) == 3) continue;                // skip unread blocks and sector trailers
    char l2[40]; snprintf(l2, sizeof(l2), "write block %d / %d", b, blocks - 1);
    rfidDynamicBand(RF_DYN_TOP_PROG, "Writing clone", l2);
    uint8_t blk[16]; memcpy(blk, buf + b * 16, 16);
    if (b == 0) blk[4] = blk[0] ^ blk[1] ^ blk[2] ^ blk[3];   // fix UID BCC
    if (s_nfc.mifareclassic_AuthenticateBlock(muid, mlen, b, 0, keyFF) &&
        s_nfc.mifareclassic_WriteDataBlock(b, blk)) wrote++;
  }
  rfidRestoreBus();
  sdLogLine("fullclone", String("read=") + got + " wrote=" + wrote);
  char body[130]; snprintf(body, sizeof(body), "Read %d, wrote %d blocks.\nSector trailers left intact.", got, wrote);
  rfidResultAndDismiss("Full Clone", wrote > 0 ? "Done" : "Failed", body);
}

} // namespace RfidNfc
