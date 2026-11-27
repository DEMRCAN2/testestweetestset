#include "shared.h"
#include "SettingsStore.h"

// Full-palette Main Themes. Order defines the index stored in settings().mainTheme.
// Fields: name, bg, fg(panel), text, line, lable(status-bar bg), ok, ble, dim.
static const MainThemePreset kMainThemes[] = {
  { "Violet",   0x18A5, 0x2948, 0xE71E, 0x41CA, 0x20E6, 0x8674, 0x957D, 0xA4B7, 0xBC1C },
  { "Midnight", 0x08A5, 0x2148, 0xE73E, 0x31EC, 0x10E6, 0x7E14, 0x855E, 0x8CD7, 0x7D3E },
  { "Ocean",    0x0905, 0x19A7, 0xDF7E, 0x2A2A, 0x0926, 0x6E98, 0x6E7B, 0x8556, 0x567A },
  { "Forest",   0x1103, 0x19C5, 0xDF7B, 0x2A46, 0x1143, 0x96B1, 0x95F9, 0x9572, 0x86B1 },
  { "Slate",    0x2105, 0x31C8, 0xE73D, 0x4A6B, 0x2946, 0x8E54, 0xA5BA, 0xA556, 0xADB9 },
  { "Nord",     0x2146, 0x31E9, 0xE75E, 0x4AAC, 0x1926, 0x9675, 0x8E1D, 0xA577, 0x961D },
  { "Rose",     0x28C4, 0x3946, 0xF71D, 0x51C9, 0x20A3, 0xA674, 0xCD18, 0xBCD5, 0xEC77 },
  { "Ember",    0x28C2, 0x4164, 0xF73B, 0x51E6, 0x20A2, 0xAE50, 0xAD32, 0xBD12, 0xF4AB },
  { "Mocha",    0x20E2, 0x3984, 0xEF3A, 0x5206, 0x20C2, 0xBE0F, 0xAD52, 0xBD52, 0xE5AF },
  { "Amoled",   0x0000, 0x10A3, 0xE71D, 0x2946, 0x0841, 0x7E94, 0x8D5E, 0x8C74, 0xBBDD },
  { "Matrix",   0x0080, 0x0941, 0x47E7, 0x1B03, 0x00C1, 0x2F45, 0x5F2F, 0x3D08, 0x2FE5 },
  { "Classic",  0x20E4, 0x3166, 0xFFFF, 0x8410, 0x4208, 0xB721, 0x07FF, 0x8430, 0xFBE4 },
  { "Light",    0xF7BF, 0xE73D, 0x10A3, 0xAD76, 0xCE9A, 0x350C, 0x2B3A, 0x6B8F, 0x92DA },
};
static const uint8_t kMainThemeCount = sizeof(kMainThemes) / sizeof(kMainThemes[0]);

uint8_t mainThemeCount() { return kMainThemeCount; }

uint8_t mainThemeClamp(uint8_t idx) {
  return (idx >= kMainThemeCount) ? 0 : idx;
}

const char* mainThemeName(uint8_t idx) {
  return kMainThemes[mainThemeClamp(idx)].name;
}

const MainThemePreset& mainThemePreset(uint8_t idx) {
  return kMainThemes[mainThemeClamp(idx)];
}

UiPalette UI = { BG_Dark, FG_Dark, ICON_Dark, TEXT_Dark, 0x3166,
                 LINE_Dark, L_Dark, 0xFBE4, GREEN, 0x07FF, 0x8410 };

uint16_t uiUniversalColor() {
  return UI.warn;
}

// The Theme (Dark/Light) argument is kept for call-site compatibility but the
// structural colours now come from the selected Main Theme preset; the accent
// (icon/warn/highlight) stays the user-chosen accent colour.
void applyThemeToPalette(Theme /*t*/) {
  const MainThemePreset& p = mainThemePreset(settings().mainTheme);
  // accent index 0 = "Auto" -> use the theme's own accent; otherwise user override.
  const uint16_t universal = (settings().accentColor == 0)
                               ? p.accent
                               : accentColor565(settings().accentColor);

  UI.bg     = p.bg;
  UI.fg     = p.fg;
  UI.text   = p.text;
  UI.line   = p.line;
  UI.lable  = p.lable;
  UI.ok     = p.ok;
  UI.ble    = p.ble;
  UI.dim    = p.dim;

  UI.icon   = universal;
  UI.warn   = universal;
  UI.accent = UI_ACCENT;
}
