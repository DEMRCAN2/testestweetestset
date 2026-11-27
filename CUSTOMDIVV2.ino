#include <Arduino.h>
#include <PCF8574.h>
#include <TFT_eSPI.h>
#include <Wire.h>
#include "SettingsStore.h"
#include "Touchscreen.h"
#include "config.h"
#include "ducky.h"
#include "remote.h"
#include "icon.h"
#include "ir.h"
#include "gps.h"
#include "rfid.h"
#include "shared.h"
#include "utils.h"
#include "fx.h"

#if !BOARD_HAS_ESP32S3
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#endif

TFT_eSPI tft = TFT_eSPI();

PCF8574 pcf(PCF8574_I2C_ADDR);

void setBrightness(uint8_t value) {
  ledcWrite(PWM_CHANNEL, value);
}

bool feature_exit_requested = false;

// Plain theme-background clear (hex mesh removed).
static void drawBackdrop() {
  tft.fillScreen(UI_BG);
}

const int NUM_MENU_ITEMS = 8;
const char *menu_items[NUM_MENU_ITEMS] = {
    "WiFi",
    "2.4GHz",
    "Other",
    "Settings",
    "Bluetooth",
    "SubGHz",
    "Tools",
    "RESET"};

const unsigned char *bitmap_icons[NUM_MENU_ITEMS] = {
    bitmap_icon_wifi,
    bitmap_icon_jammer,
    bitmap_icon_punisher,
    bitmap_icon_setting,
    bitmap_icon_spoofer,
    bitmap_icon_analyzer,
    bitmap_icon_stat,
    bitmap_icon_power};

int current_menu_index = 0;
bool is_main_menu = false;

const int NUM_SUBMENU_ITEMS = 12;
const char *submenu_items[NUM_SUBMENU_ITEMS] = {
    "Packet Monitor",
    "Beacon Spammer",
    "WiFi Deauther",
    "Probe Request Flood",
    "Deauth Detector",
    "WiFi Scanner",
    "Evil Twin",
    "Hidden SSID Revealer",
    "WPS Scanner",
    "ARP Scanner",
    "Karma Attack",
    "Back to Main Menu"};

// WiFi submenu is split across two pages (features after Hidden SSID on page 2).
// Bottom row: icon | Main Menu                 Next/Prev Page | icon
static constexpr int WIFI_PAGE0_FEATURES = 8;
static constexpr int WIFI_PAGE1_FEATURES = 8;
static constexpr int WIFI_PAGE2_FEATURES = 4;
static int wifi_submenu_page = 0;

const char *wifi_page0_items[WIFI_PAGE0_FEATURES] = {
    "Packet Monitor",
    "Beacon Spammer",
    "WiFi Deauther",
    "Probe Request Flood",
    "Deauth Detector",
    "WiFi Scanner",
    "Evil Twin",
    "Hidden SSID Revealer"};

const char *wifi_page1_items[WIFI_PAGE1_FEATURES] = {
    "WPS Scanner",
    "ARP Scanner",
    "Karma Attack",
    "Handshake",
    "Sig Hunter",
    "Probe Logger",
    "Target Deauth",
    "Deauth Shield"};

const char *wifi_page2_items[WIFI_PAGE2_FEATURES] = {
    "WPA Dict",
    "LAN Poison",
    "Pineapple Detect",
    "MAC Random"};

// Bluetooth submenu uses the same paged footer layout as WiFi.
static constexpr int BT_PAGE0_FEATURES = 8;
static constexpr int BT_PAGE1_FEATURES = 3;
static int bluetooth_submenu_page = 0;

const char *bluetooth_page0_items[BT_PAGE0_FEATURES] = {
    "BLE Jammer",
    "BLE Spam",
    "Sour Apple",
    "AirTag Spoofer",
    "AirTag Sniffer",
    "Sniffer",
    "BLE Scanner",
    "BLE Rubber Ducky"};

const char *bluetooth_page1_items[BT_PAGE1_FEATURES] = {
    "Skimmer Detect",
    "GATT Explorer",
    "BLE Conn Flood"};

static FeatureUI::Button s_pagedFooterBtns[2];
static int s_pagedFooterFocus = -1;  // 0=back, 1=page btn, -1=none

// 2.4GHz / NRF — paged submenu (WiFi/BLE-style). Every "Extra" tool is now its
// own entry; what fits on page 1 stays, the rest go to page 2.
static constexpr int NRF_PAGE0_FEATURES = 8;
static constexpr int NRF_PAGE1_FEATURES = 8;
static constexpr int NRF_PAGE2_FEATURES = 6;
static int nrf_submenu_page = 0;
const char *nrf_page0_items[NRF_PAGE0_FEATURES] = {
    "Scanner",
    "Proto Kill",
    "ESB Sniffer",
    "ESB Replay",
    "MouseJack Scan",
    "MouseJack Inject",
    "2.4GHz Waterfall",
    "KeySniffer"};
const char *nrf_page1_items[NRF_PAGE1_FEATURES] = {
    "Unifying Inject",
    "Drone Takeover",
    "Promiscuous Sniff",
    "Ping Flood",
    "Protocol Fuzzer",
    "Follow Jammer",
    "ACK Flood",
    "Collision Flood"};
const char *nrf_page2_items[NRF_PAGE2_FEATURES] = {
    "Retransmit Storm",
    "Mass Mousejack",
    "Dongle Hijack",
    "ESB MITM",
    "Keyboard Decode",
    "Rolling Replay"};

// SubGHz — paged submenu. Page 2 carries the promoted Extra tools plus the new
// Flipper .sub player, KeeLoq analyzer and RCSwitch decoder.
static constexpr int SUBGHZ_PAGE0_FEATURES = 8;
static constexpr int SUBGHZ_PAGE1_FEATURES = 8;
static int subghz_submenu_page = 0;
const char *subghz_page0_items[SUBGHZ_PAGE0_FEATURES] = {
    "Replay Attack",
    "SubGHz Jammer",
    "De Bruijn / Brute",
    "Jamming Detector",
    "Saved Profile",
    "TPMS Decoder",
    "Frequency Analyzer",
    "OOK Decoder"};
const char *subghz_page1_items[SUBGHZ_PAGE1_FEATURES] = {
    "RollJam",
    "SubGHz Waterfall",
    "Bit-flip Brute",
    "Flipper .sub",
    "KeeLoq Decoder",
    "RCSwitch Decoder",
    "RAW Cap/Replay",
    "Tesla Charge Port"};

const int rfid_page2_NUM = 1;
const char *rfid_page2_items[rfid_page2_NUM] = {
    "Full Clone"};

const int tools_NUM_SUBMENU_ITEMS = 6;
const char *tools_submenu_items[tools_NUM_SUBMENU_ITEMS] = {
    "Update Firmware",
    "Touch Calibrate",
    "SD File Manager",
    "iButton",
    "Macro Engine",
    "Back to Main Menu"};

static constexpr uint8_t OTHER_LAYER_HOME = 0;
static constexpr uint8_t OTHER_LAYER_IR   = 1;
static constexpr uint8_t OTHER_LAYER_RFID = 2;
static constexpr uint8_t OTHER_LAYER_GPS  = 3;

const int other_NUM_SUBMENU_ITEMS = 4;
static constexpr int OTHER_GRID_COLS = 2;
const char *other_submenu_items[other_NUM_SUBMENU_ITEMS] = {
    "IR Remote",
    "RFID/NFC",
    "BadUSB",
    "Main Menu"};

// RFID/NFC — two pages on the shared paged footer (Next/Prev). Page 0 holds the
// original tools; page 1 holds the new PN532 tools. (legacy note mentioned "More NFC >>")
// entry; page 1 holds the new PN532 tools + a "<< Page 1" entry. Each page's
// LAST item is always "Back to Main Menu" (the generic renderer treats the last
// entry as Back).
static int rfid_page = 0;
const int rfid_page0_NUM = 8;
const char *rfid_page0_items[rfid_page0_NUM] = {
    "Card Reader",
    "Card Clone",
    "Erase",
    "Dump",
    "Decode Access",
    "Jam Reader",
    "Tag Disrupt",
    "Disrupt Emulate"};
const int rfid_page1_NUM = 8;
const char *rfid_page1_items[rfid_page1_NUM] = {
    "Key Check",
    "NDEF Read",
    "Tag Info",
    "NFC Emulate",
    "UID Write",
    "Dump Restore",
    "NDEF Write",
    "EMV Reader"};

const int gps_NUM_SUBMENU_ITEMS = 3;
const char *gps_submenu_items[gps_NUM_SUBMENU_ITEMS] = {
    "WEDONTLIKEGPS",
    "WEHATEGPSMODULE",
    "GOBACKLILBRO"};

const int ir_NUM_SUBMENU_ITEMS = 8;
const char *ir_submenu_items[ir_NUM_SUBMENU_ITEMS] = {
    "Record",
    "Saved Profile",
    "Universal Controller",
    "TV-B-Gone",
    "IR Analyzer",
    "IR Power Brute",
    "AC Remote",
    "Back to Main Menu"};

const int about_NUM_SUBMENU_ITEMS = 1;
const char *about_submenu_items[about_NUM_SUBMENU_ITEMS] = {
    "Back to Main Menu"};

const int setting_NUM_SUBMENU_ITEMS = 1;
const char *setting_submenu_items[setting_NUM_SUBMENU_ITEMS] = {
    "Back to Main Menu"};

int current_submenu_index = 0;
bool in_sub_menu = false;
int last_submenu_index = -1;
bool submenu_initialized = false;
uint8_t other_layer = OTHER_LAYER_HOME;
int last_other_menu_index = -1;
bool other_menu_grid_initialized = false;

const char **active_submenu_items = nullptr;
int active_submenu_size = 0;

const unsigned char *wifi_submenu_icons[NUM_SUBMENU_ITEMS] = {
    bitmap_icon_wifi,
    bitmap_icon_antenna,
    bitmap_icon_wifi_jammer,
    bitmap_icon_Skull_3,
    bitmap_icon_eye2,
    bitmap_icon_jammer,
    bitmap_icon_bash,
    bitmap_icon_eye_blind,
    bitmap_icon_key,
    bitmap_icon_list,
    bitmap_icon_devil,
    bitmap_icon_go_back
};

const unsigned char *wifi_page0_icons[WIFI_PAGE0_FEATURES] = {
    bitmap_icon_wifi,
    bitmap_icon_antenna,
    bitmap_icon_wifi_jammer,
    bitmap_icon_Skull_3,
    bitmap_icon_eye2,
    bitmap_icon_jammer,
    bitmap_icon_bash,
    bitmap_icon_eye_blind
};

const unsigned char *wifi_page1_icons[WIFI_PAGE1_FEATURES] = {
    bitmap_icon_key,
    bitmap_icon_list,
    bitmap_icon_devil,
    bitmap_icon_satellite,
    bitmap_icon_eye,
    bitmap_icon_magnifying_glass,
    bitmap_icon_wifi_jammer,
    bitmap_icon_eye2
};

const unsigned char *wifi_page2_icons[WIFI_PAGE2_FEATURES] = {
    bitmap_icon_key,
    bitmap_icon_devil,
    bitmap_icon_magnifying_glass,
    bitmap_icon_recycle
};

const unsigned char *bluetooth_page0_icons[BT_PAGE0_FEATURES] = {
    bitmap_icon_ble_jammer,
    bitmap_icon_spoofer,
    bitmap_icon_apple,
    bitmap_icon_tags,
    bitmap_icon_magnifying_glass,
    bitmap_icon_analyzer,
    bitmap_icon_graph,
    bitmap_icon_rubber_ducky
};

const unsigned char *bluetooth_page1_icons[BT_PAGE1_FEATURES] = {
    bitmap_icon_Wireless_4,
    bitmap_icon_ble,
    bitmap_icon_kill
};

const unsigned char *nrf_page0_icons[NRF_PAGE0_FEATURES] = {
    bitmap_icon_scanner,
    bitmap_icon_kill,
    bitmap_icon_eye2,
    bitmap_icon_recycle,
    bitmap_icon_magnifying_glass,
    bitmap_icon_flash,
    bitmap_icon_window_oscillograph,
    bitmap_icon_key
};
const unsigned char *nrf_page1_icons[NRF_PAGE1_FEATURES] = {
    bitmap_icon_Keyboard_Wireless,
    bitmap_icon_satellite_dish,
    bitmap_icon_eye2,
    bitmap_icon_flash,
    bitmap_icon_random,
    bitmap_icon_wifi_jammer,
    bitmap_icon_signal,
    bitmap_icon_kill
};
const unsigned char *nrf_page2_icons[NRF_PAGE2_FEATURES] = {
    bitmap_icon_recycle,
    bitmap_icon_Keyboard_Wireless,
    bitmap_icon_devil,
    bitmap_icon_follow,
    bitmap_icon_key,
    bitmap_icon_dot_matrix
};

const unsigned char *subghz_page0_icons[SUBGHZ_PAGE0_FEATURES] = {
    bitmap_icon_antenna,
    bitmap_icon_no_signal,
    bitmap_icon_graph_self_loop,
    bitmap_icon_Voice_Id,
    bitmap_icon_list,
    bitmap_icon_temp,
    bitmap_icon_analyzer,
    bitmap_icon_signal
};
const unsigned char *subghz_page1_icons[SUBGHZ_PAGE1_FEATURES] = {
    bitmap_icon_recycle,
    bitmap_icon_window_oscillograph,
    bitmap_icon_random,
    bitmap_icon_sdcard,
    bitmap_icon_lock_open,
    bitmap_icon_remote_control,
    bitmap_icon_dot_matrix,
    bitmap_icon_flash
};

const unsigned char *tools_submenu_icons[tools_NUM_SUBMENU_ITEMS] = {
    bitmap_icon_follow,
    bitmap_icon_undo,
    bitmap_icon_sdcard,
    bitmap_icon_key,
    bitmap_icon_list,
    bitmap_icon_go_back
};

const unsigned char *other_submenu_icons[other_NUM_SUBMENU_ITEMS] = {
    bitmap_icon_led,
    bitmap_icon_rfid_chip,
    bitmap_icon_Flash_Drive,
    bitmap_icon_go_back
};

const unsigned char *rfid_page0_icons[rfid_page0_NUM] = {
    bitmap_icon_magnifying_glass,
    bitmap_icon_follow,
    bitmap_icon_recycle,
    bitmap_icon_dot_matrix,
    bitmap_icon_key,
    bitmap_icon_kill,
    bitmap_icon_flash,
    bitmap_icon_devil
};
const unsigned char *rfid_page1_icons[rfid_page1_NUM] = {
    bitmap_icon_key,
    bitmap_icon_dot_matrix,
    bitmap_icon_magnifying_glass,
    bitmap_icon_devil,
    bitmap_icon_follow,
    bitmap_icon_recycle,
    bitmap_icon_key,
    bitmap_icon_magnifying_glass
};

const unsigned char *rfid_page2_icons[rfid_page2_NUM] = {
    bitmap_icon_recycle
};

//const unsigned char *gps_submenu_icons[gps_NUM_SUBMENU_ITEMS] = {
 //   bitmap_icon_satellite,
  //////};

const unsigned char *ir_submenu_icons[ir_NUM_SUBMENU_ITEMS] = {
    bitmap_icon_led,
    bitmap_icon_list,
    bitmap_icon_remote_control,
    bitmap_icon_power,
    bitmap_icon_analyzer,
    bitmap_icon_flash,
    bitmap_icon_temp,
    bitmap_icon_go_back
};

const unsigned char *about_submenu_icons[about_NUM_SUBMENU_ITEMS] = {
    bitmap_icon_go_back
};

const unsigned char *setting_submenu_icons[setting_NUM_SUBMENU_ITEMS] = {
    bitmap_icon_go_back
};

const unsigned char **active_submenu_icons = nullptr;

static int wifiFeatureCount() {
    return (wifi_submenu_page == 0) ? WIFI_PAGE0_FEATURES
         : (wifi_submenu_page == 1) ? WIFI_PAGE1_FEATURES
                                    : WIFI_PAGE2_FEATURES;
}

