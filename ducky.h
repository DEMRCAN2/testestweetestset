#pragma once

#include <Arduino.h>

namespace Ducky {
  void setup();
  void loop();
  void enter();     // BLE rubber ducky (/ducky)
  void enterUsb();  // BadUSB over native USB-C (/badusb)
  bool active();
  void exit();
}
