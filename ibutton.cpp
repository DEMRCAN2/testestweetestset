// ibutton.cpp — iButton / 1-Wire (Dallas DS1990A) reader (DEMRCAN2).
// Bit-banged 1-Wire, no external library. Reads the 64-bit ROM (family + 48-bit
// serial + CRC8) off an iButton / DS18B20-style device on IBUTTON_PIN.
//
// Set IBUTTON_PIN to the GPIO you wired the 1-Wire data line to (4.7k pull-up to
// 3V3 recommended). Default 26 — change to match your board.

#include "config.h"
#include "icon.h"
#include "shared.h"
#include "fxui.h"
#include "fx.h"

#ifndef IBUTTON_PIN
#define IBUTTON_PIN 26
#endif

#define IB_TXT  UI_TEXT
#define IB_GRN  GREEN
#define IB_ORA  ORANGE
#define IB_RED  RED
#define IB_GRY  GRAY

namespace {

const int OW = IBUTTON_PIN;

inline void owLow()     { pinMode(OW, OUTPUT); digitalWrite(OW, LOW); }
inline void owRelease() { pinMode(OW, INPUT); }   // pull-up brings it high

bool owReset() {
  owLow();
  delayMicroseconds(480);
  owRelease();
  delayMicroseconds(70);
  bool presence = (digitalRead(OW) == 0);
  delayMicroseconds(410);
  return presence;
}
void owWriteBit(uint8_t b) {
  if (b) { owLow(); delayMicroseconds(6);  owRelease(); delayMicroseconds(64); }
  else   { owLow(); delayMicroseconds(60); owRelease(); delayMicroseconds(10); }
}
uint8_t owReadBit() {
  owLow(); delayMicroseconds(6);
  owRelease(); delayMicroseconds(9);
  uint8_t r = digitalRead(OW) ? 1 : 0;
  delayMicroseconds(55);
  return r;
}
void owWrite(uint8_t v) { for (int i = 0; i < 8; i++) { owWriteBit(v & 1); v >>= 1; } }
uint8_t owRead() { uint8_t v = 0; for (int i = 0; i < 8; i++) if (owReadBit()) v |= (1 << i); return v; }

uint8_t crc8(const uint8_t* d, int n) {
  uint8_t crc = 0;
  for (int i = 0; i < n; i++) {
    uint8_t in = d[i];
    for (int b = 0; b < 8; b++) {
      uint8_t mix = (crc ^ in) & 0x01;
      crc >>= 1;
      if (mix) crc ^= 0x8C;
      in >>= 1;
    }
  }
  return crc;
}

// Read the 8-byte ROM via Read-ROM (0x33). Returns true if a device answered.
bool readRom(uint8_t* rom) {
  noInterrupts();
  bool present = owReset();
  if (present) { owWrite(0x33); for (int i = 0; i < 8; i++) rom[i] = owRead(); }
  interrupts();
  return present;
}

bool frame = false;
uint32_t lastTry = 0;
uint8_t  lastRom[8];
bool     haveRom = false;

inline bool leave() { return isButtonPressedEdge(BTN_LEFT) || featureExitButtonPressed(); }

}  // namespace

namespace IButton {

void setup() {
  feature_exit_requested = false;
  setTouchButtonInputEnabled(true);
  owRelease();
  frame = false; haveRom = false; lastTry = 0;
}

void loop() {
  maintainTouchNavBar();
  if (!frame) {
    Fx::header("iButton Reader", false, IB_GRN);
    char l[32]; snprintf(l, sizeof(l), "1-Wire on GPIO %d", OW);
    Fx::leftText(l, 56, IB_GRY);
    Fx::termReset(72);
    Fx::termLine("[*] touch an iButton to the", IB_GRY);
    Fx::termLine("    probe...", IB_GRY);
    Fx::nav("Back", nullptr, "Exit", nullptr, nullptr);
    frame = true;
  }

  if (millis() - lastTry > 400) {
    lastTry = millis();
    uint8_t rom[8];
    if (readRom(rom)) {
      // skip all-zero / all-FF noise
      bool allz = true, allf = true;
      for (int i = 0; i < 8; i++) { if (rom[i] != 0x00) allz = false; if (rom[i] != 0xFF) allf = false; }
      if (!allz && !allf) {
        if (!haveRom || memcmp(rom, lastRom, 8) != 0) {
          memcpy(lastRom, rom, 8); haveRom = true;
          char l[48];
          snprintf(l, sizeof(l), "ID %02X%02X%02X%02X%02X%02X%02X%02X",
                   rom[0], rom[1], rom[2], rom[3], rom[4], rom[5], rom[6], rom[7]);
          Fx::termLine(l, IB_GRN);
          snprintf(l, sizeof(l), "family 0x%02X  crc %s", rom[0],
                   crc8(rom, 7) == rom[7] ? "OK" : "BAD");
          Fx::termLine(l, crc8(rom, 7) == rom[7] ? IB_TXT : IB_RED);
        }
      }
    }
  }

  if (leave()) feature_exit_requested = true;
  delay(6);
}

void exit() { owRelease(); }

}  // namespace IButton