static int bluetoothFeatureCount() {
    return (bluetooth_submenu_page == 0) ? BT_PAGE0_FEATURES : BT_PAGE1_FEATURES;
}

static int nrfFeatureCount() {
    return (nrf_submenu_page == 0) ? NRF_PAGE0_FEATURES
         : (nrf_submenu_page == 1) ? NRF_PAGE1_FEATURES
                                   : NRF_PAGE2_FEATURES;
}

static int subghzFeatureCount() {
    return (subghz_submenu_page == 0) ? SUBGHZ_PAGE0_FEATURES : SUBGHZ_PAGE1_FEATURES;
}

static int rfidFeatureCount() {
    return (rfid_page == 0) ? rfid_page0_NUM : (rfid_page == 1) ? rfid_page1_NUM : rfid_page2_NUM;
}

// The RFID/NFC list (a sublayer of the Other menu) now rides the same paged
// footer engine as WiFi/BLE, so its page switch is a footer "Next" button.
static bool rfidIsPaged() {
    return current_menu_index == 2 && other_layer == OTHER_LAYER_RFID;
}

static int pagedFeatureCount() {
    if (rfidIsPaged()) return rfidFeatureCount();
    switch (current_menu_index) {
        case 1: return nrfFeatureCount();
        case 4: return bluetoothFeatureCount();
        case 5: return subghzFeatureCount();
        default: return wifiFeatureCount();   // 0
    }
}

static int* pagedSubmenuPage() {
    if (rfidIsPaged()) return &rfid_page;
    switch (current_menu_index) {
        case 1: return &nrf_submenu_page;
        case 4: return &bluetooth_submenu_page;
        case 5: return &subghz_submenu_page;
        default: return &wifi_submenu_page;   // 0
    }
}

// Multi-page footer. Left slot = Main Menu (page 0) or Prev Page (later pages);
// right slot = Next Page, shown only when a next page exists. So:
//   first page : [Main Menu][Next Page]
//   middle page: [Prev Page][Next Page]
//   last page  : [Prev Page]            (prev only)
static int pagedPageCount() {
    if (rfidIsPaged()) return 3;   // RFID/NFC: 3 pages
    switch (current_menu_index) {
        case 0: return 3;   // WiFi: 3 pages
        case 1: return 3;   // 2.4GHz / NRF: 3 pages
        default: return 2;  // BLE / SubGHz
    }
}

static bool pagedOnFirstPage() { return *pagedSubmenuPage() == 0; }
static bool pagedHasNextPage()  { return *pagedSubmenuPage() < pagedPageCount() - 1; }

// Left button is always present; the right (Next) button only when not last page.
static int pagedFooterBtnCount() { return pagedHasNextPage() ? 2 : 1; }
static int pagedLeftBtnIndex()   { return pagedFeatureCount(); }
static int pagedRightBtnIndex()  { return pagedFeatureCount() + 1; }

static int pagedNavRowY() {
    return tft.height() - 30;
}

static const char* pagedLeftLabel() {
    return pagedOnFirstPage() ? "Main Menu" : "Prev Page";
}
static const unsigned char* pagedLeftIcon() {
    return pagedOnFirstPage() ? bitmap_icon_go_back : bitmap_icon_navigate_left;
}

static void layoutPagedFooterButtons() {
    const int y = pagedNavRowY();
    const int mid = tft.width() / 2;
    s_pagedFooterBtns[0] = {
        0, (int16_t)y, (int16_t)mid, 28,
        pagedLeftLabel(), FeatureUI::ButtonStyle::Secondary, false};
    if (pagedHasNextPage()) {
        s_pagedFooterBtns[1] = {
            (int16_t)mid, (int16_t)y, (int16_t)(tft.width() - mid), 28,
            "Next Page", FeatureUI::ButtonStyle::Secondary, false};
    } else {
        s_pagedFooterBtns[1] = {0, 0, 0, 0, "", FeatureUI::ButtonStyle::Secondary, false};
    }
}

static void drawPagedFooterButtons() {
    layoutPagedFooterButtons();
    const int y = pagedNavRowY();
    const int rowH = 28;
    const int iconSize = 16;
    const int mid = tft.width() / 2;
    tft.fillRect(0, y, tft.width(), rowH, UI_BG);

    tft.setTextDatum(TL_DATUM);
    tft.setTextFont(2);
    tft.setTextSize(1);
    // Font 2 is ~16px; center icon + text on the same midline within the row.
    const int textH = 16;
    const int iconY = y + (rowH - iconSize) / 2;
    const int textY = y + (rowH - textH) / 2;

    // Left: Main Menu (page 0) or Prev Page — highlighted when focused.
    {
        const bool sel = (s_pagedFooterFocus == 0);
        if (sel) {
            tft.fillRect(0, y, mid, rowH, UI_ICON);
            tft.fillRect(0, y, 4, rowH, UI_ACCENT);
        }
        const uint16_t bgC  = sel ? UI_ICON : UI_BG;
        const uint16_t fgC  = sel ? UI_BG   : UI_TEXT;
        tft.setTextColor(fgC, bgC);
        tft.drawBitmap(10, iconY, pagedLeftIcon(), iconSize, iconSize, fgC);
        tft.setCursor(30, textY);
        tft.print(pagedLeftLabel());
    }

    // Right: Next Page — only when a next page exists; highlighted when focused.
    if (pagedHasNextPage()) {
        const bool sel = (s_pagedFooterFocus == 1);
        if (sel) {
            tft.fillRect(mid, y, tft.width() - mid, rowH, UI_ICON);
            tft.fillRect(tft.width() - 4, y, 4, rowH, UI_ACCENT);
        }
        const uint16_t bgC  = sel ? UI_ICON : UI_BG;
        const uint16_t fgC  = sel ? UI_BG   : UI_TEXT;
        const char* label = "Next Page";
        const int gap = 4;
        const int textW = tft.textWidth(label);
        // Right-aligned group: [label][gap][icon] — same vertical midline.
        const int iconX = tft.width() - 10 - iconSize;
        const int textX = iconX - gap - textW;
        tft.setTextColor(fgC, bgC);
        tft.setCursor(textX, textY);
        tft.print(label);
        tft.drawBitmap(iconX, iconY, bitmap_icon_navigate_right, iconSize, iconSize, fgC);
    }
}

static void applyWifiSubmenuPage() {
    if (wifi_submenu_page == 0) {
        active_submenu_items = wifi_page0_items;
        active_submenu_icons = wifi_page0_icons;
    } else if (wifi_submenu_page == 1) {
        active_submenu_items = wifi_page1_items;
        active_submenu_icons = wifi_page1_icons;
    } else {
        active_submenu_items = wifi_page2_items;
        active_submenu_icons = wifi_page2_icons;
    }
    active_submenu_size = wifiFeatureCount() + pagedFooterBtnCount();
    if (current_submenu_index >= active_submenu_size) {
        current_submenu_index = 0;
    }
    s_pagedFooterFocus = -1;
    last_submenu_index = -1;
    submenu_initialized = false;
}

static void applyBluetoothSubmenuPage() {
    if (bluetooth_submenu_page == 0) {
        active_submenu_items = bluetooth_page0_items;
        active_submenu_icons = bluetooth_page0_icons;
    } else {
        active_submenu_items = bluetooth_page1_items;
        active_submenu_icons = bluetooth_page1_icons;
    }
    active_submenu_size = bluetoothFeatureCount() + pagedFooterBtnCount();
    if (current_submenu_index >= active_submenu_size) {
        current_submenu_index = 0;
    }
    s_pagedFooterFocus = -1;
    last_submenu_index = -1;
    submenu_initialized = false;
}

static void applyNrfSubmenuPage() {
    if (nrf_submenu_page == 0) {
        active_submenu_items = nrf_page0_items;
        active_submenu_icons = nrf_page0_icons;
    } else if (nrf_submenu_page == 1) {
        active_submenu_items = nrf_page1_items;
        active_submenu_icons = nrf_page1_icons;
    } else {
        active_submenu_items = nrf_page2_items;
        active_submenu_icons = nrf_page2_icons;
    }
    active_submenu_size = nrfFeatureCount() + pagedFooterBtnCount();
    if (current_submenu_index >= active_submenu_size) {
        current_submenu_index = 0;
    }
    s_pagedFooterFocus = -1;
    last_submenu_index = -1;
    submenu_initialized = false;
}

static void applySubghzSubmenuPage() {
    if (subghz_submenu_page == 0) {
        active_submenu_items = subghz_page0_items;
        active_submenu_icons = subghz_page0_icons;
    } else {
        active_submenu_items = subghz_page1_items;
        active_submenu_icons = subghz_page1_icons;
    }
    active_submenu_size = subghzFeatureCount() + pagedFooterBtnCount();
    if (current_submenu_index >= active_submenu_size) {
        current_submenu_index = 0;
    }
    s_pagedFooterFocus = -1;
    last_submenu_index = -1;
    submenu_initialized = false;
}

static void applyRfidSubmenuPage() {
    if (rfid_page == 0) {
        active_submenu_items = rfid_page0_items;
        active_submenu_icons = rfid_page0_icons;
    } else if (rfid_page == 1) {
        active_submenu_items = rfid_page1_items;
        active_submenu_icons = rfid_page1_icons;
    } else {
        active_submenu_items = rfid_page2_items;
        active_submenu_icons = rfid_page2_icons;
    }
    active_submenu_size = rfidFeatureCount() + pagedFooterBtnCount();
    if (current_submenu_index >= active_submenu_size) {
        current_submenu_index = 0;
    }
    s_pagedFooterFocus = -1;
    last_submenu_index = -1;
    submenu_initialized = false;
}

void updateActiveSubmenu() {
    switch (current_menu_index) {
        case 0:
            wifi_submenu_page = 0;
            current_submenu_index = 0;
            applyWifiSubmenuPage();
            break;
        case 1:
            nrf_submenu_page = 0;
            current_submenu_index = 0;
            applyNrfSubmenuPage();
            break;
        case 2:
            if (other_layer == OTHER_LAYER_HOME) {
                active_submenu_items = other_submenu_items;
                active_submenu_size = other_NUM_SUBMENU_ITEMS;
                active_submenu_icons = other_submenu_icons;
            } else if (other_layer == OTHER_LAYER_IR) {
                active_submenu_items = ir_submenu_items;
                active_submenu_size = ir_NUM_SUBMENU_ITEMS;
                active_submenu_icons = ir_submenu_icons;
            } else if (other_layer == OTHER_LAYER_RFID) {
                rfid_page = 0;
                current_submenu_index = 0;
                applyRfidSubmenuPage();
            } else if (other_layer == OTHER_LAYER_GPS) {
                active_submenu_items = gps_submenu_items;
                active_submenu_size = gps_NUM_SUBMENU_ITEMS;
               // active_submenu_icons = gps_submenu_icons;
            } else {
                active_submenu_items = other_submenu_items;
                active_submenu_size = other_NUM_SUBMENU_ITEMS;
                active_submenu_icons = other_submenu_icons;
            }
            break;
        case 3:
            active_submenu_items = nullptr;
            active_submenu_size = 0;
            active_submenu_icons = nullptr;
            break;
        case 4:
            bluetooth_submenu_page = 0;
            current_submenu_index = 0;
            applyBluetoothSubmenuPage();
            break;
        case 5:
            subghz_submenu_page = 0;
            current_submenu_index = 0;
            applySubghzSubmenuPage();
            break;
        case 6:
            active_submenu_items = tools_submenu_items;
            active_submenu_size = tools_NUM_SUBMENU_ITEMS;
            active_submenu_icons = tools_submenu_icons;
            break;
        case 7:
            active_submenu_items = nullptr;
            active_submenu_size = 0;
            active_submenu_icons = nullptr;
            break;

        default:
            active_submenu_items = nullptr;
            active_submenu_size = 0;
            active_submenu_icons = nullptr;
            break;
    }
}

