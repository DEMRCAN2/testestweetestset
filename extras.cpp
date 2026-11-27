// extras.cpp — shared helpers (DEMRCAN2): SD event logging + OUI vendor lookup.
#include "config.h"
#include "utils.h"
#include <SD.h>
#include <Arduino.h>

// ---- SD event log ----
void sdLogLine(const char* tag, const String& line) {
  restoreSdAfterSharedSpi();
  if (!SD.exists("/logs")) SD.mkdir("/logs");
  File f = SD.open("/logs/divv2.log", FILE_APPEND);
  if (!f) return;
  f.print(millis()); f.print(" ["); f.print(tag); f.print("] ");
  f.println(line);
  f.close();
}

// ---- OUI -> vendor (small built-in table of common prefixes) ----
struct OuiRow { uint8_t p[3]; const char* name; };
static const OuiRow OUI[] = {
  {{0x00,0x03,0x93},"Apple"},   {{0x00,0x05,0x02},"Apple"},   {{0x3C,0x07,0x54},"Apple"},
  {{0xF0,0x18,0x98},"Apple"},   {{0xAC,0xDE,0x48},"Apple"},   {{0x00,0x1A,0x11},"Google"},
  {{0x00,0x1D,0x0F},"TP-Link"}, {{0x50,0xC7,0xBF},"TP-Link"}, {{0xD8,0x07,0xB6},"TP-Link"},
  {{0x00,0x12,0x17},"Cisco"},   {{0x00,0x1B,0x0C},"Cisco"},   {{0x00,0x50,0x56},"VMware"},
  {{0x00,0x16,0x6C},"Samsung"}, {{0x34,0x23,0x87},"Samsung"}, {{0x5C,0x0A,0x5B},"Samsung"},
  {{0x00,0x24,0xD7},"Intel"},   {{0x3C,0xA9,0xF4},"Intel"},   {{0x00,0x1E,0x58},"D-Link"},
  {{0x1C,0xBD,0xB9},"D-Link"},  {{0x00,0x90,0x4C},"Epson"},   {{0xB8,0x27,0xEB},"RaspberryPi"},
  {{0xDC,0xA6,0x32},"RaspberryPi"}, {{0x00,0x0C,0x29},"VMware"}, {{0x18,0xFE,0x34},"Espressif"},
  {{0x24,0x0A,0xC4},"Espressif"},{{0x7C,0x9E,0xBD},"Espressif"},{{0xA4,0x77,0x33},"Google"},
  {{0x00,0x17,0x88},"Philips"}, {{0xEC,0xFA,0xBC},"Huawei"},   {{0x00,0x25,0x9C},"Cisco-Linksys"}
};
static const int OUI_N = sizeof(OUI) / sizeof(OUI[0]);

const char* ouiVendor(const uint8_t* mac) {
  for (int i = 0; i < OUI_N; i++)
    if (mac[0] == OUI[i].p[0] && mac[1] == OUI[i].p[1] && mac[2] == OUI[i].p[2]) return OUI[i].name;
  return (mac[0] & 0x02) ? "random/local" : "unknown";
}

// ---- shared waterfall (identical heat palette + mirrored scroll to Packet Monitor) ----
#include "shared.h"   // tft

uint16_t fxHeat(int k) {
  if (k < 0) k = 0; if (k > 127) k = 127;
  uint8_t r, g, b;
  if (k < 32)      { r = k / 2; g = 0;            b = k; }
  else if (k < 64) { r = k / 2; g = 0;            b = 63 - k; }
  else if (k < 96) { r = 31;    g = (k - 64) * 2; b = 0; }
  else             { r = 31;    g = 63;           b = k - 96; }
  return (uint16_t)((r << 11) | (g << 5) | b);
}

static int s_wfEpoch = 0;
void fxWaterfallReset() { s_wfEpoch = 0; }

void fxWaterfallLine(const int* vals, int n, int vmin, int vmax, int topY, int height) {
  if (n < 1 || height < 2) return;
  const int left_x = 120;
  const int half = 118;                       // mirror half-width (fits 240px)
  const int row = topY + s_wfEpoch;
  for (int x = 0; x < half; x++) {
    int idx = (n > 1) ? (x * (n - 1)) / (half - 1) : 0;
    int v = vals[idx];
    int k = ::map(constrain(v, vmin, vmax), vmin, vmax, 0, 127);
    uint16_t c = fxHeat(k);
    tft.drawPixel(left_x + x, row, c);
    tft.drawPixel(left_x - x, row, c);
  }
  s_wfEpoch++;
  if (s_wfEpoch >= height) s_wfEpoch = 0;
}
