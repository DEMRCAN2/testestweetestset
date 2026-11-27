#pragma once

#include <stdint.h>

/** PN532-based RFID/NFC (ported from NullTag-style flows). Install "Adafruit PN532". */
namespace RfidNfc {

/** Probe PN532 on SPI (shared bus). On failure, remounts SD; on success, hands SPI to SD pins until session exit. */
bool begin();

/** True after successful begin(). */
bool hardwareOk();

/** Clear cached clone source (optional). */
void resetCloneBuffer();

/** Clear session-retry flag before entering a feature loop. */
void clearSessionRetry();

/** @return true once if user pressed Ready on a failure result screen. */
bool consumeSessionRetry();

void sessionCardReader();
void sessionClone();
void sessionErase();
void sessionDump();
void sessionDecodeAccess();
void sessionJamReader();
void sessionDisruptEmulate();
void sessionTagDisrupt();

// Page-2 NFC tools (DEMRCAN2):
void sessionKeyCheck();   // MIFARE Classic key dictionary attack (key A)
void sessionNdefRead();   // read + decode first NDEF Text/URI record (NTAG/Ultralight)
void sessionTagInfo();    // identify tag technology / UID / rough capacity (read-only)
void sessionEmulate();    // emulate an NDEF (Type-4) tag serving a URL
void sessionUidWrite();   // copy a 4-byte UID onto a magic/gen1a card
void sessionDumpRestore();// load a saved /dumps/*.bin and write it back to a magic Classic card
void sessionNdefWrite();  // write a URL/Text NDEF record to a blank NTAG/Ultralight tag
void sessionEmvRead();    // read an EMV bank card's public data (PAN / expiry) read-only
void sessionFullClone();  // crack keys, read all sectors, write them to a magic card in one flow

} // namespace RfidNfc
