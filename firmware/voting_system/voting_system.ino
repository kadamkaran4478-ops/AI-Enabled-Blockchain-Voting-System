/*
 * ═══════════════════════════════════════════════════════════════
 *   Blockchain Voting System — Simplified ESP32 Firmware
 * ═══════════════════════════════════════════════════════════════
 *
 *  Hardware:
 *    - ESP32 Dev Board
 *    - ILI9341 320×240 TFT Display (SPI)
 *    - XPT2046 Touchscreen Controller
 *    - R307 / AS608 Fingerprint Sensor (UART on Serial2)
 *
 *  Libraries Required (install via Arduino Library Manager):
 *    - TFT_eSPI           (configure pins in User_Setup.h)
 *    - ArduinoJson        (v6+)
 *    - Adafruit_Fingerprint
 *    - Preferences        (built-in ESP32)
 *
 *  Fingerprint Wiring:
 *    Sensor TX  → ESP32 GPIO 16 (RX2)
 *    Sensor RX  → ESP32 GPIO 17 (TX2)
 *    VCC → 3.3V,  GND → GND
 *
 *  Flow:
 *    Scan Finger → Candidates → Tap to Vote → Done
 *    No admin menu on device. Registration from web admin panel only.
 *
 *  The ESP32 talks to a Node.js backend over WiFi (HTTP).
 * ═══════════════════════════════════════════════════════════════
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>
#include <SPI.h>
#include <Adafruit_Fingerprint.h>
#include <Preferences.h>

// ─── USER CONFIG ─────────────────────────────────────────────
const char* WIFI_SSID     = "Poco";
const char* WIFI_PASSWORD = "12345678";
const char* SERVER_IP     = "10.192.167.220";  // Auto-updated: current PC IP
const int   SERVER_PORT   = 3000;

// Fingerprint sensor on Serial2
#define FP_RX_PIN 17  // ESP32 RX2 receives from sensor TX
#define FP_TX_PIN 16  // ESP32 TX2 sends to sensor RX

// ─── Display & Touch ─────────────────────────────────────────
TFT_eSPI tft = TFT_eSPI();
Preferences prefs;

// ─── Display Configuration ──────────────────────────────────
// Change SCREEN_ROTATION if your display content appears
// upside down (try 0), sideways (try 1 or 3), or clipped.
// Values: 0, 1, 2, 3
#define SCREEN_ROTATION 2   // Portrait 240×320

// Physical screen dimensions (do not change for ILI9341)
#define SCREEN_W 240
#define SCREEN_H 320

// Safe margins — keeps UI content away from display edges
// Increase these if content is clipped on your specific panel
#define MARGIN_TOP    4
#define MARGIN_BOTTOM 6
#define MARGIN_LEFT   4
#define MARGIN_RIGHT  4
#define SAFE_W (SCREEN_W - MARGIN_LEFT - MARGIN_RIGHT)
#define SAFE_H (SCREEN_H - MARGIN_TOP - MARGIN_BOTTOM)

// ─── Fingerprint Configuration ──────────────────────────────
// Security level: 1=lowest (most permissive) to 5=highest (strictest).
// Default sensor level is 5, which is too strict for most R307/AS608 clones.
// Level 2 is recommended for reliable real-world matching.
#define FP_SECURITY_LEVEL 2
#define FP_MIN_CONFIDENCE 20   // Minimum confidence score to accept a match
#define FP_VERIFY_RETRIES 3    // Number of image capture attempts during verification

// ─── Fingerprint Sensor ──────────────────────────────────────
HardwareSerial fpSerial(2);  // Serial2
Adafruit_Fingerprint finger = Adafruit_Fingerprint(&fpSerial);

// ─── App State ───────────────────────────────────────────────
enum Screen {
  SCREEN_HOME,            // "Scan Your Fingerprint to Vote"
  SCREEN_CANDIDATES,      // One button per candidate
  SCREEN_SUCCESS,         // "Vote Recorded!"
  SCREEN_ALREADY_VOTED,   // "You have already voted"
  SCREEN_ERROR,           // Error message
  SCREEN_ENROLLING        // Server-triggered enrollment
};

Screen currentScreen = SCREEN_HOME;

// Error/status auto-return timer
unsigned long statusShownTime = 0;
const unsigned long STATUS_DISPLAY_MS = 3000;  // 3 seconds then go home

// Voter info (after fingerprint auth)
String voterId = "";
String voterName = "";
int    voterFingerprintId = -1;

// Candidates
struct Candidate {
  int    id;
  String name;
  int    voteCount;
};

Candidate candidates[10];
int candidateCount = 0;
int selectedCandidate = -1;

// Result data
String resultMessage = "";
String txHash = "";

// Server enrollment state
int serverEnrollId = -1;
String serverEnrollName = "";
String serverEnrollUserId = "";

// Timing
unsigned long lastScanTime = 0;
unsigned long lastServerPoll = 0;
const unsigned long SERVER_POLL_INTERVAL = 3000;
unsigned long lastFpAnimTime = 0;
int fpAnimFrame = 0;
unsigned long lastHeartbeat = 0;
const unsigned long HEARTBEAT_INTERVAL = 5000;
bool fpSensorConnected = false;

// Touch debounce
unsigned long lastTouchTime = 0;
const unsigned long DEBOUNCE_MS = 300;

// Touch calibration stored in NVS (disabled — no touch controller)
// bool touchCalibrated = false;

// ─── Premium Dark Theme Colors ──────────────────────────────
#define BG_COLOR       0x0841   // Deep dark blue-black
#define BG_DARK        0x0000   // Pure black
#define CARD_COLOR     0x18C3   // Elevated card surface
#define CARD_HOVER     0x2965   // Lighter card hover
#define PRIMARY_COLOR  0x5ADF   // Vivid indigo-blue
#define PRIMARY_LIGHT  0x741F   // Lighter indigo
#define SUCCESS_COLOR  0x2E8B   // Emerald green
#define SUCCESS_LIGHT  0x47ED   // Light green
#define ERROR_COLOR    0xF186   // Soft red-pink
#define WARNING_COLOR  0xFCC0   // Warm amber
#define TEXT_COLOR     0xFFFF   // Pure white
#define TEXT_DIM       0x9CF3   // Soft gray text
#define TEXT_MUTED     0x6B6D   // Very dim text
#define ACCENT_PURPLE  0xA11F   // Rich purple
#define ACCENT_TEAL    0x2F1C   // Deep teal
#define ACCENT_CYAN    0x067F   // Bright cyan
#define GOLD_COLOR     0xFE60   // Gold for highlights
#define DIVIDER_COLOR  0x1082   // Subtle divider line

// ═══════════════════════════════════════════════════════════════
//   Helpers
// ═══════════════════════════════════════════════════════════════

String serverUrl(String path) {
  return "http://" + String(SERVER_IP) + ":" + String(SERVER_PORT) + path;
}

void drawCenteredText(const char* text, int y, uint16_t color, int fontSize) {
  tft.setTextColor(color, BG_COLOR);
  tft.setTextSize(fontSize);
  int16_t tw = tft.textWidth(text);
  int16_t x = (SCREEN_W - tw) / 2;
  if (x < 0) x = 0;
  tft.setCursor(x, y);
  tft.print(text);
}

void drawButton(int x, int y, int w, int h, const char* label, uint16_t bgColor, uint16_t textColor) {
  // Shadow
  tft.fillRoundRect(x + 2, y + 2, w, h, 8, BG_DARK);
  // Button body
  tft.fillRoundRect(x, y, w, h, 8, bgColor);
  // Highlight line on top
  tft.drawFastHLine(x + 4, y + 1, w - 8, textColor);
  // Label
  tft.setTextColor(textColor);
  tft.setTextSize(1);
  int16_t tw = tft.textWidth(label);
  int16_t tx = x + (w - tw) / 2;
  int16_t ty = y + (h - 8) / 2;
  tft.setCursor(tx, ty);
  tft.print(label);
}

void drawGradientLine(int x, int y, int w, uint16_t color1, uint16_t color2) {
  int half = w / 2;
  for (int i = 0; i < w; i++) {
    uint16_t color = (i < half) ? color1 : color2;
    tft.drawPixel(x + i, y, color);
  }
}

void drawHeaderBar(const char* title, uint16_t accentColor) {
  tft.fillRect(0, 0, SCREEN_W, 3, accentColor);
  drawCenteredText(title, 10, accentColor, 2);
  drawGradientLine(40, 30, SCREEN_W - 80, accentColor, ACCENT_PURPLE);
  tft.drawFastHLine(40, 31, SCREEN_W - 80, DIVIDER_COLOR);
}

bool isTouched(int tx, int ty, int bx, int by, int bw, int bh) {
  return (tx >= bx && tx <= bx + bw && ty >= by && ty <= by + bh);
}

// Touch calibration removed — display has no XPT2046 touch controller.
// Candidate selection is done via fingerprint sensor taps.

// ═══════════════════════════════════════════════════════════════
//   SCREEN: Home — "Scan Your Fingerprint to Vote"
// ═══════════════════════════════════════════════════════════════

void drawHomeScreen() {
  tft.fillScreen(TFT_BLACK);
  delay(20);
  tft.fillScreen(BG_COLOR);

  // Top accent gradient strip
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 4, PRIMARY_COLOR);
  tft.fillRect(0, MARGIN_TOP + 4, SCREEN_W, 1, ACCENT_PURPLE);

  // Branding title
  drawCenteredText("SECURE E-VOTE", MARGIN_TOP + 12, PRIMARY_COLOR, 2);
  drawGradientLine(20, MARGIN_TOP + 32, SCREEN_W - 40, PRIMARY_COLOR, ACCENT_PURPLE);
  drawCenteredText("Blockchain Powered", MARGIN_TOP + 38, TEXT_MUTED, 1);

  // Decorative fingerprint icon — repositioned with margins
  int cx = SCREEN_W / 2;
  int cy = MARGIN_TOP + 100;

  // Outer glow ring
  tft.drawCircle(cx, cy, 44, DIVIDER_COLOR);
  tft.drawCircle(cx, cy, 40, ACCENT_TEAL);
  tft.drawCircle(cx, cy, 38, PRIMARY_COLOR);
  tft.drawCircle(cx, cy, 36, PRIMARY_COLOR);

  // Inner fingerprint pattern
  for (int i = -18; i <= 18; i += 4) {
    int halfW = sqrt(max(0, 26 * 26 - i * i));
    for (int px = -halfW; px <= halfW; px++) {
      int wave = sin((float)(px + cx) * 0.2) * 2;
      tft.drawPixel(cx + px, cy + i + wave, TEXT_DIM);
    }
  }
  tft.fillCircle(cx, cy, 4, ACCENT_CYAN);
  tft.drawCircle(cx, cy, 8, ACCENT_CYAN);

  // Instruction text
  drawCenteredText("Scan Your", MARGIN_TOP + 164, TEXT_COLOR, 2);
  drawCenteredText("Fingerprint to Vote", MARGIN_TOP + 184, TEXT_COLOR, 2);

  // Decorative divider
  drawGradientLine(40, MARGIN_TOP + 210, SCREEN_W - 80, ACCENT_TEAL, ACCENT_PURPLE);
  drawCenteredText("Place finger on sensor", MARGIN_TOP + 220, TEXT_DIM, 1);

  // WiFi & status bar at bottom (with safe margin)
  int barY = SCREEN_H - MARGIN_BOTTOM - 18;
  tft.fillRect(0, barY, SCREEN_W, 18, BG_DARK);
  tft.drawFastHLine(0, barY, SCREEN_W, DIVIDER_COLOR);
  tft.setTextSize(1);
  if (WiFi.status() == WL_CONNECTED) {
    tft.setTextColor(SUCCESS_COLOR, BG_DARK);
    tft.setCursor(8, barY + 5);
    tft.print("WiFi OK");
  } else {
    tft.setTextColor(ERROR_COLOR, BG_DARK);
    tft.setCursor(8, barY + 5);
    tft.print("No WiFi");
  }
  tft.setTextColor(TEXT_MUTED, BG_DARK);
  tft.setCursor(SCREEN_W - 108, barY + 5);
  tft.print("Ethereum Blockchain");
}

void animateFingerprintPulse() {
  unsigned long now = millis();
  if (now - lastFpAnimTime < 600) return;
  lastFpAnimTime = now;

  int cx = SCREEN_W / 2;
  int cy = MARGIN_TOP + 100;
  fpAnimFrame = (fpAnimFrame + 1) % 4;

  uint16_t colors[] = {PRIMARY_COLOR, ACCENT_TEAL, ACCENT_PURPLE, ACCENT_CYAN};
  int radii[] = {48, 52, 56, 60};

  // Clear previous rings
  for (int r = 47; r <= 63; r++) {
    tft.drawCircle(cx, cy, r, BG_COLOR);
  }

  // Draw current expanding ring
  tft.drawCircle(cx, cy, radii[fpAnimFrame], colors[fpAnimFrame]);

  // Pulse center dot
  uint16_t dotColor = (fpAnimFrame % 2 == 0) ? ACCENT_CYAN : PRIMARY_COLOR;
  tft.fillCircle(cx, cy, 5, dotColor);
}

// ═══════════════════════════════════════════════════════════════
//   SCREEN: Candidates — One button per candidate
// ═══════════════════════════════════════════════════════════════

void fetchCandidates() {
  // Show loading
  tft.fillScreen(BG_COLOR);
  tft.fillRect(0, 0, SCREEN_W, 3, PRIMARY_COLOR);
  drawCenteredText("Loading Candidates...", 150, TEXT_DIM, 1);

  HTTPClient http;
  http.begin(serverUrl("/api/candidates"));
  int httpCode = http.GET();
  String response = http.getString();
  http.end();

  if (httpCode == 200) {
    StaticJsonDocument<2048> doc;
    deserializeJson(doc, response);
    JsonArray arr = doc["candidates"].as<JsonArray>();
    candidateCount = 0;
    for (JsonObject c : arr) {
      if (candidateCount >= 10) break;
      candidates[candidateCount].id = c["id"].as<int>();
      candidates[candidateCount].name = c["name"].as<String>();
      candidates[candidateCount].voteCount = c["voteCount"].as<int>();
      candidateCount++;
    }
    selectedCandidate = 0;  // Highlight first candidate by default
    currentScreen = SCREEN_CANDIDATES;
    drawCandidateScreen();
  } else {
    resultMessage = "Failed to load candidates";
    currentScreen = SCREEN_ERROR;
    drawErrorScreen(resultMessage);
  }
}

void drawCandidateScreen() {
  tft.fillScreen(BG_COLOR);

  // Top accent strip
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 3, PRIMARY_COLOR);

  // Voter name at top
  tft.setTextSize(1);
  tft.setTextColor(TEXT_MUTED);
  tft.setCursor(MARGIN_LEFT + 4, MARGIN_TOP + 6);
  tft.print("Voter: ");
  tft.setTextColor(ACCENT_CYAN);
  tft.print(voterName.c_str());

  // Title
  drawCenteredText("SELECT CANDIDATE", MARGIN_TOP + 20, PRIMARY_COLOR, 2);
  tft.drawFastHLine(15, MARGIN_TOP + 38, SCREEN_W - 30, DIVIDER_COLOR);

  // Candidate cards
  int btnHeight = 40;
  int startY = MARGIN_TOP + 42;
  int gap = 4;
  int maxBottomY = SCREEN_H - MARGIN_BOTTOM - 50;  // Leave room for instructions

  uint16_t accentColors[] = {PRIMARY_COLOR, ACCENT_PURPLE, ACCENT_TEAL, SUCCESS_COLOR, WARNING_COLOR};

  for (int i = 0; i < candidateCount; i++) {
    int by = startY + i * (btnHeight + gap);
    if (by + btnHeight > maxBottomY) break;

    bool isSelected = (i == selectedCandidate);

    // Card shadow
    tft.fillRoundRect(MARGIN_LEFT + 4, by + 2, SCREEN_W - MARGIN_LEFT - MARGIN_RIGHT - 6, btnHeight, 8, BG_DARK);
    // Card body — highlighted if selected
    uint16_t cardBg = isSelected ? CARD_HOVER : CARD_COLOR;
    tft.fillRoundRect(MARGIN_LEFT + 2, by, SCREEN_W - MARGIN_LEFT - MARGIN_RIGHT - 4, btnHeight, 8, cardBg);
    // Left accent stripe — bright if selected
    uint16_t stripeColor = isSelected ? GOLD_COLOR : accentColors[i % 5];
    tft.fillRoundRect(MARGIN_LEFT + 2, by, 4, btnHeight, 2, stripeColor);

    // Selection indicator
    if (isSelected) {
      // Draw bright border around selected card
      tft.drawRoundRect(MARGIN_LEFT + 1, by - 1, SCREEN_W - MARGIN_LEFT - MARGIN_RIGHT - 2, btnHeight + 2, 8, GOLD_COLOR);
      tft.drawRoundRect(MARGIN_LEFT + 2, by, SCREEN_W - MARGIN_LEFT - MARGIN_RIGHT - 4, btnHeight, 8, GOLD_COLOR);
    }

    // Candidate number badge
    uint16_t badgeColor = isSelected ? GOLD_COLOR : accentColors[i % 5];
    tft.fillRoundRect(MARGIN_LEFT + 12, by + 7, 24, 24, 6, badgeColor);
    tft.setTextColor(isSelected ? BG_DARK : TEXT_COLOR);
    tft.setTextSize(2);
    tft.setCursor(MARGIN_LEFT + 18, by + 11);
    tft.print(i + 1);

    // Candidate name
    tft.setTextSize(2);
    tft.setTextColor(isSelected ? GOLD_COLOR : TEXT_COLOR);
    tft.setCursor(MARGIN_LEFT + 44, by + 12);
    tft.print(candidates[i].name.c_str());

    // Arrow or check mark
    tft.setTextSize(1);
    tft.setTextColor(isSelected ? GOLD_COLOR : TEXT_DIM);
    tft.setCursor(SCREEN_W - MARGIN_RIGHT - 16, by + 16);
    tft.print(isSelected ? "*" : ">");
  }

  // Instructions at bottom
  int instY = SCREEN_H - MARGIN_BOTTOM - 38;
  tft.fillRect(0, instY - 2, SCREEN_W, 40, BG_COLOR);
  tft.drawFastHLine(20, instY - 2, SCREEN_W - 40, DIVIDER_COLOR);
  drawCenteredText("Tap sensor = Next", instY + 4, ACCENT_CYAN, 1);
  drawCenteredText("Hold 2sec  = Confirm Vote", instY + 18, SUCCESS_COLOR, 1);
}

// Redraw just the selection highlight (faster than full redraw)
void updateCandidateHighlight(int oldIdx, int newIdx) {
  int btnHeight = 40;
  int startY = MARGIN_TOP + 42;
  int gap = 4;
  uint16_t accentColors[] = {PRIMARY_COLOR, ACCENT_PURPLE, ACCENT_TEAL, SUCCESS_COLOR, WARNING_COLOR};

  // Un-highlight old
  if (oldIdx >= 0 && oldIdx < candidateCount) {
    int by = startY + oldIdx * (btnHeight + gap);
    int bx = MARGIN_LEFT + 2;
    int bw = SCREEN_W - MARGIN_LEFT - MARGIN_RIGHT - 4;

    // Clear border
    tft.drawRoundRect(MARGIN_LEFT + 1, by - 1, bw + 2, btnHeight + 2, 8, BG_COLOR);
    // Redraw card body normal
    tft.fillRoundRect(bx, by, bw, btnHeight, 8, CARD_COLOR);
    tft.fillRoundRect(bx, by, 4, btnHeight, 2, accentColors[oldIdx % 5]);
    // Badge
    tft.fillRoundRect(MARGIN_LEFT + 12, by + 7, 24, 24, 6, accentColors[oldIdx % 5]);
    tft.setTextColor(TEXT_COLOR);
    tft.setTextSize(2);
    tft.setCursor(MARGIN_LEFT + 18, by + 11);
    tft.print(oldIdx + 1);
    // Name
    tft.setTextColor(TEXT_COLOR);
    tft.setCursor(MARGIN_LEFT + 44, by + 12);
    tft.print(candidates[oldIdx].name.c_str());
    // Arrow
    tft.setTextSize(1);
    tft.setTextColor(TEXT_DIM);
    tft.setCursor(SCREEN_W - MARGIN_RIGHT - 16, by + 16);
    tft.print(">");
  }

  // Highlight new
  if (newIdx >= 0 && newIdx < candidateCount) {
    int by = startY + newIdx * (btnHeight + gap);
    int bx = MARGIN_LEFT + 2;
    int bw = SCREEN_W - MARGIN_LEFT - MARGIN_RIGHT - 4;

    // Bright border
    tft.drawRoundRect(MARGIN_LEFT + 1, by - 1, bw + 2, btnHeight + 2, 8, GOLD_COLOR);
    tft.drawRoundRect(bx, by, bw, btnHeight, 8, GOLD_COLOR);
    // Card body highlighted
    tft.fillRoundRect(bx + 1, by + 1, bw - 2, btnHeight - 2, 7, CARD_HOVER);
    tft.fillRoundRect(bx, by, 4, btnHeight, 2, GOLD_COLOR);
    // Badge
    tft.fillRoundRect(MARGIN_LEFT + 12, by + 7, 24, 24, 6, GOLD_COLOR);
    tft.setTextColor(BG_DARK);
    tft.setTextSize(2);
    tft.setCursor(MARGIN_LEFT + 18, by + 11);
    tft.print(newIdx + 1);
    // Name
    tft.setTextColor(GOLD_COLOR);
    tft.setCursor(MARGIN_LEFT + 44, by + 12);
    tft.print(candidates[newIdx].name.c_str());
    // Star
    tft.setTextSize(1);
    tft.setTextColor(GOLD_COLOR);
    tft.setCursor(SCREEN_W - MARGIN_RIGHT - 16, by + 16);
    tft.print("*");
  }
}

// ═══════════════════════════════════════════════════════════════
//   Submit Vote — Direct (no confirmation screen)
// ═══════════════════════════════════════════════════════════════

void submitVote() {
  tft.fillScreen(BG_COLOR);
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 3, ACCENT_CYAN);

  drawCenteredText("SUBMITTING VOTE", MARGIN_TOP + 76, PRIMARY_COLOR, 2);
  tft.drawFastHLine(60, MARGIN_TOP + 98, SCREEN_W - 120, DIVIDER_COLOR);
  drawCenteredText("Recording on blockchain...", MARGIN_TOP + 111, TEXT_DIM, 1);

  // Animated blocks
  int bx = SCREEN_W / 2 - 40;
  for (int i = 0; i < 4; i++) {
    tft.fillRoundRect(bx + i * 22, MARGIN_TOP + 136, 18, 18, 4, (i % 2 == 0) ? PRIMARY_COLOR : ACCENT_PURPLE);
    delay(200);
  }

  drawCenteredText("Please wait...", MARGIN_TOP + 170, TEXT_MUTED, 1);

  HTTPClient http;
  http.begin(serverUrl("/api/vote"));
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-Secret", "voting-esp32-secret-key-2024");

  StaticJsonDocument<256> doc;
  doc["voterId"] = voterId;
  doc["candidateId"] = selectedCandidate;
  String body;
  serializeJson(doc, body);

  int httpCode = http.POST(body);
  String response = http.getString();
  http.end();

  if (httpCode == 200) {
    StaticJsonDocument<512> resDoc;
    deserializeJson(resDoc, response);
    txHash = resDoc["transactionHash"].as<String>();
    String candName = resDoc["candidate"]["name"].as<String>();

    currentScreen = SCREEN_SUCCESS;
    drawSuccessScreen(candName);
  } else if (httpCode == 403) {
    currentScreen = SCREEN_ALREADY_VOTED;
    drawAlreadyVotedScreen();
  } else {
    resultMessage = "Vote failed!";
    currentScreen = SCREEN_ERROR;
    drawErrorScreen(resultMessage);
  }
}

// ═══════════════════════════════════════════════════════════════
//   SCREEN: Success — "Vote Recorded!"
// ═══════════════════════════════════════════════════════════════

void drawSuccessScreen(String candidateName) {
  tft.fillScreen(BG_COLOR);

  // Top accent — green success
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 3, SUCCESS_COLOR);

  // Large check circle
  int cx = SCREEN_W / 2;
  int cyIcon = MARGIN_TOP + 50;
  tft.fillCircle(cx, cyIcon, 34, SUCCESS_COLOR);
  tft.fillCircle(cx, cyIcon, 30, BG_COLOR);
  tft.fillCircle(cx, cyIcon, 28, SUCCESS_COLOR);
  tft.setTextColor(BG_COLOR);
  tft.setTextSize(3);
  tft.setCursor(cx - 12, cyIcon - 11);
  tft.print("OK");

  // Success text
  drawCenteredText("VOTE RECORDED!", MARGIN_TOP + 96, SUCCESS_COLOR, 2);
  tft.drawFastHLine(20, MARGIN_TOP + 116, SCREEN_W - 40, SUCCESS_COLOR);

  // Candidate info card
  tft.fillRoundRect(12, MARGIN_TOP + 124, SCREEN_W - 24, 38, 8, CARD_COLOR);
  tft.drawRoundRect(12, MARGIN_TOP + 124, SCREEN_W - 24, 38, 8, SUCCESS_COLOR);
  drawCenteredText("Your vote:", MARGIN_TOP + 128, TEXT_DIM, 1);
  drawCenteredText(candidateName.c_str(), MARGIN_TOP + 140, TEXT_COLOR, 2);

  // TX hash display
  if (txHash.length() > 10) {
    tft.fillRoundRect(8, MARGIN_TOP + 170, SCREEN_W - 16, 16, 4, CARD_COLOR);
    tft.setTextSize(1);
    tft.setTextColor(TEXT_MUTED);
    tft.setCursor(12, MARGIN_TOP + 174);
    tft.print("TX:");
    tft.setTextColor(ACCENT_CYAN);
    String shortHash = txHash.substring(0, 10) + "..." + txHash.substring(txHash.length() - 6);
    tft.print(shortHash.c_str());
  }

  // Voter name
  String voterStr = "Voter: " + voterName;
  drawCenteredText(voterStr.c_str(), MARGIN_TOP + 196, TEXT_MUTED, 1);

  drawCenteredText("Ethereum Blockchain", MARGIN_TOP + 212, TEXT_MUTED, 1);

  int dividerY = SCREEN_H - MARGIN_BOTTOM - 30;
  tft.drawFastHLine(40, dividerY, SCREEN_W - 80, DIVIDER_COLOR);
  drawCenteredText("Returning home in 3s...", dividerY + 10, TEXT_DIM, 1);

  statusShownTime = millis();
}

// ═══════════════════════════════════════════════════════════════
//   SCREEN: Already Voted
// ═══════════════════════════════════════════════════════════════

void drawAlreadyVotedScreen() {
  tft.fillScreen(BG_COLOR);

  // Top accent — amber warning
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 3, WARNING_COLOR);

  // Warning icon
  int cx = SCREEN_W / 2;
  int cyIcon = MARGIN_TOP + 55;
  tft.fillCircle(cx, cyIcon, 32, WARNING_COLOR);
  tft.fillCircle(cx, cyIcon, 27, BG_COLOR);
  tft.fillCircle(cx, cyIcon, 25, WARNING_COLOR);
  tft.setTextColor(BG_COLOR);
  tft.setTextSize(3);
  tft.setCursor(cx - 7, cyIcon - 12);
  tft.print("!");

  drawCenteredText("ALREADY VOTED", MARGIN_TOP + 100, WARNING_COLOR, 2);

  // Voter info card
  tft.fillRoundRect(25, MARGIN_TOP + 126, SCREEN_W - 50, 28, 6, CARD_COLOR);
  drawCenteredText(voterName.c_str(), MARGIN_TOP + 133, TEXT_COLOR, 1);

  drawCenteredText("has already cast a vote.", MARGIN_TOP + 166, TEXT_DIM, 1);
  drawCenteredText("Each voter can only", MARGIN_TOP + 182, TEXT_MUTED, 1);
  drawCenteredText("vote once.", MARGIN_TOP + 196, TEXT_MUTED, 1);

  int dividerY = SCREEN_H - MARGIN_BOTTOM - 30;
  tft.drawFastHLine(40, dividerY, SCREEN_W - 80, DIVIDER_COLOR);
  drawCenteredText("Returning home in 3s...", dividerY + 10, TEXT_DIM, 1);

  statusShownTime = millis();
}

// ═══════════════════════════════════════════════════════════════
//   SCREEN: Error
// ═══════════════════════════════════════════════════════════════

void drawErrorScreen(String msg) {
  tft.fillScreen(BG_COLOR);

  // Top accent — red
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 3, ERROR_COLOR);

  // Error icon
  int cx = SCREEN_W / 2;
  int cyIcon = MARGIN_TOP + 55;
  tft.fillCircle(cx, cyIcon, 32, ERROR_COLOR);
  tft.fillCircle(cx, cyIcon, 27, BG_COLOR);
  tft.fillCircle(cx, cyIcon, 25, ERROR_COLOR);
  tft.setTextColor(TEXT_COLOR);
  tft.setTextSize(3);
  tft.setCursor(cx - 7, cyIcon - 12);
  tft.print("X");

  drawCenteredText("ERROR", MARGIN_TOP + 100, ERROR_COLOR, 2);

  // Error message card
  tft.fillRoundRect(12, MARGIN_TOP + 126, SCREEN_W - 24, 28, 6, CARD_COLOR);
  drawCenteredText(msg.c_str(), MARGIN_TOP + 134, TEXT_DIM, 1);

  int dividerY = SCREEN_H - MARGIN_BOTTOM - 30;
  tft.drawFastHLine(40, dividerY, SCREEN_W - 80, DIVIDER_COLOR);
  drawCenteredText("Returning home in 3s...", dividerY + 10, TEXT_MUTED, 1);

  statusShownTime = millis();
}

// ═══════════════════════════════════════════════════════════════
//   SCREEN: Enrolling (Server-triggered from browser)
// ═══════════════════════════════════════════════════════════════

void drawEnrollingScreen() {
  tft.fillScreen(BG_COLOR);
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 3, GOLD_COLOR);

  drawCenteredText("ENROLLING", MARGIN_TOP + 8, GOLD_COLOR, 2);
  tft.drawFastHLine(30, MARGIN_TOP + 28, SCREEN_W - 60, DIVIDER_COLOR);
  drawCenteredText("Requested from admin panel", MARGIN_TOP + 34, TEXT_MUTED, 1);

  // Voter info card
  tft.fillRoundRect(15, MARGIN_TOP + 48, SCREEN_W - 30, 38, 8, CARD_COLOR);
  tft.drawRoundRect(15, MARGIN_TOP + 48, SCREEN_W - 30, 38, 8, ACCENT_CYAN);
  drawCenteredText(serverEnrollName.c_str(), MARGIN_TOP + 54, TEXT_COLOR, 2);
  String idStr = "ID: " + serverEnrollUserId;
  drawCenteredText(idStr.c_str(), MARGIN_TOP + 74, TEXT_DIM, 1);

  // Fingerprint icon
  int cx = SCREEN_W / 2;
  int cy = MARGIN_TOP + 125;
  tft.drawCircle(cx, cy, 28, GOLD_COLOR);
  tft.drawCircle(cx, cy, 26, GOLD_COLOR);
  for (int i = -12; i <= 12; i += 5) {
    int halfW = sqrt(max(0, 15 * 15 - i * i));
    tft.drawFastHLine(cx - halfW, cy + i, halfW * 2, TEXT_DIM);
  }
  tft.fillCircle(cx, cy, 3, ACCENT_CYAN);

  drawCenteredText("Place finger on", MARGIN_TOP + 164, TEXT_COLOR, 2);
  drawCenteredText("sensor", MARGIN_TOP + 184, TEXT_COLOR, 2);
  drawCenteredText("Hold steady...", MARGIN_TOP + 204, TEXT_DIM, 1);

  int cancelY = SCREEN_H - MARGIN_BOTTOM - 28;
  drawButton(MARGIN_LEFT + 6, cancelY, 100, 22, "CANCEL", ERROR_COLOR, TEXT_COLOR);
}

// ═══════════════════════════════════════════════════════════════
//   Fingerprint Functions
// ═══════════════════════════════════════════════════════════════

bool initFingerprint() {
  fpSerial.begin(57600, SERIAL_8N1, FP_RX_PIN, FP_TX_PIN);
  finger.begin(57600);
  delay(300);

  bool found = false;

  if (finger.verifyPassword()) {
    Serial.println("Fingerprint sensor OK (57600 baud)");
    found = true;
  } else {
    // Fallback: try 9600 baud
    fpSerial.end();
    delay(100);
    fpSerial.begin(9600, SERIAL_8N1, FP_RX_PIN, FP_TX_PIN);
    finger.begin(9600);
    delay(300);

    if (finger.verifyPassword()) {
      Serial.println("Fingerprint sensor OK (9600 baud)");
      found = true;
    }
  }

  if (!found) {
    Serial.println("Fingerprint sensor NOT found!");
    Serial.println("  Check wiring: Sensor TX -> GPIO17, Sensor RX -> GPIO16");
    return false;
  }

  // ── Read and log sensor parameters ──
  finger.getParameters();
  Serial.printf("  Capacity: %d templates\n", finger.capacity);
  Serial.printf("  Packet size: %d\n", finger.packet_len);

  finger.getTemplateCount();
  Serial.printf("  Stored templates: %d\n", finger.templateCount);

  // ── Set security level for better match tolerance ──
  // R307/AS608 default is level 5 (strictest) which causes
  // frequent false rejections. Level 2 is practical.
  uint8_t setResult = finger.setSecurityLevel(FP_SECURITY_LEVEL);
  if (setResult == FINGERPRINT_OK) {
    Serial.printf("  Security level set to: %d (1=low, 5=high)\n", FP_SECURITY_LEVEL);
  } else {
    Serial.printf("  WARNING: Failed to set security level (error: 0x%02X)\n", setResult);
    Serial.println("  Sensor will use its default security level");
  }

  // ── Verify which template slots have data ──
  // This helps diagnose "old fingerprints not found" issues
  Serial.println("  Checking stored template slots:");
  int foundSlots = 0;
  for (int i = 1; i <= 10; i++) {
    uint8_t loadResult = finger.loadModel(i);
    if (loadResult == FINGERPRINT_OK) {
      Serial.printf("    Slot %d: HAS template\n", i);
      foundSlots++;
    } else {
      Serial.printf("    Slot %d: empty\n", i);
    }
  }
  Serial.printf("  Found %d templates in slots 1-10\n", foundSlots);
  if (foundSlots == 0 && finger.templateCount == 0) {
    Serial.println("  *** WARNING: Sensor has NO stored fingerprints! ***");
    Serial.println("  *** Old fingerprints may have been lost. Re-enroll required. ***");
  }

  return true;
}

// Fingerprint verification with retry logic.
// IMPORTANT: Never call fingerFastSearch AND fingerSearch on the same capture —
// AS608/R307 clone sensors corrupt the char buffer, producing error 0x17.
// Each attempt does a fresh capture + single search method.
// Returns: >0 = matched fingerprint ID, -1 = no finger, -2 = not matched
int checkFingerprint() {
  // First check: is there even a finger on the sensor?
  uint8_t p = finger.getImage();
  if (p == FINGERPRINT_NOFINGER) return -1;
  if (p != FINGERPRINT_OK) return -1;

  Serial.println("[FP] Finger detected! Starting verification...");

  // Try multiple times with fresh captures each time
  for (int attempt = 1; attempt <= 5; attempt++) {

    if (attempt > 1) {
      delay(300);  // Let sensor settle between attempts
      p = finger.getImage();
      if (p != FINGERPRINT_OK) {
        Serial.printf("[FP] Attempt %d: capture failed (0x%02X)\n", attempt, p);
        continue;
      }
    }

    delay(50);

    // Convert captured image to template in char buffer 1
    p = finger.image2Tz(1);
    if (p != FINGERPRINT_OK) {
      Serial.printf("[FP] Attempt %d: image2Tz failed (0x%02X)\n", attempt, p);
      continue;
    }

    // Use ONLY fingerFastSearch — do NOT call fingerSearch on same capture
    p = finger.fingerFastSearch();
    if (p == FINGERPRINT_OK) {
      Serial.printf("[FP] Attempt %d: MATCH! ID=%d, confidence=%d\n",
                    attempt, finger.fingerID, finger.confidence);
      if (finger.confidence >= FP_MIN_CONFIDENCE) {
        return finger.fingerID;
      }
      Serial.printf("[FP] Confidence %d too low (min=%d)\n", finger.confidence, FP_MIN_CONFIDENCE);
    } else {
      Serial.printf("[FP] Attempt %d: fastSearch=0x%02X\n", attempt, p);
    }

    // If fast search failed, do a FRESH capture for full search
    delay(200);
    p = finger.getImage();
    if (p != FINGERPRINT_OK) continue;
    
    p = finger.image2Tz(1);
    if (p != FINGERPRINT_OK) continue;

    p = finger.fingerSearch();
    if (p == FINGERPRINT_OK) {
      Serial.printf("[FP] Attempt %d: MATCH (full)! ID=%d, confidence=%d\n",
                    attempt, finger.fingerID, finger.confidence);
      if (finger.confidence >= FP_MIN_CONFIDENCE) {
        return finger.fingerID;
      }
    } else {
      Serial.printf("[FP] Attempt %d: fullSearch=0x%02X\n", attempt, p);
    }
  }

  Serial.println("[FP] All attempts failed — fingerprint not recognized");
  return -2;
}

// Authenticate fingerprint with server
void authenticateFingerprint(int fpId) {
  tft.fillScreen(BG_COLOR);
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 3, ACCENT_CYAN);
  drawCenteredText("VERIFYING", MARGIN_TOP + 96, PRIMARY_COLOR, 2);
  drawCenteredText("Authenticating...", MARGIN_TOP + 121, TEXT_DIM, 1);

  // Animated dots
  for (int i = 0; i < 3; i++) {
    tft.fillCircle(SCREEN_W / 2 - 15 + i * 15, MARGIN_TOP + 151, 4, (i == 0) ? PRIMARY_COLOR : TEXT_DIM);
  }

  HTTPClient http;
  http.begin(serverUrl("/api/auth/fingerprint"));
  http.addHeader("Content-Type", "application/json");

  StaticJsonDocument<128> doc;
  doc["fingerprintId"] = fpId;
  String body;
  serializeJson(doc, body);

  int httpCode = http.POST(body);
  String response = http.getString();
  http.end();

  Serial.printf("[FP] Server auth response: HTTP %d for FP ID %d\n", httpCode, fpId);

  if (httpCode == 200) {
    StaticJsonDocument<512> resDoc;
    deserializeJson(resDoc, response);
    voterId = resDoc["voter"]["voterId"].as<String>();
    voterName = resDoc["voter"]["name"].as<String>();
    voterFingerprintId = fpId;

    Serial.printf("[FP] Auth OK: %s (%s)\n", voterName.c_str(), voterId.c_str());

    // Go straight to candidate selection
    fetchCandidates();
  } else if (httpCode == 403) {
    StaticJsonDocument<512> resDoc;
    deserializeJson(resDoc, response);
    voterName = resDoc["voter"]["name"].as<String>();
    voterId = resDoc["voter"]["voterId"].as<String>();

    currentScreen = SCREEN_ALREADY_VOTED;
    drawAlreadyVotedScreen();
  } else if (httpCode == 404) {
    // Finger matched on sensor at this ID, but no voter with this ID in the server database.
    // This means the sensor's stored slot doesn't match voters.json — needs re-enrollment.
    Serial.printf("[FP] *** MISMATCH: Sensor matched ID %d but fp_%d is NOT registered on server! ***\n", fpId, fpId);
    Serial.println("[FP] *** The old fingerprint needs to be re-enrolled via admin panel. ***");

    String errMsg = "Not registered (ID:" + String(fpId) + ")";
    resultMessage = errMsg;
    currentScreen = SCREEN_ERROR;
    drawErrorScreen("Re-enroll from admin panel");
  } else {
    resultMessage = "Auth failed!";
    currentScreen = SCREEN_ERROR;
    drawErrorScreen(resultMessage);
  }
}

// ═══════════════════════════════════════════════════════════════
//   Server-Triggered Enrollment
// ═══════════════════════════════════════════════════════════════

void pollServerForEnrollment() {
  unsigned long now = millis();
  if (now - lastServerPoll < SERVER_POLL_INTERVAL) return;
  lastServerPoll = now;

  HTTPClient http;
  http.begin(serverUrl("/api/enroll/pending"));
  http.setTimeout(3000);
  int httpCode = http.GET();
  String response = http.getString();
  http.end();

  if (httpCode != 200) return;

  StaticJsonDocument<512> doc;
  DeserializationError err = deserializeJson(doc, response);
  if (err) return;

  bool hasPending = doc["hasPending"].as<bool>();
  if (!hasPending) return;

  // We have a pending enrollment from the browser!
  serverEnrollId = doc["enrollment"]["id"].as<int>();
  serverEnrollName = doc["enrollment"]["name"].as<String>();
  serverEnrollUserId = doc["enrollment"]["userId"].as<String>();

  Serial.printf("Server enrollment request: %s (ID: %s, enrollment #%d)\n",
                serverEnrollName.c_str(), serverEnrollUserId.c_str(), serverEnrollId);

  currentScreen = SCREEN_ENROLLING;
  executeServerEnrollment();
}

int getNextEnrollSlot() {
  // Use the sensor's actual capacity (R307 = 127 or 162, not hardcoded 126)
  int maxSlots = finger.capacity;
  if (maxSlots <= 0) maxSlots = 162;  // Safe fallback for R307/AS608

  Serial.printf("[FP] Finding next empty slot (scanning 1 to %d)...\n", maxSlots);
  for (int i = 1; i <= maxSlots; i++) {
    uint8_t p = finger.loadModel(i);
    if (p != FINGERPRINT_OK) {
      Serial.printf("[FP] Next empty slot: %d\n", i);
      return i;  // Empty slot
    }
  }
  return -1;  // All full
}

void executeServerEnrollment() {
  int slot = getNextEnrollSlot();
  if (slot < 0) {
    reportEnrollmentComplete(false, -1, "Sensor memory full");
    drawErrorScreen("Sensor memory full!");
    currentScreen = SCREEN_ERROR;
    return;
  }

  drawEnrollingScreen();

  Serial.printf("Server enrollment: enrolling '%s' at slot %d\n", serverEnrollName.c_str(), slot);

  unsigned long startTime = millis();
  int p = -1;

  // Step 1: Capture first image — press firmly with center of fingertip
  Serial.println("[ENROLL] Step 1: Waiting for first finger capture...");
  while (p != FINGERPRINT_OK) {
    p = finger.getImage();
    if (p == FINGERPRINT_OK) {
      Serial.println("[ENROLL] Image 1 captured OK");
    } else if (p == FINGERPRINT_NOFINGER) {
      if (millis() - startTime > 60000) {
        reportEnrollmentComplete(false, -1, "Timeout - no finger detected");
        drawErrorScreen("Timeout!");
        currentScreen = SCREEN_ERROR;
        return;
      }
      delay(100);
    } else {
      delay(100);
    }
  }

  p = finger.image2Tz(1);
  if (p != FINGERPRINT_OK) {
    Serial.printf("[ENROLL] image2Tz(1) failed: 0x%02X\n", p);
    reportEnrollmentComplete(false, -1, "Image processing failed");
    drawErrorScreen("Image processing failed");
    currentScreen = SCREEN_ERROR;
    return;
  }
  Serial.println("[ENROLL] image2Tz(1) OK — template in buffer 1");

  // Step 2: Remove finger
  tft.fillScreen(BG_COLOR);
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 4, GOLD_COLOR);
  drawCenteredText("Step 1 captured!", MARGIN_TOP + 70, SUCCESS_COLOR, 2);
  drawCenteredText("Remove finger, then", MARGIN_TOP + 110, TEXT_COLOR, 2);
  drawCenteredText("place it again", MARGIN_TOP + 132, TEXT_COLOR, 2);

  delay(1000);
  p = 0;
  while (p != FINGERPRINT_NOFINGER) {
    p = finger.getImage();
    delay(100);
  }

  // Step 3: Place same finger again
  tft.fillScreen(BG_COLOR);
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 4, GOLD_COLOR);
  drawCenteredText("Place SAME finger", MARGIN_TOP + 70, TEXT_COLOR, 2);
  drawCenteredText("again on sensor", MARGIN_TOP + 95, TEXT_COLOR, 2);
  drawCenteredText(String("for " + serverEnrollName).c_str(), MARGIN_TOP + 130, ACCENT_CYAN, 1);

  Serial.println("[ENROLL] Step 3: Waiting for second finger capture...");
  p = -1;
  startTime = millis();
  while (p != FINGERPRINT_OK) {
    p = finger.getImage();
    if (p == FINGERPRINT_NOFINGER) {
      if (millis() - startTime > 30000) {
        reportEnrollmentComplete(false, -1, "Timeout on second scan");
        drawErrorScreen("Timeout!");
        currentScreen = SCREEN_ERROR;
        return;
      }
      delay(100);
    } else if (p != FINGERPRINT_OK) {
      delay(100);
    }
  }

  p = finger.image2Tz(2);
  if (p != FINGERPRINT_OK) {
    Serial.printf("[ENROLL] image2Tz(2) failed: 0x%02X\n", p);
    reportEnrollmentComplete(false, -1, "Image processing failed");
    drawErrorScreen("Image processing failed");
    currentScreen = SCREEN_ERROR;
    return;
  }
  Serial.println("[ENROLL] image2Tz(2) OK — template in buffer 2");

  // Step 4: Create model from buffers 1 and 2
  p = finger.createModel();
  if (p != FINGERPRINT_OK) {
    Serial.printf("[ENROLL] createModel() failed: 0x%02X\n", p);
    reportEnrollmentComplete(false, -1, "Fingers did not match");
    drawErrorScreen("Fingers did not match!");
    currentScreen = SCREEN_ERROR;
    return;
  }
  Serial.println("[ENROLL] createModel() OK — model created");

  // Step 5: Store model
  p = finger.storeModel(slot);
  if (p != FINGERPRINT_OK) {
    Serial.printf("[ENROLL] storeModel(%d) FAILED: 0x%02X\n", slot, p);
    reportEnrollmentComplete(false, -1, "Storage failed");
    drawErrorScreen("Storage failed!");
    currentScreen = SCREEN_ERROR;
    return;
  }

  Serial.printf("[ENROLL] storeModel(%d) OK\n", slot);

  // Step 5b: Verify the template was actually stored by loading it back
  delay(200);
  p = finger.loadModel(slot);
  if (p != FINGERPRINT_OK) {
    Serial.printf("[ENROLL] WARNING: loadModel(%d) failed: 0x%02X — template may not be stored!\n", slot, p);
  } else {
    Serial.printf("[ENROLL] loadModel(%d) OK — template confirmed in flash\n", slot);
  }

  // Check template count increased
  finger.getTemplateCount();
  Serial.printf("[ENROLL] Sensor now has %d templates\n", finger.templateCount);

  // Step 5c: Immediate search test — re-capture and search while finger is still near
  // This is the critical test: can the sensor actually FIND what it just stored?
  tft.fillScreen(BG_COLOR);
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 4, ACCENT_CYAN);
  drawCenteredText("Verifying...", MARGIN_TOP + 70, TEXT_COLOR, 2);
  drawCenteredText("Keep finger on sensor", MARGIN_TOP + 100, TEXT_DIM, 1);

  delay(500);

  // Try to search for the just-enrolled fingerprint
  int verifiedSlot = slot;
  bool verified = false;
  
  // Try up to 5 times to verify
  for (int v = 0; v < 5; v++) {
    p = finger.getImage();
    if (p != FINGERPRINT_OK) {
      delay(300);
      continue;
    }

    p = finger.image2Tz(1);
    if (p != FINGERPRINT_OK) {
      delay(300);
      continue;
    }

    // Try fast search
    p = finger.fingerFastSearch();
    if (p == FINGERPRINT_OK && finger.confidence >= FP_MIN_CONFIDENCE) {
      verifiedSlot = finger.fingerID;
      Serial.printf("[ENROLL] VERIFIED (fast)! ID=%d, confidence=%d\n", verifiedSlot, finger.confidence);
      verified = true;
      break;
    }

    // Try full search
    p = finger.fingerSearch();
    if (p == FINGERPRINT_OK && finger.confidence >= FP_MIN_CONFIDENCE) {
      verifiedSlot = finger.fingerID;
      Serial.printf("[ENROLL] VERIFIED (full)! ID=%d, confidence=%d\n", verifiedSlot, finger.confidence);
      verified = true;
      break;
    }

    Serial.printf("[ENROLL] Verify attempt %d failed (0x%02X), retrying...\n", v + 1, p);
    delay(300);
  }

  if (!verified) {
    // Finger still on sensor but search fails — try asking to re-place
    Serial.println("[ENROLL] Direct verify failed. Asking to re-place finger...");

    tft.fillScreen(BG_COLOR);
    tft.fillRect(0, MARGIN_TOP, SCREEN_W, 4, WARNING_COLOR);
    drawCenteredText("Lift finger", MARGIN_TOP + 70, TEXT_COLOR, 2);
    drawCenteredText("then place again", MARGIN_TOP + 95, TEXT_DIM, 1);

    // Wait for finger lift
    unsigned long liftWait = millis();
    while (finger.getImage() != FINGERPRINT_NOFINGER && millis() - liftWait < 5000) {
      delay(100);
    }
    delay(500);

    // Wait for re-place
    drawCenteredText("Place finger now", MARGIN_TOP + 95, ACCENT_CYAN, 1);
    unsigned long verifyStart = millis();
    while (millis() - verifyStart < 10000) {
      p = finger.getImage();
      if (p == FINGERPRINT_OK) {
        p = finger.image2Tz(1);
        if (p == FINGERPRINT_OK) {
          p = finger.fingerFastSearch();
          if (p == FINGERPRINT_OK && finger.confidence >= FP_MIN_CONFIDENCE) {
            verifiedSlot = finger.fingerID;
            Serial.printf("[ENROLL] VERIFIED on re-place! ID=%d, confidence=%d\n",
                          verifiedSlot, finger.confidence);
            verified = true;
            break;
          }
        }
      }
      delay(100);
    }
  }

  int reportSlot = verified ? verifiedSlot : slot;

  if (verified && verifiedSlot != slot) {
    Serial.printf("[ENROLL] NOTE: Stored at slot %d but sensor matches at slot %d. Using %d.\n",
                  slot, verifiedSlot, verifiedSlot);
  }

  if (!verified) {
    // Enrollment failed — delete the bad template from sensor
    Serial.println("[ENROLL] *** ENROLLMENT VERIFICATION FAILED ***");
    Serial.println("[ENROLL] Deleting bad template from sensor...");
    finger.deleteModel(slot);

    reportEnrollmentComplete(false, -1, "Fingerprint quality too low - try again");
    
    tft.fillScreen(BG_COLOR);
    tft.fillRect(0, MARGIN_TOP, SCREEN_W, 4, ERROR_COLOR);
    drawCenteredText("ENROLL FAILED", MARGIN_TOP + 60, ERROR_COLOR, 2);
    drawCenteredText("Finger quality too low", MARGIN_TOP + 95, TEXT_DIM, 1);
    drawCenteredText("Tips:", MARGIN_TOP + 125, TEXT_COLOR, 1);
    drawCenteredText("- Clean & dry finger", MARGIN_TOP + 145, TEXT_DIM, 1);
    drawCenteredText("- Press firmly & flat", MARGIN_TOP + 160, TEXT_DIM, 1);
    drawCenteredText("- Try a different finger", MARGIN_TOP + 175, TEXT_DIM, 1);
    drawCenteredText("Returning home in 5s...", SCREEN_H - MARGIN_BOTTOM - 22, TEXT_MUTED, 1);
    
    delay(5000);
    goHome();
    return;
  }

  // Step 7: Report success to server with the VERIFIED slot ID
  reportEnrollmentComplete(true, reportSlot, "");

  // Show success on TFT
  tft.fillScreen(BG_COLOR);
  tft.fillRect(0, MARGIN_TOP, SCREEN_W, 4, SUCCESS_COLOR);

  int cx = SCREEN_W / 2;
  int cyIcon = MARGIN_TOP + 60;
  tft.fillCircle(cx, cyIcon, 32, SUCCESS_COLOR);
  tft.fillCircle(cx, cyIcon, 28, BG_COLOR);
  tft.fillCircle(cx, cyIcon, 26, SUCCESS_COLOR);
  tft.setTextColor(BG_COLOR); tft.setTextSize(2);
  tft.setCursor(cx - 12, cyIcon - 7); tft.print("OK");

  drawCenteredText("ENROLLED!", MARGIN_TOP + 105, SUCCESS_COLOR, 2);
  drawCenteredText(serverEnrollName.c_str(), MARGIN_TOP + 130, GOLD_COLOR, 2);
  String fpMsg = "Fingerprint ID: " + String(reportSlot);
  drawCenteredText(fpMsg.c_str(), MARGIN_TOP + 160, TEXT_DIM, 1);
  drawCenteredText("Registered via admin panel", MARGIN_TOP + 180, TEXT_MUTED, 1);

  int returnY = SCREEN_H - MARGIN_BOTTOM - 22;
  drawCenteredText("Returning home in 3s...", returnY, TEXT_DIM, 1);

  statusShownTime = millis();
  currentScreen = SCREEN_SUCCESS;
}

void reportEnrollmentComplete(bool success, int fpId, String errorMsg) {
  HTTPClient http;
  http.begin(serverUrl("/api/enroll/complete"));
  http.addHeader("Content-Type", "application/json");

  StaticJsonDocument<256> doc;
  doc["enrollmentId"] = serverEnrollId;
  doc["fingerprintId"] = fpId;
  doc["success"] = success;
  if (!success) {
    doc["error"] = errorMsg;
  }

  String body;
  serializeJson(doc, body);

  int httpCode = http.POST(body);
  if (httpCode == 200) {
    Serial.println("Enrollment completion reported to server");
  } else {
    Serial.printf("Failed to report enrollment: HTTP %d\n", httpCode);
  }
  http.end();

  // Reset server enrollment state
  serverEnrollId = -1;
  serverEnrollName = "";
  serverEnrollUserId = "";
}

// ═══════════════════════════════════════════════════════════════
//   Reset & WiFi
// ═══════════════════════════════════════════════════════════════

void goHome() {
  voterId = "";
  voterName = "";
  voterFingerprintId = -1;
  selectedCandidate = -1;
  txHash = "";
  resultMessage = "";
  currentScreen = SCREEN_HOME;
  drawHomeScreen();
}

void connectWiFi() {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(0x7BEF); tft.setTextSize(1);
  tft.setCursor(10, 10);
  tft.print("Connecting WiFi...");

  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true);
  delay(300);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("WiFi: %s\n", WIFI_SSID);

  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() != WL_CONNECTED) {
    WiFi.disconnect(true); delay(500);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 10000) delay(500);
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\nWiFi OK: %s\n", WiFi.localIP().toString().c_str());
    tft.fillRect(0, 0, SCREEN_W, 20, TFT_BLACK);
    tft.setTextColor(0x07E0); tft.setTextSize(1);
    tft.setCursor(10, 10);
    tft.print("WiFi OK: ");
    tft.print(WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\nWiFi FAILED. Continuing offline.");
    tft.fillRect(0, 0, SCREEN_W, 20, TFT_BLACK);
    tft.setTextColor(0xF800); tft.setTextSize(1);
    tft.setCursor(10, 10);
    tft.print("WiFi FAILED - offline mode");
  }

  // Init fingerprint sensor
  tft.fillRect(0, 20, SCREEN_W, 10, TFT_BLACK);
  tft.setTextColor(0x7BEF); tft.setTextSize(1);
  tft.setCursor(10, 22);
  tft.print("Init fingerprint...");

  if (initFingerprint()) {
    fpSensorConnected = true;
    finger.getTemplateCount();
    Serial.printf("FP OK (%d templates)\n", finger.templateCount);
    tft.fillRect(0, 20, SCREEN_W, 10, TFT_BLACK);
    tft.setTextColor(0x07E0); tft.setCursor(10, 22);
    tft.print("FP sensor OK");
  } else {
    fpSensorConnected = false;
    Serial.println("FP sensor NOT found");
    tft.fillRect(0, 20, SCREEN_W, 10, TFT_BLACK);
    tft.setTextColor(0xFD20); tft.setCursor(10, 22);
    tft.print("FP: not found");
  }

  delay(800);
  tft.fillScreen(TFT_BLACK);
}

// ═══════════════════════════════════════════════════════════════
//   Heartbeat — Send device status to server
// ═══════════════════════════════════════════════════════════════

void sendHeartbeat() {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  http.begin(serverUrl("/api/heartbeat"));
  http.addHeader("Content-Type", "application/json");
  http.setTimeout(2000);

  String screenName = "unknown";
  switch (currentScreen) {
    case SCREEN_HOME:          screenName = "Waiting for fingerprint"; break;
    case SCREEN_CANDIDATES:    screenName = "Candidate selection"; break;
    case SCREEN_SUCCESS:       screenName = "Vote recorded"; break;
    case SCREEN_ALREADY_VOTED: screenName = "Already voted"; break;
    case SCREEN_ERROR:         screenName = "Error"; break;
    case SCREEN_ENROLLING:     screenName = "Enrolling finger"; break;
    default: break;
  }

  bool fpCheck = fpSensorConnected;
  int tplCount = 0;
  int tplCapacity = 0;
  if (fpSensorConnected) {
    fpCheck = finger.verifyPassword();
    fpSensorConnected = fpCheck;
    if (fpCheck) {
      finger.getTemplateCount();
      tplCount = finger.templateCount;
      finger.getParameters();
      tplCapacity = finger.capacity;
    }
  }

  StaticJsonDocument<384> doc;
  doc["wifiRSSI"] = WiFi.RSSI();
  doc["freeHeap"] = ESP.getFreeHeap();
  doc["currentScreen"] = screenName;
  doc["uptime"] = millis() / 1000;

  JsonObject fp = doc.createNestedObject("fingerprint");
  fp["connected"] = fpCheck;
  fp["templateCount"] = tplCount;
  fp["capacity"] = tplCapacity;

  String body;
  serializeJson(doc, body);

  int httpCode = http.POST(body);
  http.end();

  if (httpCode != 200) {
    Serial.printf("Heartbeat failed: %d\n", httpCode);
  }
}

// ═══════════════════════════════════════════════════════════════
//   SETUP & LOOP
// ═══════════════════════════════════════════════════════════════

void setup() {
  Serial.begin(115200);
  Serial.println("\n=== Blockchain Voting System ===\n");

  // ── Display init ──
  tft.init();
  tft.setRotation(SCREEN_ROTATION);

  tft.fillScreen(TFT_BLACK);
  delay(100);

  // ── Connect WiFi + init fingerprint sensor ──
  connectWiFi();

  // ── Launch home screen ──
  tft.fillScreen(TFT_BLACK);
  delay(50);
  currentScreen = SCREEN_HOME;
  drawHomeScreen();
}

void loop() {
  // ─── WiFi reconnection ───
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi lost! Reconnecting...");
    tft.fillScreen(BG_COLOR);
    tft.fillRect(0, 0, SCREEN_W, 4, ERROR_COLOR);
    drawCenteredText("WiFi Lost!", 80, ERROR_COLOR, 2);
    drawCenteredText("Reconnecting...", 110, TEXT_DIM, 1);
    WiFi.reconnect();
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
      delay(500);
    }
    if (WiFi.status() == WL_CONNECTED) {
      Serial.println("WiFi reconnected!");
      goHome();
    } else {
      drawErrorScreen("WiFi connection failed!");
      currentScreen = SCREEN_ERROR;
    }
    return;
  }

  // ─── Heartbeat every 5s ───
  unsigned long hbNow = millis();
  if (hbNow - lastHeartbeat >= HEARTBEAT_INTERVAL) {
    lastHeartbeat = hbNow;
    sendHeartbeat();
  }

  // ─── Poll server for enrollment on idle screens ───
  if (currentScreen == SCREEN_HOME) {
    pollServerForEnrollment();
  }

  // ─── Auto-return from status screens after 3s ───
  if (currentScreen == SCREEN_SUCCESS ||
      currentScreen == SCREEN_ALREADY_VOTED ||
      currentScreen == SCREEN_ERROR) {
    if (millis() - statusShownTime > STATUS_DISPLAY_MS) {
      goHome();
      return;
    }
  }

  // ─── Fingerprint scanning on HOME screen (non-blocking) ───
  if (currentScreen == SCREEN_HOME) {
    // Animate the pulse
    animateFingerprintPulse();

    // Check fingerprint every 200ms
    unsigned long now = millis();
    if (now - lastScanTime >= 200) {
      lastScanTime = now;
      int fpId = checkFingerprint();
      if (fpId > 0) {
        authenticateFingerprint(fpId);
        return;
      } else if (fpId == -2) {
        // Finger detected but not recognized after all retry attempts
        int msgY = SCREEN_H - MARGIN_BOTTOM - 36;
        tft.fillRect(0, msgY - 2, SCREEN_W, 15, BG_COLOR);
        drawCenteredText("Not recognized! Try again.", msgY, ERROR_COLOR, 1);
        delay(2000);
        tft.fillRect(0, msgY - 2, SCREEN_W, 15, BG_COLOR);
        drawCenteredText("Place finger on sensor", msgY, TEXT_DIM, 1);
      }
    }
    return;  // No touch handling on home screen
  }

  // ═══ Fingerprint-based candidate selection ═══
  // On candidate screen: tap sensor = next, hold 2sec = confirm
  if (currentScreen == SCREEN_CANDIDATES) {
    uint8_t p = finger.getImage();

    if (p == FINGERPRINT_OK) {
      // Finger is on the sensor!
      Serial.println("[NAV] Finger detected on candidate screen");

      // Wait and check if it's a tap (lifted quickly) or hold (stays 2sec)
      unsigned long holdStart = millis();
      bool stillHolding = true;

      // Show a progress bar for the hold-to-confirm
      int barY = SCREEN_H - MARGIN_BOTTOM - 8;
      int barW = SCREEN_W - MARGIN_LEFT - MARGIN_RIGHT - 8;
      int barX = MARGIN_LEFT + 4;
      tft.fillRect(barX, barY, barW, 6, BG_DARK);
      tft.drawRect(barX - 1, barY - 1, barW + 2, 8, SUCCESS_COLOR);

      while (millis() - holdStart < 2000) {
        delay(50);
        p = finger.getImage();
        if (p == FINGERPRINT_NOFINGER) {
          // Finger was lifted — it's a TAP = next candidate
          stillHolding = false;
          break;
        }

        // Update progress bar
        int elapsed = millis() - holdStart;
        int fillW = (elapsed * barW) / 2000;
        tft.fillRect(barX, barY, fillW, 6, SUCCESS_COLOR);
      }

      // Clear progress bar
      tft.fillRect(barX - 1, barY - 1, barW + 2, 8, BG_COLOR);
      // Redraw instructions
      int instY = SCREEN_H - MARGIN_BOTTOM - 38;
      tft.fillRect(0, instY - 2, SCREEN_W, 40, BG_COLOR);
      tft.drawFastHLine(20, instY - 2, SCREEN_W - 40, DIVIDER_COLOR);
      drawCenteredText("Tap sensor = Next", instY + 4, ACCENT_CYAN, 1);
      drawCenteredText("Hold 2sec  = Confirm Vote", instY + 18, SUCCESS_COLOR, 1);

      if (!stillHolding) {
        // TAP — move to next candidate
        int oldSel = selectedCandidate;
        selectedCandidate = (selectedCandidate + 1) % candidateCount;
        Serial.printf("[NAV] Next candidate: %d -> %d (%s)\n",
                      oldSel, selectedCandidate, candidates[selectedCandidate].name.c_str());
        updateCandidateHighlight(oldSel, selectedCandidate);
      } else {
        // HOLD — confirm vote!
        Serial.printf("[NAV] CONFIRMED vote for candidate %d: %s\n",
                      selectedCandidate, candidates[selectedCandidate].name.c_str());
        submitVote();
        return;
      }

      // Wait for finger to be lifted before accepting next input
      while (finger.getImage() != FINGERPRINT_NOFINGER) {
        delay(50);
      }
      delay(300);  // Debounce
    }
    return;
  }
}
