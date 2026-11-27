// apps.cpp — Page-2 features for DIVV2-CUSTOMFIRMWARE-PCB (DEMRCAN2)
//   • Attacks : WPS PIN attack (Bruce-style) against YOUR OWN / authorised AP
//   • Apps    : 5 playable games (Snake, Pong, Breakout, Flappy, 2048)
//   • AI      : simple offline question/answer helper
//
// LEGAL: WPS PIN testing is only for networks you own or are explicitly
// authorised to test.
//
// All screens poll physical buttons + raw touch and run their own blocking
// loop, returning to the caller (main menu) when the user quits.

#include "apps.h"
#include "config.h"
#include "icon.h"
#include "utils.h"
#include "shared.h"
#include "KeyboardUI.h"

#include <Arduino.h>
#include <math.h>
#include <WiFi.h>
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_wps.h"

// ───────────────────────── shared helpers ─────────────────────────
namespace {

const int APP_TOP = 26;           // first usable y under the title row
const int APP_BOT = 316;          // last usable y
const int SCR_W   = 240;

// Rising-edge detector that does not depend on the global feature flags
// (games are driven by the physical D-pad + SELECT).
struct Edge { bool last = false; };
bool edge(int pin, Edge& e) {
  bool cur = isButtonPressed(pin);
  bool e2 = cur && !e.last;
  e.last = cur;
  return e2;
}

bool quitPressed() { return featureExitButtonPressed(); }

void waitSelectRelease() {
  unsigned long t = millis();
  while (featureExitButtonPressed() && millis() - t < 1500) delay(10);
  delay(60);
}

// One-shot raw-touch tap (returns true once per fresh touch).
bool touchTap() {
  static bool was = false;
  int x, y;
  bool down = readTouchXY(x, y);
  bool tap = down && !was;
  was = down;
  return tap;
}

void appHeader(const char* title) {
  tft.fillScreen(UI_BG);
  tft.fillRect(0, 0, SCR_W, 22, UI_ICON);
  tft.setTextFont(2);
  tft.setTextColor(UI_BG, UI_ICON);
  tft.setCursor(8, 3);
  tft.print(title);
  tft.setTextFont(1);
  tft.setTextColor(UI_DIM_TEXT, UI_ICON);
  tft.setTextDatum(TR_DATUM);
  tft.drawString("SELECT=back", SCR_W - 6, 7, 1);
  tft.setTextDatum(TL_DATUM);
}

void centerText(const char* s, int y, uint16_t col, uint8_t font = 2) {
  tft.setTextFont(font);
  tft.setTextColor(col, UI_BG);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(s, SCR_W / 2, y, font);
  tft.setTextDatum(TL_DATUM);
}

uint32_t rnd(uint32_t n) { return esp_random() % n; }

// Game-over banner; returns true to restart, false to quit.
bool gameOver(int score) {
  tft.fillRect(20, 120, 200, 90, UI_BG);
  tft.drawRect(20, 120, 200, 90, UI_WARN);
  centerText("GAME OVER", 142, UI_WARN, 2);
  char buf[24];
  snprintf(buf, sizeof(buf), "Score: %d", score);
  centerText(buf, 166, UI_TEXT, 2);
  centerText("any key = retry", 190, UI_DIM_TEXT, 1);
  waitSelectRelease();
  while (true) {
    if (quitPressed()) { waitSelectRelease(); return false; }
    if (isButtonPressed(BTN_UP) || isButtonPressed(BTN_DOWN) ||
        isButtonPressed(BTN_LEFT) || isButtonPressed(BTN_RIGHT)) {
      delay(150); return true;
    }
    int x, y; if (readTouchXY(x, y)) { delay(150); return true; }
    delay(15);
  }
}

// ───────────────────────── Game 1: Snake ─────────────────────────
void gameSnake() {
  const int CELL = 10;
  const int COLS = 22, ROWS = 28;
  const int OX = 10, OY = APP_TOP + 6;
  Edge eu, ed, el, er;

  while (true) {
    appHeader("SNAKE");
    tft.drawRect(OX - 2, OY - 2, COLS * CELL + 4, ROWS * CELL + 4, UI_LINE);

    int sx[COLS * ROWS], sy[COLS * ROWS];
    int len = 4;
    for (int i = 0; i < len; i++) { sx[i] = 8 - i; sy[i] = 10; }
    int dx = 1, dy = 0;
    int fx = rnd(COLS), fy = rnd(ROWS);
    int score = 0;
    unsigned long last = millis();
    bool dead = false;

    while (!dead) {
      if (quitPressed()) { waitSelectRelease(); return; }
      if (edge(BTN_UP, eu)    && dy == 0) { dx = 0; dy = -1; }
      if (edge(BTN_DOWN, ed)  && dy == 0) { dx = 0; dy = 1; }
      if (edge(BTN_LEFT, el)  && dx == 0) { dx = -1; dy = 0; }
      if (edge(BTN_RIGHT, er) && dx == 0) { dx = 1; dy = 0; }

      if (millis() - last < 130) { delay(5); continue; }
      last = millis();

      int nx = sx[0] + dx, ny = sy[0] + dy;
      if (nx < 0 || nx >= COLS || ny < 0 || ny >= ROWS) { dead = true; break; }
      for (int i = 0; i < len; i++) if (sx[i] == nx && sy[i] == ny) { dead = true; break; }
      if (dead) break;

      bool grow = (nx == fx && ny == fy);
      int tailx = sx[len - 1], taily = sy[len - 1];
      for (int i = len - 1; i > 0; i--) { sx[i] = sx[i - 1]; sy[i] = sy[i - 1]; }
      sx[0] = nx; sy[0] = ny;

      if (grow) {
        if (len < COLS * ROWS) { sx[len] = tailx; sy[len] = taily; len++; }
        score++;
        do { fx = rnd(COLS); fy = rnd(ROWS); } while (false);
        tft.fillRect(OX + fx * CELL, OY + fy * CELL, CELL - 1, CELL - 1, UI_WARN);
      } else {
        tft.fillRect(OX + tailx * CELL, OY + taily * CELL, CELL - 1, CELL - 1, UI_BG);
      }
      tft.fillRect(OX + sx[0] * CELL, OY + sy[0] * CELL, CELL - 1, CELL - 1, UI_OK);
      if (len > 1)
        tft.fillRect(OX + sx[1] * CELL, OY + sy[1] * CELL, CELL - 1, CELL - 1, UI_ACCENT);
      tft.fillRect(OX + fx * CELL, OY + fy * CELL, CELL - 1, CELL - 1, UI_WARN);

      char hud[16]; snprintf(hud, sizeof(hud), "%d", score);
      tft.setTextFont(1); tft.setTextColor(UI_DIM_TEXT, UI_BG);
      tft.fillRect(OX, APP_BOT - 8, 60, 8, UI_BG);
      tft.setCursor(OX, APP_BOT - 8); tft.print("len "); tft.print(len);
    }
    if (!gameOver(score)) return;
  }
}

// ───────────────────────── Game 2: Pong ─────────────────────────
void gamePong() {
  const int PW = 54, PH = 8;
  const int top = APP_TOP + 4, bot = APP_BOT - 4;
  while (true) {
    appHeader("PONG");
    int px = (SCR_W - PW) / 2;          // player (bottom)
    int ax = (SCR_W - PW) / 2;          // ai (top)
    float bx = SCR_W / 2, by = (top + bot) / 2;
    float vx = 1.6f, vy = 2.2f;
    int ps = 0, as = 0;
    int opx = px, oax = ax; float obx = bx, oby = by;

    while (true) {
      if (quitPressed()) { waitSelectRelease(); return; }
      if (isButtonPressed(BTN_LEFT))  px -= 6;
      if (isButtonPressed(BTN_RIGHT)) px += 6;
      px = constrain(px, 0, SCR_W - PW);

      // simple AI
      if (ax + PW / 2 < bx - 2) ax += 3;
      else if (ax + PW / 2 > bx + 2) ax -= 3;
      ax = constrain(ax, 0, SCR_W - PW);

      bx += vx; by += vy;
      if (bx < 3 || bx > SCR_W - 3) vx = -vx;
      // player paddle
      if (by > bot - PH - 3 && bx > px && bx < px + PW) { vy = -fabs(vy); by = bot - PH - 3; }
      else if (by > bot) { as++; bx = SCR_W / 2; by = (top + bot) / 2; vy = -2.2f; vx = (rnd(2) ? 1.6f : -1.6f); }
      // ai paddle
      if (by < top + PH + 3 && bx > ax && bx < ax + PW) { vy = fabs(vy); by = top + PH + 3; }
      else if (by < top) { ps++; bx = SCR_W / 2; by = (top + bot) / 2; vy = 2.2f; vx = (rnd(2) ? 1.6f : -1.6f); }

      // redraw (erase olds)
      tft.fillRect(opx, bot - PH, PW, PH, UI_BG);
      tft.fillRect(oax, top, PW, PH, UI_BG);
      tft.fillCircle((int)obx, (int)oby, 3, UI_BG);
      tft.fillRect(px, bot - PH, PW, PH, UI_OK);
      tft.fillRect(ax, top, PW, PH, UI_WARN);
      tft.fillCircle((int)bx, (int)by, 3, UI_TEXT);
      opx = px; oax = ax; obx = bx; oby = by;

      char hud[20]; snprintf(hud, sizeof(hud), "You %d : %d CPU", ps, as);
      tft.setTextFont(1); tft.fillRect(60, (top + bot) / 2 - 4, 130, 9, UI_BG);
      tft.setTextColor(UI_DIM_TEXT, UI_BG); tft.setTextDatum(MC_DATUM);
      tft.drawString(hud, SCR_W / 2, (top + bot) / 2, 1); tft.setTextDatum(TL_DATUM);

      if (ps >= 7 || as >= 7) { if (!gameOver(ps)) return; break; }
      delay(12);
    }
  }
}

// ─────────────────────── Game 3: Breakout ───────────────────────
void gameBreakout() {
  const int PW = 48, PH = 7;
  const int NCOL = 6, NROW = 5;          // brick cols/rows
  const int top = APP_TOP + 4, bot = APP_BOT - 4;
  const int bw = SCR_W / NCOL;
  while (true) {
    appHeader("BREAKOUT");
    bool brick[NROW][NCOL];
    for (int r = 0; r < NROW; r++) for (int c = 0; c < NCOL; c++) brick[r][c] = true;
    int remaining = NROW * NCOL;
    for (int r = 0; r < NROW; r++)
      for (int c = 0; c < NCOL; c++)
        tft.fillRect(c * bw + 1, top + 10 + r * 12, bw - 2, 10,
                     (r & 1) ? UI_ACCENT : UI_OK);

    int px = (SCR_W - PW) / 2, opx = px;
    float bx = SCR_W / 2, by = bot - 40, vx = 1.7f, vy = -2.3f, obx = bx, oby = by;
    int score = 0;

    while (true) {
      if (quitPressed()) { waitSelectRelease(); return; }
      if (isButtonPressed(BTN_LEFT))  px -= 7;
      if (isButtonPressed(BTN_RIGHT)) px += 7;
      px = constrain(px, 0, SCR_W - PW);

      bx += vx; by += vy;
      if (bx < 3 || bx > SCR_W - 3) vx = -vx;
      if (by < top + 4) vy = -vy;
      if (by > bot - PH - 3 && bx > px && bx < px + PW) {
        vy = -fabs(vy);
        vx += ((bx - (px + PW / 2.0f)) / (PW / 2.0f)) * 1.2f;
        vx = constrain(vx, -3.2f, 3.2f);
        by = bot - PH - 3;
      }
      if (by > bot) { if (!gameOver(score)) return; break; }

      // brick hit
      int c = (int)bx / bw;
      int r = (int)(by - (top + 10)) / 12;
      if (r >= 0 && r < NROW && c >= 0 && c < NCOL && brick[r][c]) {
        brick[r][c] = false; remaining--; score += 10; vy = -vy;
        tft.fillRect(c * bw + 1, top + 10 + r * 12, bw - 2, 10, UI_BG);
      }

      tft.fillRect(opx, bot - PH, PW, PH, UI_BG);
      tft.fillCircle((int)obx, (int)oby, 3, UI_BG);
      tft.fillRect(px, bot - PH, PW, PH, UI_TEXT);
      tft.fillCircle((int)bx, (int)by, 3, UI_WARN);
      opx = px; obx = bx; oby = by;

      if (remaining <= 0) {
        centerText("YOU WIN!", 150, UI_OK, 2);
        if (!gameOver(score)) return; break;
      }
      delay(12);
    }
  }
}

// ─────────────────────── Game 4: Flappy ───────────────────────
void gameFlappy() {
  const int top = APP_TOP + 4, bot = APP_BOT - 4;
  const int GAP = 70, PW = 34;
  while (true) {
    appHeader("FLAPPY");
    centerText("tap screen to flap", 160, UI_DIM_TEXT, 1);
    float y = (top + bot) / 2, vy = 0, oy = y;
    int px = SCR_W, gapY = (top + bot) / 2, opx = px;
    int score = 0; bool started = false;
    touchTap();  // clear

    while (true) {
      if (quitPressed()) { waitSelectRelease(); return; }
      if (touchTap()) { vy = -4.4f; started = true; }
      if (!started) { delay(20); continue; }

      vy += 0.32f; y += vy;
      px -= 3;
      if (px < -PW) { px = SCR_W; gapY = top + 30 + rnd(bot - top - 60 - GAP); score++; }

      if (y < top + 4 || y > bot - 4) { if (!gameOver(score)) return; break; }
      // pipe collision
      if (px < SCR_W / 2 + 8 && px + PW > SCR_W / 2 - 8 &&
          (y < gapY || y > gapY + GAP)) { if (!gameOver(score)) return; break; }

      // erase + draw pipes
      tft.fillRect(opx, top, PW, bot - top, UI_BG);
      tft.fillRect(px, top, PW, gapY - top, UI_OK);
      tft.fillRect(px, gapY + GAP, PW, bot - (gapY + GAP), UI_OK);
      tft.fillCircle(SCR_W / 2, (int)oy, 6, UI_BG);
      tft.fillCircle(SCR_W / 2, (int)y, 6, UI_WARN);
      opx = px; oy = y;

      char hud[8]; snprintf(hud, sizeof(hud), "%d", score);
      tft.setTextFont(2); tft.fillRect(SCR_W / 2 - 12, top, 24, 18, UI_BG);
      tft.setTextColor(UI_TEXT, UI_BG); tft.setTextDatum(MC_DATUM);
      tft.drawString(hud, SCR_W / 2, top + 9, 2); tft.setTextDatum(TL_DATUM);
      delay(18);
    }
  }
}

// ─────────────────────── Game 5: 2048 ───────────────────────
void draw2048(int g[4][4]) {
  const int OX = 16, OY = APP_TOP + 30, S = 50, GAPp = 2;
  for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
    int v = g[r][c];
    uint16_t col = UI_LINE;
    if (v) { uint16_t tints[] = { UI_OK, UI_ACCENT, UI_BLE, UI_WARN }; col = tints[(int)(log(v) / log(2)) % 4]; }
    int x = OX + c * (S + GAPp), y = OY + r * (S + GAPp);
    tft.fillRoundRect(x, y, S, S, 4, v ? col : UI_LINE);
    if (v) {
      char b[8]; snprintf(b, sizeof(b), "%d", v);
      tft.setTextDatum(MC_DATUM); tft.setTextColor(UI_BG, col);
      tft.drawString(b, x + S / 2, y + S / 2, 2); tft.setTextDatum(TL_DATUM);
    }
  }
}
bool slide2048(int g[4][4], int dr, int dc) {
  bool moved = false;
  for (int k = 0; k < 4; k++) {
    int line[4], n = 0;
    for (int i = 0; i < 4; i++) {
      int r = (dr != 0) ? ((dr > 0) ? 3 - i : i) : k;
      int c = (dc != 0) ? ((dc > 0) ? 3 - i : i) : k;
      if (g[r][c]) line[n++] = g[r][c];
    }
    int out[4] = {0, 0, 0, 0}, m = 0;
    for (int i = 0; i < n; i++) {
      if (i + 1 < n && line[i] == line[i + 1]) { out[m++] = line[i] * 2; i++; }
      else out[m++] = line[i];
    }
    for (int i = 0; i < 4; i++) {
      int r = (dr != 0) ? ((dr > 0) ? 3 - i : i) : k;
      int c = (dc != 0) ? ((dc > 0) ? 3 - i : i) : k;
      int nv = (i < m) ? out[i] : 0;
      if (g[r][c] != nv) moved = true;
      g[r][c] = nv;
    }
  }
  return moved;
}
void add2048(int g[4][4]) {
  int empty[16][2], n = 0;
  for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) if (!g[r][c]) { empty[n][0] = r; empty[n][1] = c; n++; }
  if (!n) return;
  int i = rnd(n);
  g[empty[i][0]][empty[i][1]] = (rnd(10) == 0) ? 4 : 2;
}
void game2048() {
  Edge eu, ed, el, er;
  while (true) {
    appHeader("2048");
    centerText("D-pad to slide", APP_TOP + 10, UI_DIM_TEXT, 1);
    int g[4][4] = {{0}};
    add2048(g); add2048(g); draw2048(g);
    int score = 0; bool over = false;

    while (!over) {
      if (quitPressed()) { waitSelectRelease(); return; }
      bool moved = false;
      if (edge(BTN_UP, eu))    moved = slide2048(g, -1, 0);
      else if (edge(BTN_DOWN, ed))  moved = slide2048(g, 1, 0);
      else if (edge(BTN_LEFT, el))  moved = slide2048(g, 0, -1);
      else if (edge(BTN_RIGHT, er)) moved = slide2048(g, 0, 1);
      if (moved) { add2048(g); draw2048(g);
        for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) if (g[r][c] > score) score = g[r][c];
      }
      // lose check
      bool full = true;
      for (int r = 0; r < 4 && full; r++) for (int c = 0; c < 4; c++) if (!g[r][c]) { full = false; break; }
      if (full) {
        bool canMove = false;
        for (int r = 0; r < 4 && !canMove; r++) for (int c = 0; c < 4; c++) {
          if (c < 3 && g[r][c] == g[r][c + 1]) canMove = true;
          if (r < 3 && g[r][c] == g[r + 1][c]) canMove = true;
        }
        if (!canMove) over = true;
      }
      delay(15);
    }
    if (!gameOver(score)) return;
  }
}

}  // namespace

