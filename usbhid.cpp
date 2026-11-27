// usbhid.cpp — native USB-C HID keyboard backend for BadUSB (DEMRCAN2).
// Isolated from NimBLE: this file includes TinyUSB's USB HID only.

#include "usbhid.h"
#include "USB.h"
#include "USBHIDKeyboard.h"

static USBHIDKeyboard s_kbd;
static bool s_begun = false;

namespace UsbHid {

void begin() {
  if (s_begun) return;
  s_kbd.begin();
  USB.begin();
  s_begun = true;
}

bool ready() { return s_begun; }

void sendReport(const void* r8) {
  if (!s_begun) return;
  s_kbd.sendReport((KeyReport*)r8);
}

}  // namespace UsbHid
