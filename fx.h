#ifndef FX_H
#define FX_H

// Extra attack/analysis features (DEMRCAN2). Each namespace is a native-style
// feature with setup()/loop()/exit(), launched directly from the (paged)
// submenus via runFxFeature(). Every loop() handles its own BTN_LEFT / exit and
// sets feature_exit_requested when the user leaves.

// ───────── WiFi (page 2) ─────────
namespace FxProbe   { void setup(); void loop(); void exit(); }   // probe-request logger
namespace FxTDeauth { void setup(); void loop(); void exit(); }   // targeted client deauth

// ───────── WiFi (page 3) ─────────
namespace FxDeauthShield { void setup(); void loop(); void exit(); }  // deauth-attack detector
namespace FxWpaDict      { void setup(); void loop(); void exit(); }  // online WPA wordlist
namespace FxDeauthBcast  { void setup(); void loop(); void exit(); }  // broadcast AP deauth
namespace FxLanPoison    { void setup(); void loop(); void exit(); }  // ARP + LLMNR (open nets)
namespace FxMacRandom    { void setup(); void loop(); void exit(); }  // spoof/randomize WiFi MAC
namespace FxPineapple    { void setup(); void loop(); void exit(); }  // evil-twin / karma detector

// ───────── BLE (page 2) ─────────
namespace FxGatt     { void setup(); void loop(); void exit(); }  // GATT explorer
namespace FxBleFlood { void setup(); void loop(); void exit(); }  // BLE connection flood

// ───────── SubGHz — each tool is now its own submenu entry ─────────
namespace FxFreq    { void setup(); void loop(); void exit(); }   // Frequency Analyzer
namespace FxOok     { void setup(); void loop(); void exit(); }   // OOK Decoder
namespace FxRoll    { void setup(); void loop(); void exit(); }   // RollJam (1-radio capture/replay)
namespace FxSubWF   { void setup(); void loop(); void exit(); }   // SubGHz Waterfall
namespace FxBitflip { void setup(); void loop(); void exit(); }   // Bit-flip Brute
namespace FxFlipper { void setup(); void loop(); void exit(); }   // Flipper .sub player (SD /flipper)
namespace FxKeeloq  { void setup(); void loop(); void exit(); }   // KeeLoq frame analyzer
namespace FxRc      { void setup(); void loop(); void exit(); }   // RCSwitch multi-proto decoder
namespace FxRawCap  { void setup(); void loop(); void exit(); }   // RAW OOK capture + replay (SD /subghz)
namespace FxTesla   { void setup(); void loop(); void exit(); }   // Tesla charge-port opener (315/433.92)

// ───────── 2.4GHz / NRF — each tool is now its own submenu entry ─────────
namespace FxNrfWF   { void setup(); void loop(); void exit(); }   // 2.4GHz Waterfall
namespace FxNrfKS   { void setup(); void loop(); void exit(); }   // KeySniffer
namespace FxNrfUNI  { void setup(); void loop(); void exit(); }   // Unifying Inject
namespace FxNrfDR   { void setup(); void loop(); void exit(); }   // Drone Takeover
// page 2/3 attacks
namespace FxNrfPromisc { void setup(); void loop(); void exit(); }  // Promiscuous Sniffer
namespace FxNrfPingF   { void setup(); void loop(); void exit(); }  // Ping Flood
namespace FxNrfFuzz    { void setup(); void loop(); void exit(); }  // Protocol Fuzzer
namespace FxNrfMassInj { void setup(); void loop(); void exit(); }  // Mass Mousejack Inject
namespace FxNrfHijack  { void setup(); void loop(); void exit(); }  // Dongle Hijack
namespace FxNrfMitm    { void setup(); void loop(); void exit(); }  // ESB MITM
namespace FxNrfKbDec   { void setup(); void loop(); void exit(); }  // Keyboard Full Decode
namespace FxNrfRoll    { void setup(); void loop(); void exit(); }  // Rolling Replay
namespace FxNrfFollowJ { void setup(); void loop(); void exit(); }  // Follow Jammer
namespace FxNrfAckF    { void setup(); void loop(); void exit(); }  // ACK Flood
namespace FxNrfColl    { void setup(); void loop(); void exit(); }  // Collision Flood
namespace FxNrfRetx    { void setup(); void loop(); void exit(); }  // Retransmit Storm

// ───────── IR ─────────
namespace FxIrAnalyze { void setup(); void loop(); void exit(); }  // protocol analyzer
namespace FxIrBrute   { void setup(); void loop(); void exit(); }  // power-code flood
namespace FxAcRemote  { void setup(); void loop(); void exit(); }  // Coolix A/C remote

// ───────── Tools ─────────
namespace IButton  { void setup(); void loop(); void exit(); }     // 1-Wire iButton reader
namespace MacroRun { void setup(); void loop(); void exit(); }     // SD IR/timing macro engine

#endif  // FX_H