// ───────────────────────── Apps: games menu ─────────────────────────
void Apps::runGamesMenu() {
  const char* names[] = { "Snake", "Pong", "Breakout", "Flappy", "2048", "< Back" };
  const int N = 6;
  int sel = 0, lastSel = -1;
  Edge eu, ed;
  waitSelectRelease();

  auto drawList = [&](bool full) {
    if (full) { appHeader("APPS / GAMES"); }
    for (int i = 0; i < N; i++) {
      if (!full && i != sel && i != lastSel) continue;
      int y = APP_TOP + 14 + i * 40;
      bool s = (i == sel);
      tft.fillRect(8, y, SCR_W - 16, 34, s ? UI_ICON : UI_BG);
      if (s) tft.fillRect(8, y, 4, 34, UI_ACCENT);
      tft.setTextFont(2);
      tft.setTextColor(s ? UI_BG : UI_TEXT, s ? UI_ICON : UI_BG);
      tft.setCursor(22, y + 8);
      tft.print(names[i]);
    }
  };
  drawList(true); lastSel = sel;

  while (true) {
    if (edge(BTN_UP, eu))   { sel = (sel - 1 + N) % N; drawList(false); lastSel = sel; }
    if (edge(BTN_DOWN, ed)) { sel = (sel + 1) % N;     drawList(false); lastSel = sel; }

    if (featureExitButtonPressed()) {
      waitSelectRelease();
      if (sel == N - 1) return;        // "< Back"
      switch (sel) {
        case 0: gameSnake();    break;
        case 1: gamePong();     break;
        case 2: gameBreakout(); break;
        case 3: gameFlappy();   break;
        case 4: game2048();     break;
      }
      // returned from a game → repaint menu
      drawList(true); lastSel = sel;
    }

    int tx, ty;
    if (readTouchXY(tx, ty)) {
      for (int i = 0; i < N; i++) {
        int y = APP_TOP + 14 + i * 40;
        if (ty >= y && ty <= y + 34) {
          sel = i; drawList(false); lastSel = sel; delay(150);
          if (sel == N - 1) return;
          switch (sel) {
            case 0: gameSnake();    break;
            case 1: gamePong();     break;
            case 2: gameBreakout(); break;
            case 3: gameFlappy();   break;
            case 4: game2048();     break;
          }
          drawList(true); lastSel = sel;
          break;
        }
      }
    }
    delay(15);
  }
}