static bool touchButtonInputEnabled = false;
static bool touchButtonCueDrawn = false;
static bool s_touchNavLabelsConfigured = false;
static bool s_touchNavHeld[5] = {false, false, false, false, false};
#if HAS_PCF8574_BUTTONS
static bool s_pcfButtonLastState[8] = {true, true, true, true, true, true, true, true};
#endif
static FeatureUI::Button s_touchNavBtns[5];
static const char* s_touchNavLabels[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
static constexpr int16_t TOUCH_NAV_BAR_H = (FeatureUI::FOOTER_H * 4) / 5;  // 20% shorter than footer

static int touchNavPinForIndex(int idx) {
  switch (idx) {
    case 0: return BTN_LEFT;
    case 1: return BTN_DOWN;
    case 2: return BTN_SELECT;
    case 3: return BTN_UP;
    case 4: return BTN_RIGHT;
    default: return -1;
  }
}

void setTouchButtonInputEnabled(bool enabled) {
  if (touchButtonInputEnabled != enabled) {
    touchButtonCueDrawn = false;
    if (!enabled) {
      for (int i = 0; i < 5; ++i) {
        s_touchNavLabels[i] = nullptr;
      }
      s_touchNavLabelsConfigured = false;
      for (int i = 0; i < 5; ++i) {
        s_touchNavHeld[i] = false;
      }
    }
  }
  touchButtonInputEnabled = enabled;
#if TOUCH_BUTTON_CUE_ENABLED
  if (enabled && feature_active) {
    drawTouchNavBar();
    touchButtonCueDrawn = true;
  }
#endif
}

bool featureHasTouchNavBar() {
#if TOUCH_BUTTON_CUE_ENABLED
  return touchButtonInputEnabled && feature_active;
#else
  return false;
#endif
}

void setTouchNavLabels(const char* left, const char* down, const char* center,
                       const char* up, const char* right) {
  s_touchNavLabels[0] = left;
  s_touchNavLabels[1] = down;
  s_touchNavLabels[2] = center;
  s_touchNavLabels[3] = up;
  s_touchNavLabels[4] = right;
  s_touchNavLabelsConfigured = true;
  invalidateTouchButtonCue();
}

void invalidateTouchButtonCue() {
  touchButtonCueDrawn = false;
}

void resetTouchNavHeldState() {
  for (int i = 0; i < 5; ++i) {
    s_touchNavHeld[i] = false;
  }
}

void redrawTouchButtonBar() {
  invalidateTouchButtonCue();
  drawTouchButtonCue();
}

static void layoutTouchNavBtns() {
  const int barY = tft.height() - TOUCH_NAV_BAR_H;
  const int barH = TOUCH_NAV_BAR_H;
  const int totalW = tft.width();
  const int cellW = totalW / 5;

  for (int i = 0; i < 5; ++i) {
    const int x = i * cellW;
    const int w = (i == 4) ? (totalW - x) : cellW;
    s_touchNavBtns[i] = {
      (int16_t)x, (int16_t)barY, (int16_t)w, (int16_t)barH,
      nullptr, FeatureUI::ButtonStyle::Secondary, false};
  }
}

static String fitTouchNavLabel(const char* label, int maxWidth) {
  if (!label || !label[0]) {
    return String();
  }
  String out = label;
  if (tft.textWidth(out) <= maxWidth) {
    return out;
  }
  while (out.length() > 1 && tft.textWidth(out + "...") > maxWidth) {
    out.remove(out.length() - 1);
  }
  return out + "...";
}

static void drawTouchNavBar() {
  static const unsigned char* kIcons[5] = {
    bitmap_icon_LEFT,
    bitmap_icon_DOWN,
    bitmap_icon_go_back,
    bitmap_icon_UP,
    bitmap_icon_RIGHT,
  };
  constexpr int kIconSize = 16;

  const int barY = tft.height() - TOUCH_NAV_BAR_H;
  const int barH = TOUCH_NAV_BAR_H;
  const int barW = tft.width();

  layoutTouchNavBtns();

  tft.fillRect(0, barY, barW, barH, UI_FG);
  tft.drawFastHLine(0, barY, barW, UI_LINE);

  for (int i = 0; i < 5; ++i) {
    const auto& b = s_touchNavBtns[i];
    if (i > 0) {
      tft.drawFastVLine(b.x, barY + 3, barH - 6, UI_LINE);
    }

    if (s_touchNavLabels[i] && s_touchNavLabels[i][0]) {
      tft.setTextDatum(MC_DATUM);
      const uint16_t txtColor = (i == 2) ? UI_ICON : UI_TEXT;
      tft.setTextColor(txtColor, UI_FG);
      const String fit = fitTouchNavLabel(s_touchNavLabels[i], b.w - 8);
      tft.drawString(fit, b.x + b.w / 2, b.y + b.h / 2, 1);
    } else {
      const int ix = b.x + (b.w - kIconSize) / 2;
      const int iy = b.y + (b.h - kIconSize) / 2;
      const bool inactiveSlot = s_touchNavLabelsConfigured && !s_touchNavLabels[i];
      const unsigned char* icon = inactiveSlot ? bitmap_icon_dots : kIcons[i];
      const uint16_t iconColor = inactiveSlot ? LIGHT_GRAY : ((i == 2) ? UI_ICON : UI_TEXT);
      tft.drawBitmap(ix, iy, icon, kIconSize, kIconSize, iconColor);
    }
  }

  tft.setTextDatum(TL_DATUM);
  tft.setTextFont(1);
  tft.setTextSize(1);
  tft.setTextColor(UI_TEXT, FEATURE_BG);
}

void maintainTouchNavBar() {
#if TOUCH_BUTTON_CUE_ENABLED
  if (!touchButtonInputEnabled || !feature_active || touchButtonCueDrawn) {
    return;
  }
  drawTouchNavBar();
  touchButtonCueDrawn = true;
#endif
}

void featureClearContent(uint16_t color) {
  const int bottom = touchNavContentBottomY();
  if (bottom > 0) {
    tft.fillRect(0, 0, tft.width(), bottom, color);
  } else {
    tft.fillScreen(color);
  }
}

int16_t touchNavReservedHeight() {
#if TOUCH_BUTTON_CUE_ENABLED
  if (touchButtonInputEnabled && feature_active) {
    return TOUCH_NAV_BAR_H;
  }
#endif
  return 0;
}

int16_t touchNavContentBottomY() {
  return (int16_t)(tft.height() - touchNavReservedHeight());
}

void drawTouchButtonCue() {
#if TOUCH_BUTTON_CUE_ENABLED
  if (!touchButtonInputEnabled || !feature_active) {
    return;
  }
  drawTouchNavBar();
  touchButtonCueDrawn = true;
#endif
}

static int touchNavIndexForPin(int buttonPin) {
  for (int i = 0; i < 5; ++i) {
    if (touchNavPinForIndex(i) == buttonPin) {
      return i;
    }
  }
  return -1;
}

static bool isTouchNavSlotDown(int idx) {
  if (idx < 0 || !feature_active || !touchButtonInputEnabled) {
    return false;
  }

  int x = 0;
  int y = 0;
  if (!readTouchXYDismiss(x, y)) {
    return false;
  }

  layoutTouchNavBtns();

  const int stripTop = tft.height() - TOUCH_NAV_BAR_H;
  if (y < stripTop) {
    return false;
  }

  return FeatureUI::hit(s_touchNavBtns, 5, x, y) == idx;
}
static bool s_buttonsInitialized = false;
static void ensureButtonsInit() {
  if (!s_buttonsInitialized) {
    pinMode(BTN_UP, INPUT_PULLUP);
    pinMode(BTN_DOWN, INPUT_PULLUP);
    pinMode(BTN_LEFT, INPUT_PULLUP);
    pinMode(BTN_RIGHT, INPUT_PULLUP);
    pinMode(BTN_SELECT, INPUT_PULLUP);
    s_buttonsInitialized = true;
  }
}

bool isPhysicalButtonPressed(int buttonPin) {
  ensureButtonsInit();
  if (buttonPin < 0) return false;
  return (digitalRead(buttonPin) == LOW);
}

bool isTouchNavButtonPressed(int buttonPin) {
  const int idx = touchNavIndexForPin(buttonPin);
  if (idx < 0) {
    return false;
  }
  return isTouchNavSlotDown(idx);
}

bool isButtonPressed(int buttonPin) {
  Remote::service();
  Guardian::tick();
  if (Remote::virtualDown(buttonPin)) {
    return true;
  }
  if (isPhysicalButtonPressed(buttonPin)) {
    return true;
  }
  return isTouchNavButtonPressed(buttonPin);
}

bool isTouchNavButtonPressedEdge(int buttonPin) {
  if (!feature_active || !touchButtonInputEnabled) {
    return false;
  }

  const int navIdx = touchNavIndexForPin(buttonPin);
  if (navIdx < 0) {
    return false;
  }

  const bool down = isTouchNavSlotDown(navIdx);
  const bool edge = down && !s_touchNavHeld[navIdx];
  s_touchNavHeld[navIdx] = down;
  return edge;
}

static bool s_gpioButtonLastState[50] = {
  true, true, true, true, true, true, true, true, true, true,
  true, true, true, true, true, true, true, true, true, true,
  true, true, true, true, true, true, true, true, true, true,
  true, true, true, true, true, true, true, true, true, true,
  true, true, true, true, true, true, true, true, true, true
};

bool isButtonPressedEdge(int buttonPin) {
  ensureButtonsInit();
  Remote::service();
  if (Remote::virtualEdge(buttonPin)) {
    return true;
  }
  if (buttonPin >= 0 && buttonPin < 50) {
    const bool cur = digitalRead(buttonPin);
    const bool edge = !cur && s_gpioButtonLastState[buttonPin];
    s_gpioButtonLastState[buttonPin] = cur;
    if (edge) {
      return true;
    }
  }

  return isTouchNavButtonPressedEdge(buttonPin);
}

bool featureExitButtonPressed() {
  Remote::service();
  if (Remote::virtualDown(BTN_SELECT)) {
    return true;
  }
  return isPhysicalButtonPressed(BTN_SELECT) || isTouchNavButtonPressed(BTN_SELECT);
}
static void showFeatureUnavailable(const char* featureName, const char* requirement) {
  feature_active = false;
  feature_exit_requested = false;
  showNotification(featureName, requirement);
  delay(250);
}

static void runBleDuckyFeature() {
#if FEATURE_BLE_DUCKY
  current_submenu_index = 5;
  in_sub_menu = true;
  feature_active = true;
  feature_exit_requested = false;
  Ducky::enter();
  while (current_submenu_index == 5 && !feature_exit_requested) {
      current_submenu_index = 5;
      in_sub_menu = true;
      Ducky::loop();
  }

  Ducky::exit();
  if (feature_exit_requested) {
      in_sub_menu = true;
      is_main_menu = false;
      submenu_initialized = false;
      feature_active = false;
      feature_exit_requested = false;
      displaySubmenu();
      delay(200);
  }
#else
  showFeatureUnavailable("BLE Rubber Ducky", "This feature requires ESP32-S3.");
#endif
}

// BadUSB — same ducky UI/parser/Turkish layout, but over native USB-C (/badusb).
static void runBadUsbFeature() {
#if FEATURE_BLE_DUCKY
  in_sub_menu = true;
  feature_active = true;
  feature_exit_requested = false;
  Ducky::enterUsb();
  while (!feature_exit_requested) {
      Ducky::loop();
  }
  Ducky::exit();
  in_sub_menu = true;
  is_main_menu = false;
  submenu_initialized = false;
  feature_active = false;
  feature_exit_requested = false;
  displaySubmenu();
  delay(200);
#else
  showFeatureUnavailable("BadUSB", "This feature requires ESP32-S3.");
#endif
}

static void runSignalHunterFeature() {
  in_sub_menu = true;
  feature_active = true;
  feature_exit_requested = false;
  SignalHunter::setup();
  while (!feature_exit_requested) {
    SignalHunter::loop();
  }
  SignalHunter::exit();

  in_sub_menu = true;
  is_main_menu = false;
  submenu_initialized = false;
  feature_active = false;
  feature_exit_requested = false;
  displaySubmenu();
  delay(150);
}

static void runBleSpamFeature() {
  in_sub_menu = true;
  feature_active = true;
  feature_exit_requested = false;
  BleSpam::setup();
  while (!feature_exit_requested) {
    BleSpam::loop();
  }
  BleSpam::exit();

  in_sub_menu = true;
  is_main_menu = false;
  submenu_initialized = false;
  feature_active = false;
  feature_exit_requested = false;
  displaySubmenu();
  delay(150);
}

float currentBatteryVoltage = readBatteryVoltage();
unsigned long last_interaction_time = 0;

int last_menu_index = -1;
bool menu_initialized = false;

const int COLUMN_WIDTH = 120;
const int X_OFFSET_LEFT = 10;
const int X_OFFSET_RIGHT = X_OFFSET_LEFT + COLUMN_WIDTH;
const int Y_START = 30;
const int Y_SPACING = 75;

void displayOtherMenuGrid();
void displayPagedSubmenu();

// Last submenu item ("Back to Main Menu") is pinned to the bottom of the screen.
static int submenuItemY(int index) {
    if (active_submenu_size > 0 && index == active_submenu_size - 1) {
        return tft.height() - 30;
    }
    return 30 + index * 30;
}

// One list-submenu row; selected gets a left accent bar + accent text.
static void drawSubmenuRow(int i, bool selected) {
    const int yPos = submenuItemY(i);
    const bool isBack = (i == active_submenu_size - 1);
    tft.setTextFont(2);
    tft.setTextSize(1);
    tft.fillRect(0, yPos - 2, tft.width(), 24, UI_BG);
    if (selected) tft.fillRect(0, yPos - 2, 4, 22, UI_ICON);   // left selection bar
    const uint16_t fg = selected ? UI_ICON : UI_TEXT;
    tft.setTextColor(fg, UI_BG);
    tft.drawBitmap(10, yPos, active_submenu_icons[i], 16, 16, fg);
    tft.setCursor(30, yPos);
    if (!isBack) tft.print("| ");
    tft.print(active_submenu_items[i]);
}

void displaySubmenu() {
    setTouchButtonInputEnabled(false);

    if (current_menu_index == 2 && other_layer == OTHER_LAYER_HOME) {
        displayOtherMenuGrid();
        return;
    }

    if (current_menu_index == 0 || current_menu_index == 1 ||
        current_menu_index == 4 || current_menu_index == 5 || rfidIsPaged()) {
        displayPagedSubmenu();
        return;
    }

    menu_initialized = false;
    last_menu_index = -1;

    tft.setTextFont(2);
    tft.setTextSize(1);

    if (!submenu_initialized) {
        drawBackdrop();
        for (int i = 0; i < active_submenu_size; i++) {
            drawSubmenuRow(i, i == current_submenu_index);
        }
        submenu_initialized = true;
        last_submenu_index = -1;
    }

    if (last_submenu_index != current_submenu_index) {
        if (last_submenu_index >= 0) drawSubmenuRow(last_submenu_index, false);
        drawSubmenuRow(current_submenu_index, true);
        last_submenu_index = current_submenu_index;
    }

    drawStatusBar(currentBatteryVoltage, true);
}

// One paged-submenu row; selected gets a left accent bar + accent text.
static void drawPagedRow(int i, bool selected) {
    const int yPos = 30 + i * 30;
    tft.setTextFont(2);
    tft.setTextSize(1);
    tft.fillRect(0, yPos - 2, tft.width(), 22, UI_BG);
    if (selected) tft.fillRect(0, yPos - 2, 4, 20, UI_ICON);   // left selection bar
    const uint16_t fg = selected ? UI_ICON : UI_TEXT;
    tft.setTextColor(fg, UI_BG);
    tft.drawBitmap(10, yPos, active_submenu_icons[i], 16, 16, fg);
    tft.setCursor(30, yPos);
    tft.print("| ");
    tft.print(active_submenu_items[i]);
}

void displayPagedSubmenu() {
    menu_initialized = false;
    last_menu_index = -1;

    const int featureCount = pagedFeatureCount();
    tft.setTextFont(2);
    tft.setTextSize(1);

    if (!submenu_initialized) {
        drawBackdrop();
        for (int i = 0; i < featureCount; i++) {
            drawPagedRow(i, i == current_submenu_index);
        }
        drawPagedFooterButtons();
        submenu_initialized = true;
        last_submenu_index = -1;
        s_pagedFooterFocus = -1;
    }

    if (last_submenu_index != current_submenu_index) {
        if (last_submenu_index >= 0 && last_submenu_index < featureCount) {
            drawPagedRow(last_submenu_index, false);
        }

        if (current_submenu_index >= 0 && current_submenu_index < featureCount) {
            drawPagedRow(current_submenu_index, true);
            s_pagedFooterFocus = -1;
        } else if (current_submenu_index == pagedLeftBtnIndex()) {
            s_pagedFooterFocus = 0;
        } else if (pagedHasNextPage() && current_submenu_index == pagedRightBtnIndex()) {
            s_pagedFooterFocus = 1;
        } else {
            s_pagedFooterFocus = -1;
        }

        drawPagedFooterButtons();
        last_submenu_index = current_submenu_index;
    }

    drawStatusBar(currentBatteryVoltage, true);
}

void displayOtherMenuGrid() {
    applyThemeToPalette(settings().theme);

    submenu_initialized = false;
    last_submenu_index = -1;
    menu_initialized = false;
    last_menu_index = -1;

    tft.setTextFont(2);

    if (!other_menu_grid_initialized) {
        drawBackdrop();

        for (int i = 0; i < other_NUM_SUBMENU_ITEMS; i++) {
            int column = i % OTHER_GRID_COLS;
            int row = i / OTHER_GRID_COLS;
            int x_position = (column == 0) ? X_OFFSET_LEFT : X_OFFSET_RIGHT;
            int y_position = Y_START + row * Y_SPACING;

            tft.fillRoundRect(x_position, y_position, 100, 60, 5, UI_FG);
            tft.drawRoundRect(x_position, y_position, 100, 60, 5, UI_LINE);
            tft.drawBitmap(x_position + 42, y_position + 10, other_submenu_icons[i], 16, 16, UI_ICON);

            tft.setTextColor(UI_TEXT, UI_FG);
            int textWidth = tft.textWidth(other_submenu_items[i]);
            int textX = x_position + (100 - textWidth) / 2;
            int textY = y_position + 30;
            tft.setCursor(textX, textY);
            tft.print(other_submenu_items[i]);
        }

        other_menu_grid_initialized = true;
        last_other_menu_index = -1;
    }

    if (last_other_menu_index != current_submenu_index) {
        for (int i = 0; i < other_NUM_SUBMENU_ITEMS; i++) {
            int column = i % OTHER_GRID_COLS;
            int row = i / OTHER_GRID_COLS;
            int x_position = (column == 0) ? X_OFFSET_LEFT : X_OFFSET_RIGHT;
            int y_position = Y_START + row * Y_SPACING;

            if (i == last_other_menu_index) {
                tft.fillRoundRect(x_position, y_position, 100, 60, 5, UI_FG);
                tft.drawRoundRect(x_position, y_position, 100, 60, 5, UI_LINE);
                tft.setTextColor(UI_TEXT, UI_FG);
                tft.drawBitmap(x_position + 42, y_position + 10,
                               other_submenu_icons[last_other_menu_index], 16, 16, UI_ICON);
                int textWidth = tft.textWidth(other_submenu_items[last_other_menu_index]);
                int textX = x_position + (100 - textWidth) / 2;
                int textY = y_position + 30;
                tft.setCursor(textX, textY);
                tft.print(other_submenu_items[last_other_menu_index]);
            }
        }

        int column = current_submenu_index % OTHER_GRID_COLS;
        int row = current_submenu_index / OTHER_GRID_COLS;
        int x_position = (column == 0) ? X_OFFSET_LEFT : X_OFFSET_RIGHT;
        int y_position = Y_START + row * Y_SPACING;

        tft.fillRoundRect(x_position, y_position, 100, 60, 5, UI_FG);
        tft.drawRoundRect(x_position, y_position, 100, 60, 5, UI_ICON);

        tft.setTextColor(UI_ICON, UI_FG);
        tft.drawBitmap(x_position + 42, y_position + 10, other_submenu_icons[current_submenu_index],
                       16, 16, SELECTED_ICON_COLOR);
        int textWidth = tft.textWidth(other_submenu_items[current_submenu_index]);
        int textX = x_position + (100 - textWidth) / 2;
        int textY = y_position + 30;
        tft.setCursor(textX, textY);
        tft.print(other_submenu_items[current_submenu_index]);

        last_other_menu_index = current_submenu_index;
    }

    drawStatusBar(currentBatteryVoltage, true);
}

// ───────── Shark-DIV style main menu: icon+label rows, selection bar, frame ─────────
static void drawBmpFit(const unsigned char* bmp, int x0, int y0,
                       int w, int h, int dw, int dh, uint16_t col);   // fwd decl

static constexpr int MENU_COL0_X = 6;
static constexpr int MENU_COL1_X = 123;
static constexpr int MENU_COLW   = 111;
static constexpr int MENU_ROW0_Y = 48;
static constexpr int MENU_ROWH   = 56;      // more vertical breathing room
static constexpr int MENU_CELLH  = 50;
static constexpr int MENU_ICON   = 16;      // icons back to original size (spacing kept)

static void drawMenuCell(int i, bool selected) {
  const int col = i / 4, row = i % 4;
  const int x = (col == 0) ? MENU_COL0_X : MENU_COL1_X;
  const int y = MENU_ROW0_Y + row * MENU_ROWH;
  const int w = MENU_COLW, h = MENU_CELLH;

  tft.fillRect(x, y, w, h, selected ? UI_ICON : UI_BG);

  const uint16_t barBg  = selected ? UI_ICON : UI_BG;
  const uint16_t iconC  = selected ? UI_BG   : UI_ICON;
  const uint16_t txtC   = selected ? UI_BG   : UI_TEXT;

  const int iy = y + (h - MENU_ICON) / 2;
  // ":" bullet
  tft.setTextFont(1);
  tft.setTextColor(iconC, barBg);
  tft.setCursor(x + 4, y + (h - 8) / 2);
  tft.print(":");
  // icon (original 16px, spacing kept)
  if (i == 2)   // "Other" — slightly wider icon
    tft.drawBitmap(x + 10, iy, bitmap_icon_other_wide, 20, 16, iconC);
  else
    tft.drawBitmap(x + 12, iy, bitmap_icons[i], 16, 16, iconC);
  // label (same font 2), wider gap after the icon
  tft.setTextFont(2);
  tft.setTextColor(txtC, barBg);
  tft.setCursor(x + 40, y + (h - 16) / 2);
  tft.print(menu_items[i]);
  // selection: top accent line + arrow
  if (selected) {
    tft.drawFastHLine(x + 3, y + 2, w - 6, UI_BG);
    const int ax = x + w - 12, ay = y + h / 2;
    tft.fillTriangle(ax, ay - 5, ax, ay + 5, ax + 6, ay, UI_BG);
  }
}

// Four crosshair corner brackets around a box.
static void drawBracketBox(int x0, int y0, int x1, int y1, int bl, uint16_t col) {
  tft.drawFastHLine(x0, y0, bl, col);       tft.drawFastVLine(x0, y0, bl, col);
  tft.drawFastHLine(x1 - bl, y0, bl, col);  tft.drawFastVLine(x1, y0, bl, col);
  tft.drawFastHLine(x0, y1, bl, col);       tft.drawFastVLine(x0, y1 - bl, bl, col);
  tft.drawFastHLine(x1 - bl, y1, bl, col);  tft.drawFastVLine(x1, y1 - bl, bl, col);
}

// Title line, corner brackets and the PREV / PAGE / NEXT footer (drawn once).
static void drawMenuChrome() {
  tft.setTextFont(2);
  tft.setTextColor(UI_ICON, UI_BG);
  tft.setCursor(8, 24);
  tft.print("// DIVV5");
  tft.drawFastHLine(8, 44, tft.width() - 16, UI_LINE);

  const int x0 = 2, y0 = 46, x1 = 237, y1 = 274, bl = 10;
  tft.drawFastHLine(x0, y0, bl, UI_ICON);       tft.drawFastVLine(x0, y0, bl, UI_ICON);
  tft.drawFastHLine(x1 - bl, y0, bl, UI_ICON);  tft.drawFastVLine(x1, y0, bl, UI_ICON);
  tft.drawFastHLine(x0, y1, bl, UI_ICON);       tft.drawFastVLine(x0, y1 - bl, bl, UI_ICON);
  tft.drawFastHLine(x1 - bl, y1, bl, UI_ICON);  tft.drawFastVLine(x1, y1 - bl, bl, UI_ICON);

  // footer: PREV / NEXT framed (font 2), PAGE smaller (font 1) centred between
  const int fy0 = 288, fy1 = 312, fbl = 7;
  tft.setTextFont(2);
  // PREV box (left): "<  PREV" — arrow separated from label
  drawBracketBox(4, fy0, 78, fy1, fbl, UI_LINE);
  tft.setTextColor(UI_DIM_TEXT, UI_BG);
  tft.setTextDatum(ML_DATUM);
  tft.drawString("<  PREV", 12, (fy0 + fy1) / 2, 2);
  // NEXT box (right): right-aligned so it hugs the right frame, arrow separated
  drawBracketBox(162, fy0, 236, fy1, fbl, UI_LINE);
  tft.setTextDatum(MR_DATUM);
  tft.drawString("NEXT  >", 230, (fy0 + fy1) / 2, 2);
  // page indicator: smaller, centred both ways between the two frames
  tft.setTextFont(1);
  tft.setTextSize(1);
  tft.setTextColor(UI_ICON, UI_BG);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("01/01", 120, (fy0 + fy1) / 2, 1);
  tft.setTextDatum(TL_DATUM);
}

void displayMenu() {
  setTouchButtonInputEnabled(false);
  applyThemeToPalette(settings().theme);

  submenu_initialized = false;
  last_submenu_index = -1;
  other_menu_grid_initialized = false;
  last_other_menu_index = -1;

  if (!menu_initialized) {
    drawBackdrop();
    drawMenuChrome();
    for (int i = 0; i < NUM_MENU_ITEMS; i++) {
      drawMenuCell(i, i == current_menu_index);
    }
    menu_initialized = true;
    last_menu_index = current_menu_index;
  } else if (last_menu_index != current_menu_index) {
    if (last_menu_index >= 0) drawMenuCell(last_menu_index, false);
    drawMenuCell(current_menu_index, true);
    last_menu_index = current_menu_index;
  }

  drawStatusBar(currentBatteryVoltage, true);
}

// Generic launcher for the extra (fx) features — runs the setup/loop/exit
// lifecycle and repaints the submenu on return.
static void runFxFeature(void (*fset)(), void (*floop)(), void (*fexit)()) {
    in_sub_menu = true;
    feature_active = true;
    feature_exit_requested = false;
    fset();
    while (!feature_exit_requested) { floop(); }
    fexit();
    in_sub_menu = true;
    is_main_menu = false;
    submenu_initialized = false;
    feature_active = false;
    feature_exit_requested = false;
    displaySubmenu();
    delay(150);
    while (isButtonPressed(BTN_SELECT)) {}
}

static void runProbeFeature() {
  in_sub_menu = true;
  feature_active = true;
  feature_exit_requested = false;
  FxProbe::setup();
  while (!feature_exit_requested) { FxProbe::loop(); }
  FxProbe::exit();
  in_sub_menu = true;
  is_main_menu = false;
  submenu_initialized = false;
  feature_active = false;
  feature_exit_requested = false;
  displaySubmenu();
  delay(150);
}

static void runTDeauthFeature() {
  in_sub_menu = true;
  feature_active = true;
  feature_exit_requested = false;
  FxTDeauth::setup();
  while (!feature_exit_requested) { FxTDeauth::loop(); }
  FxTDeauth::exit();
  in_sub_menu = true;
  is_main_menu = false;
  submenu_initialized = false;
  feature_active = false;
  feature_exit_requested = false;
  displaySubmenu();
  delay(150);
}

// Generic runner for WiFi page-3 Fx features (each manages its own exit).
static void runWifiFx(void (*s)(), void (*l)(), void (*e)()) {
  bleStackShutdown();            // free the shared radio for WiFi
  in_sub_menu = true;
  feature_active = true;
  feature_exit_requested = false;
  s();
  while (!feature_exit_requested) { l(); }
  e();
  in_sub_menu = true;
  is_main_menu = false;
  submenu_initialized = false;
  feature_active = false;
  feature_exit_requested = false;
  displaySubmenu();
  delay(150);
}

static void dispatchWifiPage2(int idx) {
  switch (idx) {
    case 0: runWifiFx(FxWpaDict::setup,   FxWpaDict::loop,   FxWpaDict::exit);   break;
    case 1: runWifiFx(FxLanPoison::setup, FxLanPoison::loop, FxLanPoison::exit); break;
    case 2: runWifiFx(FxPineapple::setup, FxPineapple::loop, FxPineapple::exit); break;
    case 3: runWifiFx(FxMacRandom::setup, FxMacRandom::loop, FxMacRandom::exit); break;
  }
}

void handleWiFiSubmenuButtons() {
    if (isButtonPressed(BTN_UP)) {
        current_submenu_index = (current_submenu_index - 1 + active_submenu_size) % active_submenu_size;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);
    }

    if (isButtonPressed(BTN_DOWN)) {
        current_submenu_index = (current_submenu_index + 1) % active_submenu_size;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);
    }

    if (isButtonPressed(BTN_SELECT)) {
        last_interaction_time = millis();
        delay(70);

        // Footer left: Main Menu (page 0) or Prev Page
        if (current_submenu_index == pagedLeftBtnIndex()) {
            if (wifi_submenu_page == 0) {
                in_sub_menu = false;
                feature_active = false;
                feature_exit_requested = false;
                displayMenu();
                handleButtons();
                is_main_menu = false;
            } else {
                wifi_submenu_page--;
                current_submenu_index = 0;
                applyWifiSubmenuPage();
                displaySubmenu();
                delay(200);
            }
            return;
        }
        // Footer right: Next Page
        if (pagedHasNextPage() && current_submenu_index == pagedRightBtnIndex()) {
            wifi_submenu_page++;
            current_submenu_index = 0;
            applyWifiSubmenuPage();
            displaySubmenu();
            delay(200);
            return;
        }

        // Page 3 features (WPA Dict / LAN Poison)
        if (wifi_submenu_page == 2) {
            dispatchWifiPage2(current_submenu_index);
            return;
        }

        if (wifi_submenu_page == 0 && current_submenu_index == 0) {
            current_submenu_index = 0;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            PacketMonitor::ptmSetup();
            while (current_submenu_index == 0 && !feature_exit_requested) {
                current_submenu_index = 0;
                in_sub_menu = true;
                PacketMonitor::ptmLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (wifi_submenu_page == 0 && current_submenu_index == 1) {
            current_submenu_index = 1;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            BeaconSpammer::beaconSpamSetup();
            while (current_submenu_index == 1 && !feature_exit_requested) {
                current_submenu_index = 1;
                in_sub_menu = true;
                BeaconSpammer::beaconSpamLoop();
                if (isButtonPressed(BTN_SELECT)) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (wifi_submenu_page == 0 && current_submenu_index == 2) {
            current_submenu_index = 2;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            Deauther::deautherSetup();
            while (current_submenu_index == 2 && !feature_exit_requested) {
                current_submenu_index = 2;
                in_sub_menu = true;
                Deauther::deautherLoop();
                if (isButtonPressed(BTN_SELECT)) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (wifi_submenu_page == 0 && current_submenu_index == 3) {
            current_submenu_index = 3;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            ProbeRequestFlood::probeRequestFloodSetup();
            while (current_submenu_index == 3 && !feature_exit_requested) {
                current_submenu_index = 3;
                in_sub_menu = true;
                ProbeRequestFlood::probeRequestFloodLoop();
                if (isButtonPressed(BTN_SELECT)) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (wifi_submenu_page == 0 && current_submenu_index == 4) {
            current_submenu_index = 4;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            DeauthDetect::deauthdetectSetup();
            while (current_submenu_index == 4 && !feature_exit_requested) {
                current_submenu_index = 4;
                in_sub_menu = true;
                DeauthDetect::deauthdetectLoop();
                if (featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (wifi_submenu_page == 0 && current_submenu_index == 5) {
            current_submenu_index = 5;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            WifiScan::wifiscanSetup();
            while (current_submenu_index == 5 && !feature_exit_requested) {
                current_submenu_index = 5;
                in_sub_menu = true;
                WifiScan::wifiscanLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }
        if (wifi_submenu_page == 0 && current_submenu_index == 6) {
            current_submenu_index = 6;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            CaptivePortal::cportalSetup();
            while (current_submenu_index == 6 && !feature_exit_requested) {
                current_submenu_index = 6;
                in_sub_menu = true;
                CaptivePortal::cportalLoop();
                if (isButtonPressed(BTN_SELECT)) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }
        if (wifi_submenu_page == 0 && current_submenu_index == 7) {
            current_submenu_index = 7;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            HiddenSsidReveal::hiddenSsidSetup();
            while (current_submenu_index == 7 && !feature_exit_requested) {
                current_submenu_index = 7;
                in_sub_menu = true;
                HiddenSsidReveal::hiddenSsidLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }
        if (wifi_submenu_page == 1 && current_submenu_index == 0) {
            current_submenu_index = 0;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            WpsScanner::wpsScannerSetup();
            while (wifi_submenu_page == 1 && current_submenu_index == 0 && !feature_exit_requested) {
                current_submenu_index = 0;
                in_sub_menu = true;
                WpsScanner::wpsScannerLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }
        if (wifi_submenu_page == 1 && current_submenu_index == 1) {
            current_submenu_index = 1;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            ArpScanner::arpScannerSetup();
            while (wifi_submenu_page == 1 && current_submenu_index == 1 && !feature_exit_requested) {
                current_submenu_index = 1;
                in_sub_menu = true;
                ArpScanner::arpScannerLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }
        if (wifi_submenu_page == 1 && current_submenu_index == 3) {
            current_submenu_index = 3;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            HandshakeCapture::hsSetup();
            while (wifi_submenu_page == 1 && current_submenu_index == 3 && !feature_exit_requested) {
                current_submenu_index = 3;
                in_sub_menu = true;
                HandshakeCapture::hsLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    HandshakeCapture::exit();
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                HandshakeCapture::exit();
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }
        if (wifi_submenu_page == 1 && current_submenu_index == 4) {
            runSignalHunterFeature();
        }
        if (wifi_submenu_page == 1 && current_submenu_index == 5) {
            runProbeFeature();
        }
        if (wifi_submenu_page == 1 && current_submenu_index == 6) {
            runTDeauthFeature();
        }
        if (wifi_submenu_page == 1 && current_submenu_index == 7) {
            runWifiFx(FxDeauthShield::setup, FxDeauthShield::loop, FxDeauthShield::exit);
        }
        if (wifi_submenu_page == 1 && current_submenu_index == 2) {
            current_submenu_index = 2;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            KarmaAttack::karmaSetup();
            while (wifi_submenu_page == 1 && current_submenu_index == 2 && !feature_exit_requested) {
                current_submenu_index = 2;
                in_sub_menu = true;
                KarmaAttack::karmaLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }
    }

    if (!feature_active) {
        int x, y;
        if (!readTouchXY(x, y)) { return; }
        delay(10);

        layoutPagedFooterButtons();
        const int footerHit = FeatureUI::hit(s_pagedFooterBtns, pagedFooterBtnCount(), x, y);
        if (footerHit == 0) {
            // Left: Main Menu (page 0) or Prev Page
            last_interaction_time = millis();
            if (wifi_submenu_page == 0) {
                in_sub_menu = false;
                feature_active = false;
                feature_exit_requested = false;
                displayMenu();
                handleButtons();
                is_main_menu = false;
            } else {
                wifi_submenu_page--;
                current_submenu_index = 0;
                applyWifiSubmenuPage();
                displaySubmenu();
                delay(200);
            }
            return;
        }
        if (footerHit == 1 && pagedHasNextPage()) {
            // Right: Next Page
            last_interaction_time = millis();
            wifi_submenu_page++;
            current_submenu_index = 0;
            applyWifiSubmenuPage();
            displaySubmenu();
            delay(200);
            return;
        }

        const int featureCount = wifiFeatureCount();
        for (int i = 0; i < featureCount; i++) {
            int yPos = 30 + i * 30;

            int button_x1 = 10;
            int button_y1 = yPos;
            int button_x2 = 220;
            int button_y2 = yPos + 30;

            if (x >= button_x1 && x <= button_x2 && y >= button_y1 && y <= button_y2) {
                current_submenu_index = i;
                last_interaction_time = millis();
                displaySubmenu();
                delay(200);

                if (wifi_submenu_page == 2) {
                    dispatchWifiPage2(current_submenu_index);
                    return;
                }

                if (wifi_submenu_page == 0 && current_submenu_index == 0) {
                    current_submenu_index = 0;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    PacketMonitor::ptmSetup();
                    while (current_submenu_index == 0 && !feature_exit_requested) {
                        current_submenu_index = 0;
                        in_sub_menu = true;
                        PacketMonitor::ptmLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 0 && current_submenu_index == 1) {
                    current_submenu_index = 1;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    BeaconSpammer::beaconSpamSetup();
                    while (current_submenu_index == 1 && !feature_exit_requested) {
                        current_submenu_index = 1;
                        in_sub_menu = true;
                        BeaconSpammer::beaconSpamLoop();
                        if (isButtonPressed(BTN_SELECT)) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 0 && current_submenu_index == 2) {
                    current_submenu_index = 2;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    Deauther::deautherSetup();
                    while (current_submenu_index == 2 && !feature_exit_requested) {
                        current_submenu_index = 2;
                        in_sub_menu = true;
                        Deauther::deautherLoop();
                        if (isButtonPressed(BTN_SELECT)) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 0 && current_submenu_index == 3) {
                    current_submenu_index = 3;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    ProbeRequestFlood::probeRequestFloodSetup();
                    while (current_submenu_index == 3 && !feature_exit_requested) {
                        current_submenu_index = 3;
                        in_sub_menu = true;
                        ProbeRequestFlood::probeRequestFloodLoop();
                        if (isButtonPressed(BTN_SELECT)) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 0 && current_submenu_index == 4) {
                    current_submenu_index = 4;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    DeauthDetect::deauthdetectSetup();
                    while (current_submenu_index == 4 && !feature_exit_requested) {
                        current_submenu_index = 4;
                        in_sub_menu = true;
                        DeauthDetect::deauthdetectLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 0 && current_submenu_index == 5) {
                    current_submenu_index = 5;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    WifiScan::wifiscanSetup();
                    while (current_submenu_index == 5 && !feature_exit_requested) {
                        current_submenu_index = 5;
                        in_sub_menu = true;
                        WifiScan::wifiscanLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 0 && current_submenu_index == 6) {
                    current_submenu_index = 6;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    CaptivePortal::cportalSetup();
                    while (current_submenu_index == 6 && !feature_exit_requested) {
                        current_submenu_index = 6;
                        in_sub_menu = true;
                        CaptivePortal::cportalLoop();
                        if (isButtonPressed(BTN_SELECT)) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 0 && current_submenu_index == 7) {
                    current_submenu_index = 7;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    HiddenSsidReveal::hiddenSsidSetup();
                    while (current_submenu_index == 7 && !feature_exit_requested) {
                        current_submenu_index = 7;
                        in_sub_menu = true;
                        HiddenSsidReveal::hiddenSsidLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 1 && current_submenu_index == 0) {
                    current_submenu_index = 0;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    WpsScanner::wpsScannerSetup();
                    while (wifi_submenu_page == 1 && current_submenu_index == 0 && !feature_exit_requested) {
                        current_submenu_index = 0;
                        in_sub_menu = true;
                        WpsScanner::wpsScannerLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 1 && current_submenu_index == 1) {
                    current_submenu_index = 1;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    ArpScanner::arpScannerSetup();
                    while (wifi_submenu_page == 1 && current_submenu_index == 1 && !feature_exit_requested) {
                        current_submenu_index = 1;
                        in_sub_menu = true;
                        ArpScanner::arpScannerLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 1 && current_submenu_index == 3) {
                    current_submenu_index = 3;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    HandshakeCapture::hsSetup();
                    while (wifi_submenu_page == 1 && current_submenu_index == 3 && !feature_exit_requested) {
                        current_submenu_index = 3;
                        in_sub_menu = true;
                        HandshakeCapture::hsLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            HandshakeCapture::exit();
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        HandshakeCapture::exit();
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (wifi_submenu_page == 1 && current_submenu_index == 4) {
                    runSignalHunterFeature();
                } else if (wifi_submenu_page == 1 && current_submenu_index == 5) {
                    runProbeFeature();
                } else if (wifi_submenu_page == 1 && current_submenu_index == 6) {
                    runTDeauthFeature();
                } else if (wifi_submenu_page == 1 && current_submenu_index == 7) {
                    runWifiFx(FxDeauthShield::setup, FxDeauthShield::loop, FxDeauthShield::exit);
                } else if (wifi_submenu_page == 1 && current_submenu_index == 2) {
                    current_submenu_index = 2;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    KarmaAttack::karmaSetup();
                    while (wifi_submenu_page == 1 && current_submenu_index == 2 && !feature_exit_requested) {
                        current_submenu_index = 2;
                        in_sub_menu = true;
                        KarmaAttack::karmaLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                }
                break;
            }
        }
    }
}

void handleBluetoothSubmenuButtons() {
    if (isButtonPressed(BTN_UP)) {
        current_submenu_index = (current_submenu_index - 1 + active_submenu_size) % active_submenu_size;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);
    }

    if (isButtonPressed(BTN_DOWN)) {
        current_submenu_index = (current_submenu_index + 1) % active_submenu_size;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);
    }

    if (isButtonPressed(BTN_SELECT)) {
        last_interaction_time = millis();
        delay(70);

        if (current_submenu_index == pagedLeftBtnIndex()) {
            if (bluetooth_submenu_page == 0) {
                in_sub_menu = false;
                feature_active = false;
                feature_exit_requested = false;
                displayMenu();
                handleButtons();
                is_main_menu = false;
            } else {
                bluetooth_submenu_page--;
                current_submenu_index = 0;
                applyBluetoothSubmenuPage();
                displaySubmenu();
                delay(200);
            }
            return;
        }
        if (pagedHasNextPage() && current_submenu_index == pagedRightBtnIndex()) {
            bluetooth_submenu_page++;
            current_submenu_index = 0;
            applyBluetoothSubmenuPage();
            displaySubmenu();
            delay(200);
            return;
        }

        if (bluetooth_submenu_page == 0 && current_submenu_index == 0) {
            current_submenu_index = 0;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            BleJammer::blejamSetup();
            while (bluetooth_submenu_page == 0 && current_submenu_index == 0 && !feature_exit_requested) {
                current_submenu_index = 0;
                in_sub_menu = true;
                BleJammer::blejamLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            BleJammer::exit();
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (bluetooth_submenu_page == 0 && current_submenu_index == 1) {
            runBleSpamFeature();
        }

        if (bluetooth_submenu_page == 0 && current_submenu_index == 2) {
            current_submenu_index = 2;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            SourApple::sourappleSetup();
            while (bluetooth_submenu_page == 0 && current_submenu_index == 2 && !feature_exit_requested) {
                current_submenu_index = 2;
                in_sub_menu = true;
                SourApple::sourappleLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            SourApple::exit();
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (bluetooth_submenu_page == 0 && current_submenu_index == 3) {
            current_submenu_index = 3;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            AirTagSpoofer::airTagSetup();
            while (bluetooth_submenu_page == 0 && current_submenu_index == 3 && !feature_exit_requested) {
                current_submenu_index = 3;
                in_sub_menu = true;
                AirTagSpoofer::airTagLoop();
                if (feature_exit_requested) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            AirTagSpoofer::exit();
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (bluetooth_submenu_page == 0 && current_submenu_index == 4) {
            current_submenu_index = 4;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            AirTagSniffer::airTagSnifferSetup();
            while (bluetooth_submenu_page == 0 && current_submenu_index == 4 && !feature_exit_requested) {
                current_submenu_index = 4;
                in_sub_menu = true;
                AirTagSniffer::airTagSnifferLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            AirTagSniffer::exit();
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (bluetooth_submenu_page == 0 && current_submenu_index == 5) {
            current_submenu_index = 5;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            BleSniffer::blesnifferSetup();
            while (bluetooth_submenu_page == 0 && current_submenu_index == 5 && !feature_exit_requested) {
                current_submenu_index = 5;
                in_sub_menu = true;
                BleSniffer::blesnifferLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            BleSniffer::exit();
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (bluetooth_submenu_page == 0 && current_submenu_index == 6) {
            current_submenu_index = 6;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            BleScan::bleScanSetup();
            while (bluetooth_submenu_page == 0 && current_submenu_index == 6 && !feature_exit_requested) {
                current_submenu_index = 6;
                in_sub_menu = true;
                BleScan::bleScanLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            BleScan::exit();
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }
        if (bluetooth_submenu_page == 0 && current_submenu_index == 7) {
            runBleDuckyFeature();
        }

        if (bluetooth_submenu_page == 1 && current_submenu_index == 0) {
            current_submenu_index = 0;
            in_sub_menu = true;
            feature_active = true;
            feature_exit_requested = false;
            BleSkimmer::bleSkimmerSetup();
            while (bluetooth_submenu_page == 1 && current_submenu_index == 0 && !feature_exit_requested) {
                current_submenu_index = 0;
                in_sub_menu = true;
                BleSkimmer::bleSkimmerLoop();
                if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                    while (isButtonPressed(BTN_SELECT)) {
                    }
                    break;
                }
            }
            BleSkimmer::exit();
            if (feature_exit_requested) {
                in_sub_menu = true;
                is_main_menu = false;
                submenu_initialized = false;
                feature_active = false;
                feature_exit_requested = false;
                displaySubmenu();
                delay(200);
            }
        }

        if (bluetooth_submenu_page == 1 && current_submenu_index == 1) {
            runFxFeature(FxGatt::setup, FxGatt::loop, FxGatt::exit);
        }
        if (bluetooth_submenu_page == 1 && current_submenu_index == 2) {
            runFxFeature(FxBleFlood::setup, FxBleFlood::loop, FxBleFlood::exit);
        }
    }

    if (!feature_active) {
        int x, y;
        if (!readTouchXY(x, y)) { return; }
        delay(10);

        layoutPagedFooterButtons();
        const int footerHit = FeatureUI::hit(s_pagedFooterBtns, pagedFooterBtnCount(), x, y);
        if (footerHit == 0) {
            last_interaction_time = millis();
            if (bluetooth_submenu_page == 0) {
                in_sub_menu = false;
                feature_active = false;
                feature_exit_requested = false;
                displayMenu();
                handleButtons();
                is_main_menu = false;
            } else {
                bluetooth_submenu_page--;
                current_submenu_index = 0;
                applyBluetoothSubmenuPage();
                displaySubmenu();
                delay(200);
            }
            return;
        }
        if (footerHit == 1 && pagedHasNextPage()) {
            last_interaction_time = millis();
            bluetooth_submenu_page++;
            current_submenu_index = 0;
            applyBluetoothSubmenuPage();
            displaySubmenu();
            delay(200);
            return;
        }

        const int featureCount = bluetoothFeatureCount();
        for (int i = 0; i < featureCount; i++) {
            int yPos = 30 + i * 30;

            int button_x1 = 10;
            int button_y1 = yPos;
            int button_x2 = 220;
            int button_y2 = yPos + 30;

            if (x >= button_x1 && x <= button_x2 && y >= button_y1 && y <= button_y2) {
                current_submenu_index = i;
                last_interaction_time = millis();
                displaySubmenu();
                delay(200);

                if (bluetooth_submenu_page == 0 && current_submenu_index == 0) {
                    current_submenu_index = 0;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    BleJammer::blejamSetup();
                    while (bluetooth_submenu_page == 0 && current_submenu_index == 0 && !feature_exit_requested) {
                        current_submenu_index = 0;
                        in_sub_menu = true;
                        BleJammer::blejamLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    BleJammer::exit();
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (bluetooth_submenu_page == 0 && current_submenu_index == 1) {
                    runBleSpamFeature();
                } else if (bluetooth_submenu_page == 0 && current_submenu_index == 2) {
                    current_submenu_index = 2;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    SourApple::sourappleSetup();
                    while (bluetooth_submenu_page == 0 && current_submenu_index == 2 && !feature_exit_requested) {
                        current_submenu_index = 2;
                        in_sub_menu = true;
                        SourApple::sourappleLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    SourApple::exit();
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (bluetooth_submenu_page == 0 && current_submenu_index == 3) {
                    current_submenu_index = 3;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    AirTagSpoofer::airTagSetup();
                    while (bluetooth_submenu_page == 0 && current_submenu_index == 3 && !feature_exit_requested) {
                        current_submenu_index = 3;
                        in_sub_menu = true;
                        AirTagSpoofer::airTagLoop();
                        if (feature_exit_requested) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    AirTagSpoofer::exit();
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (bluetooth_submenu_page == 0 && current_submenu_index == 4) {
                    current_submenu_index = 4;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    AirTagSniffer::airTagSnifferSetup();
                    while (bluetooth_submenu_page == 0 && current_submenu_index == 4 && !feature_exit_requested) {
                        current_submenu_index = 4;
                        in_sub_menu = true;
                        AirTagSniffer::airTagSnifferLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    AirTagSniffer::exit();
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (bluetooth_submenu_page == 0 && current_submenu_index == 5) {
                    current_submenu_index = 5;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    BleSniffer::blesnifferSetup();
                    while (bluetooth_submenu_page == 0 && current_submenu_index == 5 && !feature_exit_requested) {
                        current_submenu_index = 5;
                        in_sub_menu = true;
                        BleSniffer::blesnifferLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    BleSniffer::exit();
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (bluetooth_submenu_page == 0 && current_submenu_index == 6) {
                    current_submenu_index = 6;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    BleScan::bleScanSetup();
                    while (bluetooth_submenu_page == 0 && current_submenu_index == 6 && !feature_exit_requested) {
                        current_submenu_index = 6;
                        in_sub_menu = true;
                        BleScan::bleScanLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    BleScan::exit();
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (bluetooth_submenu_page == 0 && current_submenu_index == 7) {
                    runBleDuckyFeature();
                } else if (bluetooth_submenu_page == 1 && current_submenu_index == 0) {
                    current_submenu_index = 0;
                    in_sub_menu = true;
                    feature_active = true;
                    feature_exit_requested = false;
                    BleSkimmer::bleSkimmerSetup();
                    while (bluetooth_submenu_page == 1 && current_submenu_index == 0 && !feature_exit_requested) {
                        current_submenu_index = 0;
                        in_sub_menu = true;
                        BleSkimmer::bleSkimmerLoop();
                        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) {
                            in_sub_menu = true;
                            is_main_menu = false;
                            submenu_initialized = false;
                            feature_active = false;
                            feature_exit_requested = false;
                            displaySubmenu();
                            delay(200);
                            while (isButtonPressed(BTN_SELECT)) {
                            }
                            break;
                        }
                    }
                    BleSkimmer::exit();
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                    }
                } else if (bluetooth_submenu_page == 1 && current_submenu_index == 1) {
                    runFxFeature(FxGatt::setup, FxGatt::loop, FxGatt::exit);
                } else if (bluetooth_submenu_page == 1 && current_submenu_index == 2) {
                    runFxFeature(FxBleFlood::setup, FxBleFlood::loop, FxBleFlood::exit);
                }
                break;
            }
        }
    }
}

// ─────────────────────── paged feature runners ───────────────────────
// Legacy A: feature exits on SELECT or the Exit button and has an exit().
// (NRF-style features: Scanner/ProtoKill/Esb*/MouseJack*.)
static void runLegacyA(void (*s)(), void (*l)(), void (*e)()) {
    in_sub_menu = true;
    feature_active = true;
    feature_exit_requested = false;
    s();
    while (!feature_exit_requested) {
        in_sub_menu = true;
        l();
        if (isButtonPressed(BTN_SELECT) || featureExitButtonPressed()) break;
    }
    if (e) e();
    in_sub_menu = true;
    is_main_menu = false;
    submenu_initialized = false;
    feature_active = false;
    feature_exit_requested = false;
    displaySubmenu();
    delay(200);
    while (isButtonPressed(BTN_SELECT)) {}
}

// Legacy B: feature exits only on the Exit button and has no exit().
// (SubGHz-style features: ReplayAttack/SubJammer/SubBrute/JamDetect/SavedProfile/TPMS.)
static void runLegacyB(void (*s)(), void (*l)()) {
    in_sub_menu = true;
    feature_active = true;
    feature_exit_requested = false;
    s();
    while (!feature_exit_requested) {
        in_sub_menu = true;
        l();
        if (featureExitButtonPressed()) break;
    }
    in_sub_menu = true;
    is_main_menu = false;
    submenu_initialized = false;
    feature_active = false;
    feature_exit_requested = false;
    displaySubmenu();
    delay(200);
    while (isButtonPressed(BTN_SELECT)) {}
}

// Route a (page, feature-index) pair to the right 2.4GHz/NRF feature.
static void dispatchNrfFeature(int page, int idx) {
    if (page == 0) {
        switch (idx) {
            case 0: runLegacyA(Scanner::scannerSetup, Scanner::scannerLoop, Scanner::exit); break;
            case 1: runLegacyA(ProtoKill::prokillSetup, ProtoKill::prokillLoop, ProtoKill::exit); break;
            case 2: runLegacyA(EsbSniffer::esbSnifferSetup, EsbSniffer::esbSnifferLoop, EsbSniffer::exit); break;
            case 3: runLegacyA(EsbReplay::esbReplaySetup, EsbReplay::esbReplayLoop, EsbReplay::exit); break;
            case 4: runLegacyA(MouseJack::mouseJackSetup, MouseJack::mouseJackLoop, MouseJack::exit); break;
            case 5: runLegacyA(MouseJackInject::mouseJackInjectSetup, MouseJackInject::mouseJackInjectLoop, MouseJackInject::exit); break;
            case 6: runFxFeature(FxNrfWF::setup, FxNrfWF::loop, FxNrfWF::exit); break;
            case 7: runFxFeature(FxNrfKS::setup, FxNrfKS::loop, FxNrfKS::exit); break;
        }
    } else if (page == 1) {
        switch (idx) {
            case 0: runFxFeature(FxNrfUNI::setup, FxNrfUNI::loop, FxNrfUNI::exit); break;
            case 1: runFxFeature(FxNrfDR::setup, FxNrfDR::loop, FxNrfDR::exit); break;
            case 2: runFxFeature(FxNrfPromisc::setup, FxNrfPromisc::loop, FxNrfPromisc::exit); break;
            case 3: runFxFeature(FxNrfPingF::setup, FxNrfPingF::loop, FxNrfPingF::exit); break;
            case 4: runFxFeature(FxNrfFuzz::setup, FxNrfFuzz::loop, FxNrfFuzz::exit); break;
            case 5: runFxFeature(FxNrfFollowJ::setup, FxNrfFollowJ::loop, FxNrfFollowJ::exit); break;
            case 6: runFxFeature(FxNrfAckF::setup, FxNrfAckF::loop, FxNrfAckF::exit); break;
            case 7: runFxFeature(FxNrfColl::setup, FxNrfColl::loop, FxNrfColl::exit); break;
        }
    } else {
        switch (idx) {
            case 0: runFxFeature(FxNrfRetx::setup, FxNrfRetx::loop, FxNrfRetx::exit); break;
            case 1: runFxFeature(FxNrfMassInj::setup, FxNrfMassInj::loop, FxNrfMassInj::exit); break;
            case 2: runFxFeature(FxNrfHijack::setup, FxNrfHijack::loop, FxNrfHijack::exit); break;
            case 3: runFxFeature(FxNrfMitm::setup, FxNrfMitm::loop, FxNrfMitm::exit); break;
            case 4: runFxFeature(FxNrfKbDec::setup, FxNrfKbDec::loop, FxNrfKbDec::exit); break;
            case 5: runFxFeature(FxNrfRoll::setup, FxNrfRoll::loop, FxNrfRoll::exit); break;
        }
    }
}

// Route a (page, feature-index) pair to the right SubGHz feature.
static void dispatchSubghzFeature(int page, int idx) {
    if (page == 0) {
        switch (idx) {
            case 0: runLegacyB(replayat::ReplayAttackSetup, replayat::ReplayAttackLoop); break;
            case 1: runLegacyB(subjammer::subjammerSetup, subjammer::subjammerLoop); break;
            case 2: runLegacyB(SubBrute::subBruteSetup, SubBrute::subBruteLoop); break;
            case 3: runLegacyB(jammingdetector::Setup, jammingdetector::Loop); break;
            case 4: runLegacyB(SavedProfile::saveSetup, SavedProfile::saveLoop); break;
            case 5: runLegacyB(replayat::TpmsSetup, replayat::TpmsLoop); break;
            case 6: runFxFeature(FxFreq::setup, FxFreq::loop, FxFreq::exit); break;
            case 7: runFxFeature(FxOok::setup, FxOok::loop, FxOok::exit); break;
        }
    } else {
        switch (idx) {
            case 0: runFxFeature(FxRoll::setup, FxRoll::loop, FxRoll::exit); break;
            case 1: runFxFeature(FxSubWF::setup, FxSubWF::loop, FxSubWF::exit); break;
            case 2: runFxFeature(FxBitflip::setup, FxBitflip::loop, FxBitflip::exit); break;
            case 3: runFxFeature(FxFlipper::setup, FxFlipper::loop, FxFlipper::exit); break;
            case 4: runFxFeature(FxKeeloq::setup, FxKeeloq::loop, FxKeeloq::exit); break;
            case 5: runFxFeature(FxRc::setup, FxRc::loop, FxRc::exit); break;
            case 6: runFxFeature(FxRawCap::setup, FxRawCap::loop, FxRawCap::exit); break;
            case 7: runFxFeature(FxTesla::setup, FxTesla::loop, FxTesla::exit); break;
        }
    }
}

void handleNRFSubmenuButtons() {
    if (isButtonPressed(BTN_UP)) {
        current_submenu_index = (current_submenu_index - 1 + active_submenu_size) % active_submenu_size;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);
    }

    if (isButtonPressed(BTN_DOWN)) {
        current_submenu_index = (current_submenu_index + 1) % active_submenu_size;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);
    }

    if (isButtonPressed(BTN_SELECT)) {
        last_interaction_time = millis();
        delay(70);

        if (current_submenu_index == pagedLeftBtnIndex()) {
            if (nrf_submenu_page == 0) {
                in_sub_menu = false;
                feature_active = false;
                feature_exit_requested = false;
                displayMenu();
                handleButtons();
                is_main_menu = false;
            } else {
                nrf_submenu_page--;
                current_submenu_index = 0;
                applyNrfSubmenuPage();
                displaySubmenu();
                delay(200);
            }
            return;
        }
        if (pagedHasNextPage() && current_submenu_index == pagedRightBtnIndex()) {
            nrf_submenu_page++;
            current_submenu_index = 0;
            applyNrfSubmenuPage();
            displaySubmenu();
            delay(200);
            return;
        }
        dispatchNrfFeature(nrf_submenu_page, current_submenu_index);
        return;
    }

    if (!feature_active) {
        int x, y;
        if (!readTouchXY(x, y)) { return; }
        delay(10);

        layoutPagedFooterButtons();
        const int footerHit = FeatureUI::hit(s_pagedFooterBtns, pagedFooterBtnCount(), x, y);
        if (footerHit == 0) {
            if (nrf_submenu_page == 0) {
                in_sub_menu = false;
                feature_active = false;
                feature_exit_requested = false;
                displayMenu();
                handleButtons();
                is_main_menu = false;
            } else {
                nrf_submenu_page--;
                current_submenu_index = 0;
                applyNrfSubmenuPage();
                displaySubmenu();
                delay(200);
            }
            return;
        }
        if (footerHit == 1 && pagedHasNextPage()) {
            nrf_submenu_page++;
            current_submenu_index = 0;
            applyNrfSubmenuPage();
            displaySubmenu();
            delay(200);
            return;
        }

        const int featureCount = nrfFeatureCount();
        for (int i = 0; i < featureCount; i++) {
            int yPos = 30 + i * 30;
            if (x >= 10 && x <= 220 && y >= yPos && y <= yPos + 30) {
                current_submenu_index = i;
                last_interaction_time = millis();
                displaySubmenu();
                delay(200);
                dispatchNrfFeature(nrf_submenu_page, i);
                return;
            }
        }
    }
}

void handleSubGHzSubmenuButtons() {
    if (isButtonPressed(BTN_UP)) {
        current_submenu_index = (current_submenu_index - 1 + active_submenu_size) % active_submenu_size;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);
    }

    if (isButtonPressed(BTN_DOWN)) {
        current_submenu_index = (current_submenu_index + 1) % active_submenu_size;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);
    }

    if (isButtonPressed(BTN_SELECT)) {
        last_interaction_time = millis();
        delay(70);

        if (current_submenu_index == pagedLeftBtnIndex()) {
            if (subghz_submenu_page == 0) {
                in_sub_menu = false;
                feature_active = false;
                feature_exit_requested = false;
                displayMenu();
                handleButtons();
                is_main_menu = false;
            } else {
                subghz_submenu_page--;
                current_submenu_index = 0;
                applySubghzSubmenuPage();
                displaySubmenu();
                delay(200);
            }
            return;
        }
        if (pagedHasNextPage() && current_submenu_index == pagedRightBtnIndex()) {
            subghz_submenu_page++;
            current_submenu_index = 0;
            applySubghzSubmenuPage();
            displaySubmenu();
            delay(200);
            return;
        }
        dispatchSubghzFeature(subghz_submenu_page, current_submenu_index);
        return;
    }

    if (!feature_active) {
        int x, y;
        if (!readTouchXY(x, y)) { return; }
        delay(10);

        layoutPagedFooterButtons();
        const int footerHit = FeatureUI::hit(s_pagedFooterBtns, pagedFooterBtnCount(), x, y);
        if (footerHit == 0) {
            if (subghz_submenu_page == 0) {
                in_sub_menu = false;
                feature_active = false;
                feature_exit_requested = false;
                displayMenu();
                handleButtons();
                is_main_menu = false;
            } else {
                subghz_submenu_page--;
                current_submenu_index = 0;
                applySubghzSubmenuPage();
                displaySubmenu();
                delay(200);
            }
            return;
        }
        if (footerHit == 1 && pagedHasNextPage()) {
            subghz_submenu_page++;
            current_submenu_index = 0;
            applySubghzSubmenuPage();
            displaySubmenu();
            delay(200);
            return;
        }

        const int featureCount = subghzFeatureCount();
        for (int i = 0; i < featureCount; i++) {
            int yPos = 30 + i * 30;
            if (x >= 10 && x <= 220 && y >= yPos && y <= yPos + 30) {
                current_submenu_index = i;
                last_interaction_time = millis();
                displaySubmenu();
                delay(200);
                dispatchSubghzFeature(subghz_submenu_page, i);
                return;
            }
        }
    }
}

constexpr int TOOLS_IDX_UPDATE   = 0;
constexpr int TOOLS_IDX_TOUCH    = 1;
constexpr int TOOLS_IDX_SD_FILES = 2;
constexpr int TOOLS_IDX_IBUTTON  = 3;
constexpr int TOOLS_IDX_MACRO    = 4;
constexpr int TOOLS_IDX_SETTINGS = -1;
constexpr int TOOLS_IDX_BACK     = 5;

static void runToolsFeatureExitCleanup() {
    in_sub_menu = true;
    is_main_menu = false;
    submenu_initialized = false;
    feature_active = false;
    feature_exit_requested = false;
    setTouchButtonInputEnabled(false);
    setTouchNavLabels(nullptr, nullptr, nullptr, nullptr, nullptr);
    resetTouchNavHeldState();
    displaySubmenu();
    delay(200);
    while (isButtonPressed(BTN_SELECT)) {
    }
}

static void runToolsFeature(int idx, void (*setupFn)(), void (*loopFn)()) {
    const bool useTouchNav = (idx != TOOLS_IDX_TOUCH);
    current_submenu_index = idx;
    in_sub_menu = true;
    feature_active = true;
    feature_exit_requested = false;
    if (useTouchNav) {
        setTouchButtonInputEnabled(true);
    }
    setupFn();
    while (current_submenu_index == idx && !feature_exit_requested) {
        current_submenu_index = idx;
        in_sub_menu = true;
        loopFn();
        if (feature_exit_requested) {
            break;
        }
        if (!useTouchNav && isButtonPressed(BTN_SELECT)) {
            break;
        }
    }
    runToolsFeatureExitCleanup();
}

static void launchToolsFeature(int idx) {
    switch (idx) {
        case TOOLS_IDX_UPDATE:
            runToolsFeature(idx, FirmwareUpdate::updateSetup, FirmwareUpdate::updateLoop);
            break;
        case TOOLS_IDX_TOUCH:
            runToolsFeature(idx, TouchCalib::setup, TouchCalib::loop);
            break;
        case TOOLS_IDX_SD_FILES:
            runToolsFeature(idx, SdFileManager::setup, SdFileManager::loop);
            break;
        case TOOLS_IDX_IBUTTON:
            runToolsFeature(idx, IButton::setup, IButton::loop);
            break;
        case TOOLS_IDX_MACRO:
            runToolsFeature(idx, MacroRun::setup, MacroRun::loop);
            break;
        default:
            break;
    }
}

void handleToolsSubmenuButtons() {
    if (isButtonPressed(BTN_UP)) {
        current_submenu_index = (current_submenu_index - 1 + active_submenu_size) % active_submenu_size;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);
    }

    if (isButtonPressed(BTN_DOWN)) {
        current_submenu_index = (current_submenu_index + 1) % active_submenu_size;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);
    }

    if (isButtonPressed(BTN_SELECT)) {
        last_interaction_time = millis();
        delay(200);

        if (current_submenu_index == TOOLS_IDX_BACK) {
            in_sub_menu = false;
            feature_active = false;
            feature_exit_requested = false;
            displayMenu();
            handleButtons();
            is_main_menu = false;
            return;
        }

        launchToolsFeature(current_submenu_index);
        return;
    }

    if (!feature_active) {
        int x, y;
        if (!readTouchXY(x, y)) {
            return;
        }

        for (int i = 0; i < active_submenu_size; i++) {
            int yPos = submenuItemY(i);

            int button_x1 = 10;
            int button_y1 = yPos;
            int button_x2 = 220;
            int button_y2 = yPos + 28;

            if (x >= button_x1 && x <= button_x2 && y >= button_y1 && y <= button_y2) {
                current_submenu_index = i;
                last_interaction_time = millis();
                displaySubmenu();
                delay(200);

                if (current_submenu_index == TOOLS_IDX_BACK) {
                    in_sub_menu = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displayMenu();
                    handleButtons();
                    is_main_menu = false;
                } else {
                    launchToolsFeature(current_submenu_index);
                }
                break;
            }
        }
    }
}

static void otherDismissPlaceholder() {
    delay(25);
    while (isButtonPressed(BTN_SELECT) || isButtonPressed(BTN_LEFT)) {
        delay(5);
    }
    while (!isButtonPressed(BTN_SELECT) && !isButtonPressed(BTN_LEFT)) {
        int x = 0, y = 0;
        if (!readTouchXYDismiss(x, y) && !readTouchXY(x, y)) {
            delay(12);
            continue;
        }
        if (isNotificationVisible()) {
            NotificationAction a = notificationHandleTouch(x, y);
            if (a != NotificationAction::None) {
                break;
            }
            hideNotification();
        }
        break;
    }
    if (in_sub_menu) {
        submenu_initialized = false;
        if (current_menu_index == 2 && other_layer == OTHER_LAYER_HOME) {
            other_menu_grid_initialized = false;
            last_other_menu_index = -1;
        }
        displaySubmenu();
    }
}

static void otherRfidReturnGuard() {
    delay(120);
    for (int i = 0; i < 120; i++) {
        if (!isButtonPressed(BTN_SELECT) && !isButtonPressed(BTN_LEFT) &&
            !isButtonPressed(BTN_RIGHT) && !isButtonPressed(BTN_UP) &&
            !isButtonPressed(BTN_DOWN) && !isTouchDownDismiss()) {
            break;
        }
        delay(5);
    }
    delay(120);
}

static void otherRfidPlaceholderAction(int idx) {
    feature_active = true;
    if (!RfidNfc::begin()) {
        showNotification("RFID/NFC", "PN532 not found. Check SPI wiring/pins.");
        otherDismissPlaceholder();
        feature_active = false;
        return;
    }
    feature_exit_requested = false;
    setTouchButtonInputEnabled(true);
    for (;;) {
        RfidNfc::clearSessionRetry();
        switch (idx) {
            case 0:
                RfidNfc::sessionCardReader();
                break;
            case 1:
                RfidNfc::sessionClone();
                break;
            case 2:
                RfidNfc::sessionErase();
                break;
            case 3:
                RfidNfc::sessionDump();
                break;
            case 4:
                RfidNfc::sessionDecodeAccess();
                break;
            case 5:
                RfidNfc::sessionJamReader();
                break;
            case 6:
                RfidNfc::sessionTagDisrupt();
                break;
            case 7:
                RfidNfc::sessionDisruptEmulate();
                break;
            case 8:
                RfidNfc::sessionKeyCheck();
                break;
            case 9:
                RfidNfc::sessionNdefRead();
                break;
            case 10:
                RfidNfc::sessionTagInfo();
                break;
            case 11:
                RfidNfc::sessionEmulate();
                break;
            case 12:
                RfidNfc::sessionUidWrite();
                break;
            case 13:
                RfidNfc::sessionDumpRestore();
                break;
            case 14:
                RfidNfc::sessionNdefWrite();
                break;
            case 15:
                RfidNfc::sessionEmvRead();
                break;
            case 16:
                RfidNfc::sessionFullClone();
                break;
            default:
                feature_active = false;
                restoreSdAfterSharedSpi();
                return;
        }
        if (feature_exit_requested || !RfidNfc::consumeSessionRetry()) {
            break;
        }
        feature_exit_requested = false;
    }
    restoreSdAfterSharedSpi();
    otherRfidReturnGuard();
    submenu_initialized = false;
    displaySubmenu();
    feature_active = false;
}

static void otherGpsPlaceholderAction(int idx) {
    feature_active = true;
    if (idx == 0) {
        feature_exit_requested = false;
        setTouchButtonInputEnabled(true);
        for (;;) {
            GpsWardriver::clearSessionRetry();
            GpsWardriver::session();
            if (feature_exit_requested || !GpsWardriver::consumeSessionRetry()) {
                break;
            }
            feature_exit_requested = false;
        }
        setTouchButtonInputEnabled(false);
    } else {
        switch (idx) {
            case 1:
                GpsSatelliteScanner::session();
                break;
            default:
                feature_active = false;
                return;
        }
    }
    otherRfidReturnGuard();
    submenu_initialized = false;
    displaySubmenu();
    feature_active = false;
}

// Route a selection on the current RFID page (footer buttons are handled by the
// caller; this maps a feature row to a global session id).
static void otherRfidSelect(int idx) {
    // page 0 -> session ids 0..7, page 1 -> session ids 8..12
    if (rfid_page == 0)      otherRfidPlaceholderAction(idx);
    else if (rfid_page == 1) otherRfidPlaceholderAction(8 + idx);
    else                     otherRfidPlaceholderAction(16 + idx);
}

void handleOtherSubmenuButtons() {
    if (other_layer == OTHER_LAYER_HOME) {
        const int og_rows =
            (other_NUM_SUBMENU_ITEMS + OTHER_GRID_COLS - 1) / OTHER_GRID_COLS;

        if (isButtonPressed(BTN_UP)) {
            int row = current_submenu_index / OTHER_GRID_COLS;
            if (row > 0) {
                current_submenu_index -= OTHER_GRID_COLS;
            } else {
                current_submenu_index += OTHER_GRID_COLS * (og_rows - 1);
            }
            last_interaction_time = millis();
            displaySubmenu();
            delay(200);
        }

        if (isButtonPressed(BTN_DOWN)) {
            int row = current_submenu_index / OTHER_GRID_COLS;
            if (row < og_rows - 1) {
                current_submenu_index += OTHER_GRID_COLS;
            } else {
                current_submenu_index -= OTHER_GRID_COLS * (og_rows - 1);
            }
            last_interaction_time = millis();
            displaySubmenu();
            delay(200);
        }

        if (isButtonPressed(BTN_LEFT)) {
            int col = current_submenu_index % OTHER_GRID_COLS;
            if (col > 0) {
                current_submenu_index--;
            } else {
                current_submenu_index++;
            }
            last_interaction_time = millis();
            displaySubmenu();
            delay(200);
        }

        if (isButtonPressed(BTN_RIGHT)) {
            int col = current_submenu_index % OTHER_GRID_COLS;
            // only move right if the next cell is a real item (no phantom cell)
            if (col < OTHER_GRID_COLS - 1 &&
                current_submenu_index + 1 < other_NUM_SUBMENU_ITEMS) {
                current_submenu_index++;
            } else if (col > 0) {
                current_submenu_index--;
            }
            last_interaction_time = millis();
            displaySubmenu();
            delay(200);
        }
    } else {
        if (isButtonPressed(BTN_UP)) {
            current_submenu_index =
                (current_submenu_index - 1 + active_submenu_size) % active_submenu_size;
            last_interaction_time = millis();
            displaySubmenu();
            delay(200);
        }

        if (isButtonPressed(BTN_DOWN)) {
            current_submenu_index = (current_submenu_index + 1) % active_submenu_size;
            last_interaction_time = millis();
            displaySubmenu();
            delay(200);
        }
    }

    if (isButtonPressed(BTN_SELECT)) {
        last_interaction_time = millis();
        delay(200);

        if (other_layer == OTHER_LAYER_HOME) {
            if (current_submenu_index == other_NUM_SUBMENU_ITEMS - 1) {
                in_sub_menu = false;
                feature_active = false;
                feature_exit_requested = false;
                displayMenu();
                handleButtons();
                is_main_menu = false;
            } else if (current_submenu_index == 0) {
                other_layer = OTHER_LAYER_IR;
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
                current_submenu_index = 0;
                updateActiveSubmenu();
                submenu_initialized = false;
                displaySubmenu();
            } else if (current_submenu_index == 1) {
                other_layer = OTHER_LAYER_RFID;
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
                current_submenu_index = 0;
                updateActiveSubmenu();
                submenu_initialized = false;
                displaySubmenu();
            } else if (current_submenu_index == 2) {   // BadUSB (USB-C ducky)
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
                runBadUsbFeature();
            }
        } else if (other_layer == OTHER_LAYER_IR) {
            if (current_submenu_index == ir_NUM_SUBMENU_ITEMS - 1) {
                other_layer = OTHER_LAYER_HOME;
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
                current_submenu_index = 0;
                feature_active = false;
                feature_exit_requested = false;
                updateActiveSubmenu();
                submenu_initialized = false;
                displaySubmenu();
                is_main_menu = false;
            } else if (current_submenu_index == 0) {
                current_submenu_index = 0;
                in_sub_menu = true;
                feature_active = true;
                feature_exit_requested = false;
                IRRemoteFeature::setup();
                while (current_submenu_index == 0 && !feature_exit_requested) {
                    current_submenu_index = 0;
                    in_sub_menu = true;
                    IRRemoteFeature::loop();
                    if (featureExitButtonPressed()) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                        while (featureExitButtonPressed()) {
                        }
                        break;
                    }
                }
                if (feature_exit_requested) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                }
            } else if (current_submenu_index == 1) {
                current_submenu_index = 1;
                in_sub_menu = true;
                feature_active = true;
                feature_exit_requested = false;
                IRSavedProfile::setup();
                while (current_submenu_index == 1 && !feature_exit_requested) {
                    current_submenu_index = 1;
                    in_sub_menu = true;
                    IRSavedProfile::loop();
                    if (featureExitButtonPressed()) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                        while (featureExitButtonPressed()) {
                        }
                        break;
                    }
                }
                if (feature_exit_requested) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                }
            } else if (current_submenu_index == 2) {
                current_submenu_index = 2;
                in_sub_menu = true;
                feature_active = true;
                feature_exit_requested = false;
                IRUniversalController::setup();
                while (current_submenu_index == 2 && !feature_exit_requested) {
                    current_submenu_index = 2;
                    in_sub_menu = true;
                    IRUniversalController::loop();
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                        while (featureExitButtonPressed()) {
                        }
                        break;
                    }
                }
                if (feature_exit_requested) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                }
            } else if (current_submenu_index == 3) {
                current_submenu_index = 3;
                in_sub_menu = true;
                feature_active = true;
                feature_exit_requested = false;
                IRTvBGone::setup();
                while (current_submenu_index == 3 && !feature_exit_requested) {
                    current_submenu_index = 3;
                    in_sub_menu = true;
                    IRTvBGone::loop();
                    if (featureExitButtonPressed()) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                        while (featureExitButtonPressed()) {
                        }
                        break;
                    }
                }
                if (feature_exit_requested) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                }
            } else if (current_submenu_index == 4) {
                runFxFeature(FxIrAnalyze::setup, FxIrAnalyze::loop, FxIrAnalyze::exit);
            } else if (current_submenu_index == 5) {
                runFxFeature(FxIrBrute::setup, FxIrBrute::loop, FxIrBrute::exit);
            } else if (current_submenu_index == 6) {
                runFxFeature(FxAcRemote::setup, FxAcRemote::loop, FxAcRemote::exit);
            }
        } else if (other_layer == OTHER_LAYER_RFID) {
            const int fc = pagedFeatureCount();
            if (current_submenu_index == fc) {                   // footer left
                if (rfid_page == 0) {                            // Main Menu -> Other home
                    other_layer = OTHER_LAYER_HOME;
                    other_menu_grid_initialized = false;
                    last_other_menu_index = -1;
                    current_submenu_index = 0;
                    updateActiveSubmenu();
                    submenu_initialized = false;
                    displaySubmenu();
                    is_main_menu = false;
                } else {                                         // Prev Page
                    rfid_page--;
                    current_submenu_index = 0;
                    applyRfidSubmenuPage();
                    displaySubmenu();
                    delay(150);
                }
            } else if (pagedHasNextPage() && current_submenu_index == fc + 1) {
                rfid_page++;                                     // Next Page
                current_submenu_index = 0;
                applyRfidSubmenuPage();
                displaySubmenu();
                delay(150);
            } else {
                otherRfidSelect(current_submenu_index);
            }
        } else if (other_layer == OTHER_LAYER_GPS) {
            if (current_submenu_index == gps_NUM_SUBMENU_ITEMS - 1) {
                other_layer = OTHER_LAYER_HOME;
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
                current_submenu_index = 0;
                updateActiveSubmenu();
                submenu_initialized = false;
                displaySubmenu();
                is_main_menu = false;
            } else {
                otherGpsPlaceholderAction(current_submenu_index);
            }
        }
    }

    if (!feature_active) {
        int x, y;
        if (!readTouchXY(x, y)) { return; }
        delay(10);

        int touched_slot = -1;
        if (other_layer == OTHER_LAYER_HOME) {
            for (int i = 0; i < other_NUM_SUBMENU_ITEMS; i++) {
                int column = i % OTHER_GRID_COLS;
                int row = i / OTHER_GRID_COLS;
                int x_position = (column == 0) ? X_OFFSET_LEFT : X_OFFSET_RIGHT;
                int y_position = Y_START + row * Y_SPACING;
                int button_x1 = x_position;
                int button_y1 = y_position;
                int button_x2 = x_position + 100;
                int button_y2 = y_position + 60;
                if (x >= button_x1 && x <= button_x2 && y >= button_y1 && y <= button_y2) {
                    touched_slot = i;
                    break;
                }
            }
        } else if (rfidIsPaged()) {
            // paged layout: feature rows at 30 + i*30, plus the footer buttons
            layoutPagedFooterButtons();
            int fhit = FeatureUI::hit(s_pagedFooterBtns, pagedFooterBtnCount(), x, y);
            if (fhit == 0) {
                touched_slot = pagedFeatureCount();                 // left (Main/Prev)
            } else if (fhit == 1 && pagedHasNextPage()) {
                touched_slot = pagedFeatureCount() + 1;             // right (Next)
            } else {
                int fc = pagedFeatureCount();
                for (int i = 0; i < fc; i++) {
                    int yPos = 30 + i * 30;
                    if (x >= 10 && x <= 220 && y >= yPos && y <= yPos + 28) { touched_slot = i; break; }
                }
            }
        } else {
            for (int i = 0; i < active_submenu_size; i++) {
                int yPos = submenuItemY(i);

                int button_x1 = 10;
                int button_y1 = yPos;
                int button_x2 = 220;
                int button_y2 = yPos + 28;

                if (x >= button_x1 && x <= button_x2 && y >= button_y1 && y <= button_y2) {
                    touched_slot = i;
                    break;
                }
            }
        }

        if (touched_slot < 0) {
            return;
        }

        current_submenu_index = touched_slot;
        last_interaction_time = millis();
        displaySubmenu();
        delay(200);

        if (other_layer == OTHER_LAYER_HOME) {
            if (current_submenu_index == other_NUM_SUBMENU_ITEMS - 1) {
                in_sub_menu = false;
                feature_active = false;
                feature_exit_requested = false;
                displayMenu();
                handleButtons();
                is_main_menu = false;
            } else if (current_submenu_index == 0) {
                other_layer = OTHER_LAYER_IR;
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
                current_submenu_index = 0;
                updateActiveSubmenu();
                submenu_initialized = false;
                displaySubmenu();
            } else if (current_submenu_index == 1) {
                other_layer = OTHER_LAYER_RFID;
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
                current_submenu_index = 0;
                updateActiveSubmenu();
                submenu_initialized = false;
                displaySubmenu();
            } else if (current_submenu_index == 2) {   // BadUSB (USB-C ducky)
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
                runBadUsbFeature();
            }
        } else if (other_layer == OTHER_LAYER_IR) {
            if (current_submenu_index == ir_NUM_SUBMENU_ITEMS - 1) {
                other_layer = OTHER_LAYER_HOME;
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
                current_submenu_index = 0;
                feature_active = false;
                feature_exit_requested = false;
                updateActiveSubmenu();
                submenu_initialized = false;
                displaySubmenu();
                is_main_menu = false;
            } else if (current_submenu_index == 0) {
                current_submenu_index = 0;
                in_sub_menu = true;
                feature_active = true;
                feature_exit_requested = false;
                IRRemoteFeature::setup();
                while (current_submenu_index == 0 && !feature_exit_requested) {
                    current_submenu_index = 0;
                    in_sub_menu = true;
                    IRRemoteFeature::loop();
                    if (featureExitButtonPressed()) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                        while (featureExitButtonPressed()) {
                        }
                        break;
                    }
                }
                if (feature_exit_requested) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                }
            } else if (current_submenu_index == 1) {
                current_submenu_index = 1;
                in_sub_menu = true;
                feature_active = true;
                feature_exit_requested = false;
                IRSavedProfile::setup();
                while (current_submenu_index == 1 && !feature_exit_requested) {
                    current_submenu_index = 1;
                    in_sub_menu = true;
                    IRSavedProfile::loop();
                    if (featureExitButtonPressed()) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                        while (featureExitButtonPressed()) {
                        }
                        break;
                    }
                }
                if (feature_exit_requested) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                }
            } else if (current_submenu_index == 2) {
                current_submenu_index = 2;
                in_sub_menu = true;
                feature_active = true;
                feature_exit_requested = false;
                IRUniversalController::setup();
                while (current_submenu_index == 2 && !feature_exit_requested) {
                    current_submenu_index = 2;
                    in_sub_menu = true;
                    IRUniversalController::loop();
                    if (feature_exit_requested) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                        while (featureExitButtonPressed()) {
                        }
                        break;
                    }
                }
                if (feature_exit_requested) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                }
            } else if (current_submenu_index == 3) {
                current_submenu_index = 3;
                in_sub_menu = true;
                feature_active = true;
                feature_exit_requested = false;
                IRTvBGone::setup();
                while (current_submenu_index == 3 && !feature_exit_requested) {
                    current_submenu_index = 3;
                    in_sub_menu = true;
                    IRTvBGone::loop();
                    if (featureExitButtonPressed()) {
                        in_sub_menu = true;
                        is_main_menu = false;
                        submenu_initialized = false;
                        feature_active = false;
                        feature_exit_requested = false;
                        displaySubmenu();
                        delay(200);
                        while (featureExitButtonPressed()) {
                        }
                        break;
                    }
                }
                if (feature_exit_requested) {
                    in_sub_menu = true;
                    is_main_menu = false;
                    submenu_initialized = false;
                    feature_active = false;
                    feature_exit_requested = false;
                    displaySubmenu();
                    delay(200);
                }
            } else if (current_submenu_index == 4) {
                runFxFeature(FxIrAnalyze::setup, FxIrAnalyze::loop, FxIrAnalyze::exit);
            } else if (current_submenu_index == 5) {
                runFxFeature(FxIrBrute::setup, FxIrBrute::loop, FxIrBrute::exit);
            } else if (current_submenu_index == 6) {
                runFxFeature(FxAcRemote::setup, FxAcRemote::loop, FxAcRemote::exit);
            }
        } else if (other_layer == OTHER_LAYER_RFID) {
            const int fc = pagedFeatureCount();
            if (current_submenu_index == fc) {                   // footer left
                if (rfid_page == 0) {                            // Main Menu -> Other home
                    other_layer = OTHER_LAYER_HOME;
                    other_menu_grid_initialized = false;
                    last_other_menu_index = -1;
                    current_submenu_index = 0;
                    updateActiveSubmenu();
                    submenu_initialized = false;
                    displaySubmenu();
                    is_main_menu = false;
                } else {                                         // Prev Page
                    rfid_page--;
                    current_submenu_index = 0;
                    applyRfidSubmenuPage();
                    displaySubmenu();
                    delay(150);
                }
            } else if (pagedHasNextPage() && current_submenu_index == fc + 1) {
                rfid_page++;                                     // Next Page
                current_submenu_index = 0;
                applyRfidSubmenuPage();
                displaySubmenu();
                delay(150);
            } else {
                otherRfidSelect(current_submenu_index);
            }
        } else if (other_layer == OTHER_LAYER_GPS) {
            if (current_submenu_index == gps_NUM_SUBMENU_ITEMS - 1) {
                other_layer = OTHER_LAYER_HOME;
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
                current_submenu_index = 0;
                updateActiveSubmenu();
                submenu_initialized = false;
                displaySubmenu();
                is_main_menu = false;
            } else {
                otherGpsPlaceholderAction(current_submenu_index);
            }
        }
    }
}

// RESET menu entry: brief notice then hardware restart.
static void doDeviceReset() {
  feature_active = false;
  feature_exit_requested = false;
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(UI_ICON, TFT_BLACK);
  tft.drawString("Resetting...", tft.width() / 2, tft.height() / 2, 2);
  tft.setTextDatum(TL_DATUM);
  delay(600);
  ESP.restart();
}

void handleAboutPage() {
  feature_active = true;
  feature_exit_requested = false;

  tft.fillScreen(UI_BG);
  currentBatteryVoltage = readBatteryVoltage();
  drawStatusBar(currentBatteryVoltage, true);

  tft.setTextDatum(TL_DATUM);
  tft.setTextSize(1);

  tft.setTextFont(2);
  tft.setTextColor(UI_ICON, UI_BG);
  tft.setCursor(16, 40);
  tftPrintObf(OBF_PN, sizeof(OBF_PN));

  tft.setTextFont(1);
  tft.setTextColor(UI_DIM_TEXT, UI_BG);
  tft.setCursor(16, 60);
  tft.print("by ");
  tftPrintObf(OBF_DN, sizeof(OBF_DN));
  tft.print(" - ");
  tft.print(ESP32DIV_VERSION);

  tft.drawFastHLine(12, 78, 216, UI_LINE);

  const int xLabel = 16;
  const int xValue = 80;
  int y = 96;
  const int step = 22;

  tft.setTextColor(UI_DIM_TEXT, UI_BG);
  tft.setCursor(xLabel, y);
  tft.print("Board");
  tft.setTextColor(UI_TEXT, UI_BG);
  tft.setCursor(xValue, y);
  tft.print(ESP32DIV_BOARD_NAME);
  y += step;

  tft.setTextColor(UI_DIM_TEXT, UI_BG);
  tft.setCursor(xLabel, y);
  tft.print("Mail");
  tft.setTextColor(UI_TEXT, UI_BG);
  tft.setCursor(xValue, y);
  tftPrintObf(OBF_EM, sizeof(OBF_EM));
  y += step;

  tft.setTextColor(UI_DIM_TEXT, UI_BG);
  tft.setCursor(xLabel, y);
  tft.print("GitHub");
  tft.setTextColor(UI_TEXT, UI_BG);
  tft.setCursor(xValue, y);
  tftPrintObf(OBF_GH, sizeof(OBF_GH));
  y += step;

  tft.setTextColor(UI_DIM_TEXT, UI_BG);
  tft.setCursor(xLabel, y);
  tft.print("Web");
  tft.setTextColor(UI_TEXT, UI_BG);
  tft.setCursor(xValue, y);
  tftPrintObf(OBF_WB, sizeof(OBF_WB));

  tft.setTextColor(UI_DIM_TEXT, UI_BG);
  tft.setCursor(16, 300);
  tft.print("SELECT / tap to go back");

  while (!feature_exit_requested) {
    if (isButtonPressed(BTN_SELECT) || isButtonPressed(BTN_LEFT)) {
      last_interaction_time = millis();
      feature_exit_requested = true;
      delay(200);
      break;
    }

    int x, ty;
    if (readTouchXY(x, ty)) {
      last_interaction_time = millis();
      feature_exit_requested = true;
      delay(200);
      break;
    }

    delay(20);
  }

  feature_active = false;
  feature_exit_requested = false;
  in_sub_menu = false;
  submenu_initialized = false;

  menu_initialized = false;
  last_menu_index = -1;
  is_main_menu = false;
  displayMenu();
}

void handleSettingsSubmenuButtons() {

  feature_active = true;
  feature_exit_requested = false;

  AppSettingsUI::setup();
  while (!feature_exit_requested) {
    AppSettingsUI::loop();
  }

  feature_active = false;
  feature_exit_requested = false;

  in_sub_menu = false;
  submenu_initialized = false;

  menu_initialized = false;
  last_menu_index = -1;
  is_main_menu = false;
  displayMenu();
}

// Activate the highlighted main-menu item.
static void activateMainSelection() {
    if (current_menu_index == 3) {
        handleSettingsSubmenuButtons();
    } else if (current_menu_index == 7) {
        doDeviceReset();
    } else {
        updateActiveSubmenu();
        if (active_submenu_items && active_submenu_size > 0) {
            current_submenu_index = 0;
            if (current_menu_index == 0) {
                // Entering the WiFi submenu: free the shared radio from BLE so every
                // WiFi scan/monitor/beacon works. Safe/idempotent if BLE is already down.
                // in_sub_menu becomes true below, so the BLE background scanner won't
                // re-init BLE for the whole WiFi session.
                bleStackShutdown();
            }
            if (current_menu_index == 2) {
                other_layer = OTHER_LAYER_HOME;
                other_menu_grid_initialized = false;
                last_other_menu_index = -1;
            }
            in_sub_menu = true;
            submenu_initialized = false;
            displaySubmenu();
        }
        if (is_main_menu) { is_main_menu = false; displayMenu(); }
        else              { is_main_menu = true; }
    }
}

void handleButtons() {
    if (in_sub_menu) {
        switch (current_menu_index) {

            case 0: handleWiFiSubmenuButtons(); break;
            case 1: handleNRFSubmenuButtons(); break;
            case 2: handleOtherSubmenuButtons(); break;
            case 3: /* Settings: full-screen AppSettings, not list submenu */ break;
            case 4: handleBluetoothSubmenuButtons(); break;
            case 5: handleSubGHzSubmenuButtons(); break;
            case 6: handleToolsSubmenuButtons(); break;
            default: break;
        }
    } else {

        if (isButtonPressed(BTN_UP) && !is_main_menu) {
            current_menu_index--;
            if (current_menu_index < 0) current_menu_index = NUM_MENU_ITEMS - 1;
            last_interaction_time = millis();
            displayMenu();
            delay(200);
        }

        if (isButtonPressed(BTN_DOWN) && !is_main_menu) {
            current_menu_index++;
            if (current_menu_index >= NUM_MENU_ITEMS) current_menu_index = 0;
            last_interaction_time = millis();
            displayMenu();
            delay(200);
        }

        if (isButtonPressed(BTN_LEFT) && !is_main_menu) {
            int row = current_menu_index % 4;
            if (current_menu_index >= 4)      current_menu_index = row;
            else if (current_menu_index == 0) current_menu_index = 3;
            else                              current_menu_index = row - 1;
            last_interaction_time = millis();
            displayMenu();
            delay(200);
        }

        if (isButtonPressed(BTN_RIGHT) && !is_main_menu) {
            int row = current_menu_index % 4;
            if (current_menu_index < 4)       current_menu_index = row + 4;
            else if (current_menu_index == 7) current_menu_index = 0;
            else                              current_menu_index = row + 5;
            last_interaction_time = millis();
            displayMenu();
            delay(200);
        }

        if (isButtonPressed(BTN_SELECT)) {
            last_interaction_time = millis();
            delay(200);
            activateMainSelection();
        }

        static unsigned long lastTouchTime = 0;
        const unsigned long touchFeedbackDelay = 100;

        if (!feature_active && (millis() - lastTouchTime >= touchFeedbackDelay)) {
            int x, y;
            if (!readTouchXY(x, y)) { return; }
            delay(10);

            for (int i = 0; i < NUM_MENU_ITEMS; i++) {
                int column = i / 4;
                int row = i % 4;
                int x_position = (column == 0) ? MENU_COL0_X : MENU_COL1_X;
                int y_position = MENU_ROW0_Y + row * MENU_ROWH;

                int button_x1 = x_position;
                int button_y1 = y_position;
                int button_x2 = x_position + MENU_COLW;
                int button_y2 = y_position + MENU_CELLH;

                if (x >= button_x1 && x <= button_x2 && y >= button_y1 && y <= button_y2) {
                    current_menu_index = i;
                    last_interaction_time = millis();
                    displayMenu();

                    unsigned long startTime = millis();
                    while (isTouchDownDismiss() && (millis() - startTime < touchFeedbackDelay)) {
                        delay(10);
                    }

                    if (isTouchDownDismiss()) {
                        activateMainSelection();
                    }
                    delay(200);
                    break;
                }
            }
        }
    }
}

// ───────── Boot: theme-coloured skull that laughs twice, then the menu ─────────
// Blit a 1-bpp bitmap scaled to an arbitrary dest size (source-driven, fast:
// only "on" pixels are drawn; adjacent dest rects tile exactly, no gaps).
static void drawBmpFit(const unsigned char* bmp, int x0, int y0,
                       int w, int h, int dw, int dh, uint16_t col) {
  const int bw = (w + 7) / 8;
  for (int j = 0; j < h; j++) {
    const int dy0 = j * dh / h, dyh = (j + 1) * dh / h - dy0;
    const unsigned char* row = bmp + j * bw;
    for (int i = 0; i < w; i++) {
      if (pgm_read_byte(row + (i >> 3)) & (0x80 >> (i & 7))) {
        const int dx0 = i * dw / w, dxw = (i + 1) * dw / w - dx0;
        tft.fillRect(x0 + dx0, y0 + dy0, dxw > 0 ? dxw : 1, dyh > 0 ? dyh : 1, col);
      }
    }
  }
}

static void bootAsciiSkull() {
  static const unsigned char* const frames[10] = {
    bitmap_icon_skull_loading_1, bitmap_icon_skull_loading_2, bitmap_icon_skull_loading_3,
    bitmap_icon_skull_loading_4, bitmap_icon_skull_loading_5, bitmap_icon_skull_loading_6,
    bitmap_icon_skull_loading_7, bitmap_icon_skull_loading_8, bitmap_icon_skull_loading_9,
    bitmap_icon_skull_loading_10
  };
  const int sw = 100, sh = 120;                    // source size
  const int dw = 140, dh = 168;                    // a bit smaller again, centered
  const int bx = (tft.width()  - dw) / 2;
  const int by = (tft.height() - dh) / 2;

  tft.fillScreen(TFT_BLACK);
  for (int loop = 0; loop < 2; loop++) {           // laugh twice
    for (int f = 0; f < 10; f++) {
      tft.fillRect(bx, by, dw, dh, TFT_BLACK);
      drawBmpFit(frames[f], bx, by, sw, sh, dw, dh, UI_ICON);
      delay(75);
    }
  }
}

void setup() {
  Serial.begin(115200);
#if defined(ARDUINO_USB_CDC_ON_BOOT) && ARDUINO_USB_CDC_ON_BOOT
  // Native USB CDC: never let a Serial write block the UI when a host (e.g. the
  // Arduino Serial Monitor) opens/closes the port slowly -> no frozen screen.
  Serial.setTxTimeoutMs(0);
#endif
  delay(50);
  Serial.println("[boot] start");

  Remote::begin();   // USB screen-mirror + control bridge (raises baud to 921600)

#if !BOARD_HAS_ESP32S3
  // Weak USB / backlight load can brownout classic ESP32 during intro.
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);
#endif

  tft.init();
  tft.setRotation(TFT_ROTATION);

  ledcSetup(PWM_CHANNEL, PWM_FREQ, PWM_RESOLUTION);
  ledcAttachPin(BACKLIGHT_PIN, PWM_CHANNEL);
  setBrightness(80);

  applyThemeToPalette(settings().theme);

  tft.fillScreen(TFT_BLACK);

  initSDCard();

#if BOARD_HAS_ESP32S3
  settingsLoad();
#else
  // Avoid SD mount via settingsLoad on v1 (same crash as step 3).
  settingsApplyBoardTouchDefaults();
  Serial.println("[boot] settings defaults (v1, SD deferred)");
#endif
  applyThemeToPalette(settings().theme);
  setBrightness(settings().brightness);

  // Boot animation: ASCII skeleton reveal, then hex mesh grows from the centre
  // outward until it fills the screen; runs straight into the main menu.
  bootAsciiSkull();

#if HAS_PCF8574_BUTTONS
  if (!initPcf8574Buttons()) {
    Serial.println("PCF8574 buttons unavailable");
  }
#else
  Serial.println("PCF8574 buttons disabled for this board");
#endif

  // BLE is initialized lazily (only when a BLE feature is entered), NOT at boot — on
  // ESP32 the WiFi and BLE share one radio, and a BLE stack up at boot starves WiFi
  // (scan/monitor/beacon return nothing). WiFi features call bleStackShutdown() first.
  Serial.println("[boot] BLE deferred (lazy init) so WiFi has the radio");

#if FEATURE_BLE_DUCKY
  Ducky::setup();
#endif

#if BOARD_HAS_ESP32S3
  WifiScan::startBackgroundScanner();
  BleScan::startBackgroundScanner();
  startStatusBarTask();
#else
  // Keep boot lightweight on ESP32 — status bar updates from loop() instead.
#endif

  menu_initialized = false;
  currentBatteryVoltage = readBatteryVoltage();
  displayMenu();
  drawStatusBar(currentBatteryVoltage, false);

  setupTouchscreen();

  last_interaction_time = millis();
  Serial.println("[boot] ready");
}

void loop() {
  applyThemeToPalette(settings().theme);
  handleButtons();
  updateStatusBar();
}
