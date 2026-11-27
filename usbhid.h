#ifndef USBHID_H
#define USBHID_H

#include <stdint.h>

// Isolated native-USB HID keyboard backend for BadUSB.
// Kept in its own translation unit so TinyUSB's hid.h never shares a file with
// NimBLE's HIDTypes.h (their HID_SUBCLASS_NONE etc. macros/enums collide).
namespace UsbHid {
  void begin();                        // start USB HID (idempotent)
  bool ready();                        // true once begun
  void sendReport(const void* r8);     // r8 = 8-byte {mod,0,key[6]} report
}

#endif  // USBHID_H