// ───────────────────────── Apps: offline AI ─────────────────────────
namespace {
String aiReply(const String& qIn) {
  String q = qIn; q.toLowerCase(); q.trim();
  auto has = [&](const char* k) { return q.indexOf(k) >= 0; };

  if (q.length() == 0) return "Ask me something.";
  if (has("merhaba") || has("selam") || has("hello") || has("hi "))
    return "Merhaba! Nasil yardimci olabilirim?";
  if (has("adin") || has("ismin") || has("kimsin") || has("who are you") || has("your name"))
    return "Ben DIVV5'in dahili asistaniyim. Cevrimdisi calisirim.";
  if (has("nasilsin") || has("how are you"))
    return "Iyiyim, tesekkurler! Sen nasilsin?";
  if (has("pil") || has("batarya") || has("battery")) {
    char b[48]; snprintf(b, sizeof(b), "Pil voltaji: %.2f V", currentBatteryVoltage);
    return String(b);
  }
  if (has("saat") || has("uptime") || has("sure") || has("time")) {
    unsigned long s = millis() / 1000;
    char b[48]; snprintf(b, sizeof(b), "Acilistan beri: %lu dk %lu sn", s / 60, s % 60);
    return String(b);
  }
  if (has("cihaz") || has("device") || has("divv") || has("donanim")) {
    return "ESP32-S3 + ILI9341. WiFi/BLE/SubGHz + oyunlar + bu AI.";
  }
  if (has("tesekkur") || has("sagol") || has("thanks") || has("thank you"))
    return "Rica ederim!";
  // simple "a + b" / "a * b" math
  {
    int op = -1; char oc = 0;
    const char* ops = "+-*/";
    for (int i = 0; i < 4; i++) { int p = q.indexOf(ops[i]); if (p > 0) { op = p; oc = ops[i]; break; } }
    if (op > 0) {
      long a = q.substring(0, op).toInt();
      long b = q.substring(op + 1).toInt();
      long r = 0; bool ok = true;
      switch (oc) { case '+': r = a + b; break; case '-': r = a - b; break;
                    case '*': r = a * b; break; case '/': if (b) r = a / b; else ok = false; break; }
      if (ok) { char bb[48]; snprintf(bb, sizeof(bb), "= %ld", r); return String(bb); }
    }
  }
  if (has("?") || has("ne ") || has("nedir") || has("what") || has("how"))
    return "Cevrimdisiyim, bu yuzden basit sorulari yanitlarim: pil, sure, matematik, cihaz.";
  return "Anlayamadim. 'pil', 'sure', '12+7' gibi seyler deneyebilirsin.";
}
}  // namespace

