#include <Arduino.h>
#include <Wire.h>
#include <TFT_eSPI.h>

#ifndef TOUCH_SDA
#define TOUCH_SDA 16
#define TOUCH_SCL 15
#define TOUCH_RST 18
#define TOUCH_INT 17
#endif

namespace {
constexpr uint8_t kTouchAddress = 0x38;
constexpr int kScreenW = 240;
constexpr int kScreenH = 320;
constexpr int kHeaderH = 42;
constexpr int kNavY = 278;
constexpr uint16_t C_BG = 0x0841;
constexpr uint16_t C_PANEL = 0x10A2;
constexpr uint16_t C_PANEL2 = 0x18E3;
constexpr uint16_t C_ACCENT = 0x07FF;
constexpr uint16_t C_GREEN = 0x3DCA;
constexpr uint16_t C_AMBER = 0xFDC0;
constexpr uint16_t C_TEXT = 0xFFFF;
constexpr uint16_t C_MUTED = 0x9CF3;

TFT_eSPI tft;
enum class Page : uint8_t { Home, Engines, Midi, XY, Settings };
Page page = Page::Home;
bool touchWasDown = false;
uint32_t lastTouchAt = 0;
int xyX = 120;
int xyY = 170;

const char* pageName(Page p) {
  switch (p) {
    case Page::Home: return "OVERVIEW";
    case Page::Engines: return "ENGINE LIBRARY";
    case Page::Midi: return "MIDI MONITOR";
    case Page::XY: return "XY CONTROL";
    case Page::Settings: return "SETTINGS";
  }
  return "NEXUS-1";
}

void textAt(const String& s, int x, int y, uint8_t size, uint16_t color) {
  tft.setTextSize(size);
  tft.setTextColor(color, C_PANEL);
  tft.setCursor(x, y);
  tft.print(s);
}

void panel(int x, int y, int w, int h, uint16_t color = C_PANEL) {
  tft.fillRoundRect(x, y, w, h, 9, color);
}

void header() {
  tft.fillRect(0, 0, kScreenW, kHeaderH, 0x0000);
  tft.setTextColor(C_ACCENT, 0x0000);
  tft.setTextSize(2);
  tft.setCursor(12, 8);
  tft.print("NEXUS-1");
  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, 0x0000);
  tft.setCursor(145, 15);
  tft.print("TRIAL 0.1");
  tft.drawFastHLine(0, kHeaderH - 1, kScreenW, C_ACCENT);
}

void nav() {
  tft.fillRect(0, kNavY, kScreenW, kScreenH - kNavY, 0x0000);
  const char* labels[] = {"HOME", "ENG", "MIDI", "XY", "SET"};
  const Page pages[] = {Page::Home, Page::Engines, Page::Midi, Page::XY, Page::Settings};
  for (int i = 0; i < 5; ++i) {
    const int x = i * 48;
    const bool active = page == pages[i];
    if (active) tft.fillRoundRect(x + 2, kNavY + 4, 44, 34, 6, C_PANEL2);
    tft.setTextSize(1);
    tft.setTextColor(active ? C_ACCENT : C_MUTED, active ? C_PANEL2 : 0x0000);
    int tw = tft.textWidth(labels[i]);
    tft.setCursor(x + (48 - tw) / 2, kNavY + 17);
    tft.print(labels[i]);
  }
}

void drawHome() {
  panel(10, 54, 220, 75);
  tft.setTextColor(C_MUTED, C_PANEL);
  tft.setTextSize(1);
  tft.setCursor(22, 66);
  tft.print("FM1 CONNECTION");
  tft.setTextColor(C_AMBER, C_PANEL);
  tft.setTextSize(2);
  tft.setCursor(22, 86);
  tft.print("LINK PENDING");
  tft.setTextColor(C_MUTED, C_PANEL);
  tft.setTextSize(1);
  tft.setCursor(22, 111);
  tft.print("USB-MIDI integration is next");

  panel(10, 139, 105, 62);
  tft.setTextColor(C_ACCENT, C_PANEL);
  tft.setTextSize(2);
  tft.setCursor(22, 151);
  tft.print("00");
  tft.setTextColor(C_MUTED, C_PANEL);
  tft.setTextSize(1);
  tft.setCursor(22, 179);
  tft.print("ENGINES");

  panel(125, 139, 105, 62);
  tft.setTextColor(C_ACCENT, C_PANEL);
  tft.setTextSize(2);
  tft.setCursor(137, 151);
  tft.print("MIDI");
  tft.setTextColor(C_MUTED, C_PANEL);
  tft.setCursor(137, 179);
  tft.print("TOOLS");

  panel(10, 211, 220, 54);
  tft.setTextColor(C_GREEN, C_PANEL);
  tft.setTextSize(1);
  tft.setCursor(22, 222);
  tft.print("DISPLAY + TOUCH");
  tft.setTextColor(C_TEXT, C_PANEL);
  tft.setCursor(22, 240);
  tft.print("NEXUS interface is running");
}

void drawEngines() {
  panel(10, 54, 220, 44);
  tft.setTextColor(C_TEXT, C_PANEL);
  tft.setTextSize(2);
  tft.setCursor(20, 67);
  tft.print("ENGINE LIBRARY");
  const char* lines[] = {
    "FM1 engine discovery",
    "Install compatible modules",
    "Switch active engine",
    "Manage presets and backups"
  };
  for (int i = 0; i < 4; ++i) {
    panel(10, 108 + i * 39, 220, 32);
    tft.setTextColor(C_ACCENT, C_PANEL);
    tft.setTextSize(1);
    tft.setCursor(20, 120 + i * 39);
    tft.print(lines[i]);
  }
  tft.setTextColor(C_AMBER, C_BG);
  tft.setCursor(13, 270);
  tft.print("Awaiting FM1 protocol connection");
}

