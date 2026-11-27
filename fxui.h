#ifndef FXUI_H
#define FXUI_H

#include <Arduino.h>

// Shared "native-style" UI helpers for the extra attack/analysis features.
// Identical look to signalhunter.cpp / handshake.cpp: 20px status bar, HLine at
// y19, top bar with go_back icon, font1 everywhere, down-scrolling green terminal,
// same footer nav cards.
namespace Fx {

// header: clears content, status bar, HLine, top bar (go_back + optional undo),
// prints title at (6,44) in `col`.
void header(const char* title, bool rescan, uint16_t col);

// footer nav cards (L, Down, Center, Up, R) — pass nullptr to leave a slot blank.
void nav(const char* l, const char* d, const char* c, const char* u, const char* r);

// usable content bottom Y (respects the touch nav bar).
int  bottom();

// down-scrolling green terminal (same ring pattern as the WiFi attack terminals).
void termReset(int topY);          // set the terminal's first row Y and clear state
void termLine(const char* t, uint16_t col);   // append (clips to width + scrolls down)
void termLine(const String& t, uint16_t col);

// small helpers
void centerText(const char* s, int y, uint16_t col);
void leftText(const char* s, int y, uint16_t col);   // left-aligned at x=5

// boxed section (rounded rect) with a small title notch on the top border
void panel(const char* title, int x, int y, int w, int h, uint16_t col);
// two-column status row inside a panel: key at x=14, value at x=120
void kv(const char* key, const char* val, int y, uint16_t keyCol, uint16_t valCol);

}  // namespace Fx

#endif  // FXUI_H