void Apps::runAi() {
  waitSelectRelease();
  while (true) {
    OnScreenKeyboardConfig cfg = {};
    cfg.titleLine1      = "DIVV5 AI";
    cfg.titleLine2      = "Sorunu yaz (bos = cik)";
    osKeyboardUseStandardLayout(cfg);
    cfg.maxLen          = 48;
    cfg.shuffleNames    = nullptr;
    cfg.shuffleCount    = 0;
    cfg.buttonsY        = 195;
    cfg.backLabel       = "CIK";
    cfg.middleLabel     = "";
    cfg.okLabel         = "SOR";
    cfg.enableShuffle   = false;
    cfg.requireNonEmpty = false;
    cfg.emptyErrorMsg   = "";
    OnScreenKeyboardResult r = showOnScreenKeyboard(cfg, "");
    if (r.cancelled || (r.accepted && r.text.length() == 0)) return;

    String ans = aiReply(r.text);
    appHeader("DIVV5 AI");
    tft.setTextFont(2);
    tft.setTextColor(UI_DIM_TEXT, UI_BG);
    tft.setCursor(8, APP_TOP + 6); tft.print("> ");
    tft.setTextColor(UI_TEXT, UI_BG); tft.print(r.text);
    tft.drawFastHLine(8, APP_TOP + 28, SCR_W - 16, UI_LINE);
    tft.setTextColor(UI_OK, UI_BG);
    printWrappedText(8, APP_TOP + 40, SCR_W - 16, ans.c_str());
    centerText("SELECT=cik / dokun=yeni soru", APP_BOT - 10, UI_DIM_TEXT, 1);

    waitSelectRelease();
    while (true) {
      if (quitPressed()) { waitSelectRelease(); return; }
      int x, y; if (readTouchXY(x, y)) { delay(200); break; }
      delay(15);
    }
  }
}