void drawMidi() {
  panel(10, 54, 220, 48);
  tft.setTextColor(C_TEXT, C_PANEL);
  tft.setTextSize(2);
  tft.setCursor(20, 69);
  tft.print("MIDI MONITOR");
  panel(10, 112, 220, 135);
  tft.setTextColor(C_MUTED, C_PANEL);
  tft.setTextSize(1);
  tft.setCursor(20, 127);
  tft.print("INPUT  |  CHANNEL  |  DATA");
  tft.drawFastHLine(20, 144, 200, C_MUTED);
  tft.setTextColor(C_AMBER, C_PANEL);
  tft.setCursor(20, 164);
  tft.print("No MIDI stream connected");
  tft.setTextColor(C_MUTED, C_PANEL);
  tft.setCursor(20, 190);
  tft.print("Live USB host parser will");
  tft.setCursor(20, 205);
  tft.print("be enabled in the next stage.");
}

void drawXY() {
  panel(10, 54, 220, 48);
  tft.setTextColor(C_TEXT, C_PANEL);
  tft.setTextSize(2);
  tft.setCursor(20, 69);
  tft.print("XY CONTROLLER");
  const int x = 20, y = 116, w = 200, h = 145;
  tft.fillRoundRect(x, y, w, h, 8, 0x0000);
  for (int i = 1; i < 4; ++i) {
    tft.drawFastVLine(x + i * w / 4, y + 8, h - 16, 0x39E7);
    tft.drawFastHLine(x + 8, y + i * h / 4, w - 16, 0x39E7);
  }
  tft.drawRoundRect(x, y, w, h, 8, C_ACCENT);
  tft.fillCircle(xyX, xyY, 8, C_ACCENT);
  tft.drawCircle(xyX, xyY, 11, C_TEXT);
  tft.setTextColor(C_MUTED, C_BG);
  tft.setTextSize(1);
  tft.setCursor(15, 266);
  tft.print("Touch pad to move control point (local test)");
}

void drawSettings() {
  panel(10, 54, 220, 48);
  tft.setTextColor(C_TEXT, C_PANEL);
  tft.setTextSize(2);
  tft.setCursor(20, 69);
  tft.print("SETTINGS");
  const char* lines[] = {
    "Board: DIYMORE ES3C28P",
    "Display: 240 x 320",
    "Touch: FT6336 capacitive",
    "Profile: compact portrait",
    "Build: NEXUS-1 trial 0.1"
  };
  for (int i = 0; i < 5; ++i) {
    panel(10, 113 + i * 30, 220, 24);
    tft.setTextColor(i == 0 ? C_GREEN : C_MUTED, C_PANEL);
    tft.setTextSize(1);
    tft.setCursor(18, 121 + i * 30);
    tft.print(lines[i]);
  }
}

void drawPage() {
  tft.fillScreen(C_BG);
  header();
  switch (page) {
    case Page::Home: drawHome(); break;
    case Page::Engines: drawEngines(); break;
    case Page::Midi: drawMidi(); break;
    case Page::XY: drawXY(); break;
    case Page::Settings: drawSettings(); break;
  }
  nav();
  Serial.printf("[NEXUS-1] page=%s\n", pageName(page));
}

bool readTouch(int& x, int& y) {
  Wire.beginTransmission(kTouchAddress);
  Wire.write(0x02);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(kTouchAddress, (uint8_t)13) != 13) {
    return false;
  }
  uint8_t r[13];
  for (uint8_t& b : r) b = Wire.read();
  const uint8_t count = r[0] & 0x0F;
  if (!count) return false;
  const uint8_t* p = r + 1;
  if ((p[0] >> 6) == 1) return false;
  x = ((p[0] & 0x0F) << 8) | p[1];
  y = ((p[2] & 0x0F) << 8) | p[3];
  x = constrain(x, 0, kScreenW - 1);
  y = constrain(y, 0, kScreenH - 1);
  return true;
}

void handleTap(int x, int y) {
  if (y >= kNavY) {
    const int slot = x / 48;
    const Page pages[] = {Page::Home, Page::Engines, Page::Midi, Page::XY, Page::Settings};
    if (slot >= 0 && slot < 5 && page != pages[slot]) {
      page = pages[slot];
      drawPage();
    }
    return;
  }
  if (page == Page::XY && y >= 116 && y <= 261 && x >= 20 && x <= 220) {
    xyX = x;
    xyY = y;
    drawPage();
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(250);
  Serial.println("\nNEXUS-1 Trial Firmware v0.1");

  pinMode(TOUCH_RST, OUTPUT);
  digitalWrite(TOUCH_RST, LOW);
  delay(10);
  digitalWrite(TOUCH_RST, HIGH);
  delay(300);
  Wire.begin(TOUCH_SDA, TOUCH_SCL, 400000);

  tft.init();
  tft.setRotation(0);
  tft.fillScreen(TFT_BLACK);
  drawPage();
  Serial.println("[NEXUS-1] Display and touch UI initialised");
}

void loop() {
  int x = 0, y = 0;
  const bool down = readTouch(x, y);
  const uint32_t now = millis();
  if (down && !touchWasDown && now - lastTouchAt > 180) {
    lastTouchAt = now;
    handleTap(x, y);
  }
  touchWasDown = down;
  delay(12);
}