// ───────────────────────── Apps: WPS PIN attack ─────────────────────────
// Real ESP-IDF WPS enrollee PIN flow. Authorised networks only.
namespace {
volatile bool  s_wpsDone = false;
volatile bool  s_wpsOk   = false;
String         s_wpsSsid, s_wpsPass;

void wpsEvent(WiFiEvent_t ev, WiFiEventInfo_t info) {
  switch (ev) {
    case ARDUINO_EVENT_WPS_ER_SUCCESS:
      s_wpsOk = true; s_wpsDone = true;
      s_wpsSsid = WiFi.SSID();
      s_wpsPass = WiFi.psk();
      break;
    case ARDUINO_EVENT_WPS_ER_FAILED:
    case ARDUINO_EVENT_WPS_ER_TIMEOUT:
      s_wpsOk = false; s_wpsDone = true;
      break;
    default: break;
  }
}
}  // namespace

void Apps::runAttacks() {
  waitSelectRelease();
  appHeader("WPS PIN");
  centerText("Agları taraniyor...", 140, UI_TEXT, 2);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  int n = WiFi.scanNetworks(false, false);
  if (n <= 0) {
    appHeader("WPS PIN");
    centerText("Ag bulunamadi.", 150, UI_WARN, 2);
    centerText("SELECT=cik", APP_BOT - 10, UI_DIM_TEXT, 1);
    while (!quitPressed()) delay(20); waitSelectRelease(); return;
  }
  if (n > 12) n = 12;

  int sel = 0, lastSel = -1;
  Edge eu, ed;
  auto drawNets = [&](bool full) {
    if (full) {
      appHeader("WPS PIN  (SELECT=basla)");
      tft.setTextFont(1); tft.setTextColor(UI_DIM_TEXT, UI_BG);
      tft.setCursor(8, APP_BOT - 10); tft.print("UP/DOWN sec  -  uzun SELECT: cik");
    }
    for (int i = 0; i < n; i++) {
      if (!full && i != sel && i != lastSel) continue;
      int y = APP_TOP + 6 + i * 22;
      bool s = (i == sel);
      tft.fillRect(6, y, SCR_W - 12, 20, s ? UI_ICON : UI_BG);
      if (s) tft.fillRect(6, y, 3, 20, UI_ACCENT);
      tft.setTextFont(1); tft.setTextColor(s ? UI_BG : UI_TEXT, s ? UI_ICON : UI_BG);
      tft.setCursor(14, y + 6);
      String ss = WiFi.SSID(i); if (ss.length() > 24) ss = ss.substring(0, 24);
      tft.print(ss); tft.print("  "); tft.print(WiFi.RSSI(i)); tft.print("dB");
    }
  };
  drawNets(true); lastSel = sel;

  // choose target
  while (true) {
    if (edge(BTN_UP, eu))   { sel = (sel - 1 + n) % n; drawNets(false); lastSel = sel; }
    if (edge(BTN_DOWN, ed)) { sel = (sel + 1) % n;     drawNets(false); lastSel = sel; }
    if (featureExitButtonPressed()) {
      // long-press = cancel, short = select
      unsigned long t = millis(); bool held = false;
      while (featureExitButtonPressed()) { if (millis() - t > 700) { held = true; break; } delay(10); }
      waitSelectRelease();
      if (held) { WiFi.scanDelete(); return; }
      break;
    }
    delay(15);
  }

  String target = WiFi.SSID(sel);
  WiFi.scanDelete();

  // run WPS PIN
  appHeader("WPS PIN");
  centerText(target.c_str(), 120, UI_TEXT, 2);
  centerText("WPS PIN deneniyor...", 150, UI_DIM_TEXT, 1);
  centerText("(yetkili ag olmali)", 168, UI_DIM_TEXT, 1);

  s_wpsDone = false; s_wpsOk = false;
  wifi_event_id_t wpsEvtId = WiFi.onEvent(wpsEvent);
  WiFi.mode(WIFI_STA);

  esp_wps_config_t cfg = WPS_CONFIG_INIT_DEFAULT(WPS_TYPE_PIN);
  strlcpy(cfg.factory_info.manufacturer, "ESPRESSIF", sizeof(cfg.factory_info.manufacturer));
  strlcpy(cfg.factory_info.model_number, "DIVV5",     sizeof(cfg.factory_info.model_number));
  strlcpy(cfg.factory_info.model_name,   "DIVV5",     sizeof(cfg.factory_info.model_name));
  strlcpy(cfg.factory_info.device_name,  "DIVV5",     sizeof(cfg.factory_info.device_name));

  bool started = (esp_wifi_wps_enable(&cfg) == ESP_OK) && (esp_wifi_wps_start(0) == ESP_OK);

  unsigned long t0 = millis();
  while (started && !s_wpsDone && millis() - t0 < 120000) {
    if (quitPressed()) { waitSelectRelease(); break; }
    // progress dots
    tft.fillCircle(60 + ((millis() / 400) % 6) * 20, 200, 3, UI_ACCENT);
    delay(120);
    tft.fillRect(50, 195, 140, 12, UI_BG);
  }
  esp_wifi_wps_disable();
  WiFi.removeEvent(wpsEvtId);

  appHeader("WPS PIN");
  if (s_wpsOk) {
    centerText("BASARILI", 110, UI_OK, 2);
    centerText(s_wpsSsid.c_str(), 140, UI_TEXT, 2);
    tft.setTextFont(2); tft.setTextColor(UI_WARN, UI_BG);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("PSK: " + s_wpsPass, SCR_W / 2, 168, 2);
    tft.setTextDatum(TL_DATUM);
  } else if (!started) {
    centerText("WPS baslatilamadi", 140, UI_WARN, 2);
  } else {
    centerText("Basarisiz / zaman asimi", 140, UI_WARN, 2);
    centerText("AP'de WPS kapali olabilir", 164, UI_DIM_TEXT, 1);
  }
  centerText("SELECT=cik", APP_BOT - 10, UI_DIM_TEXT, 1);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  waitSelectRelease();
  while (!quitPressed()) delay(20);
  waitSelectRelease();
}
