/*
 * Claude Token Tracker - Lumberjack Desk Display
 * -----------------------------------------------
 * A little lumberjack fells a forest as you burn through your Claude usage.
 * The forest regrows when your usage window resets.
 *
 * Hardware:
 *   - ESP32 dev board (USB)
 *   - SSD1306 128x64 monochrome OLED (I2C)
 *
 * Wiring (I2C):
 *   OLED VCC -> 3V3
 *   OLED GND -> GND
 *   OLED SDA -> GPIO21
 *   OLED SCL -> GPIO22
 *   (If your OLED is 5V-only, power it from VIN/5V instead of 3V3.)
 *
 * Libraries (Arduino Library Manager):
 *   - Adafruit GFX Library
 *   - Adafruit SSD1306
 *
 * Serial protocol (from usage_bridge.py), 115200 baud, newline-terminated:
 *   U,<percent>,<seconds_to_reset>\n      e.g.  U,47.5,8123
 *
 * Test without the bridge: open Serial Monitor (115200, newline) and type:
 *   U,30,3600   then   U,80,1200   then   U,5,18000
 */

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define OLED_ADDR 0x3C        // common SSD1306 address; some are 0x3D
#define SDA_PIN 21
#define SCL_PIN 22

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// ---- Layout ---------------------------------------------------------------
const int GROUND_Y    = 60;
const int TOTAL_TREES = 10;
const int TREE_X0     = 12;   // x of first tree
const int TREE_DX     = 12;   // spacing between trees

int treeX(int i) { return TREE_X0 + i * TREE_DX; }

// ---- Usage state ----------------------------------------------------------
float   percentUsed       = 0.0;     // 0..100 (target from serial)
long    secondsToReset    = 0;       // from serial
unsigned long lastDataMs  = 0;       // millis() when last serial value arrived
bool    haveData          = false;

// ---- Animation state ------------------------------------------------------
int     targetDown    = 0;     // trees that should be down for current percent
int     displayedDown = 0;     // trees actually shown felled (lumberjack works toward target)
float   ljX           = TREE_X0 - 8;  // lumberjack x position (eased)
int     swingFrame    = 0;     // 0..3 axe swing cycle
unsigned long lastFrameMs = 0;
unsigned long chopStartMs = 0;
bool    chopping      = false;

// Serial line buffer
char    lineBuf[48];
uint8_t lineLen = 0;

// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  Wire.begin(SDA_PIN, SCL_PIN);

  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) {
    // If it fails, blink the onboard LED so you know it's the display, not the code.
    pinMode(LED_BUILTIN, OUTPUT);
    while (true) { digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN)); delay(200); }
  }

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(8, 28);
  display.println("waiting for usage...");
  display.display();
}

// ---------------------------------------------------------------------------
void loop() {
  readSerial();
  updateModel();
  unsigned long now = millis();
  if (now - lastFrameMs >= 80) {        // ~12.5 fps
    lastFrameMs = now;
    render();
  }
}

// ---- Serial ---------------------------------------------------------------
void readSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (lineLen > 0) { lineBuf[lineLen] = '\0'; parseLine(lineBuf); lineLen = 0; }
    } else if (lineLen < sizeof(lineBuf) - 1) {
      lineBuf[lineLen++] = c;
    }
  }
}

void parseLine(const char *s) {
  // Expect: U,<percent>,<seconds_to_reset>
  if (s[0] != 'U' && s[0] != 'u') return;
  const char *p = strchr(s, ',');
  if (!p) return;
  float pct = atof(p + 1);
  const char *p2 = strchr(p + 1, ',');
  long secs = p2 ? atol(p2 + 1) : 0;

  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  percentUsed    = pct;
  secondsToReset = secs;
  lastDataMs     = millis();
  haveData       = true;
}

// ---- Model / animation logic ---------------------------------------------
void updateModel() {
  targetDown = (int)round((percentUsed / 100.0) * TOTAL_TREES);
  if (targetDown > TOTAL_TREES) targetDown = TOTAL_TREES;

  // Regrow: usage dropped (window reset). Snap trees back up with a quick pop.
  if (targetDown < displayedDown) {
    displayedDown = targetDown;
    chopping = false;
  }

  // Frontier = x of the next standing tree (or far right if forest cleared).
  float frontier;
  if (displayedDown < TOTAL_TREES) frontier = treeX(displayedDown) - 8;
  else                             frontier = SCREEN_WIDTH - 10;

  // Ease the lumberjack toward the frontier (walking).
  ljX += (frontier - ljX) * 0.15;

  bool atFrontier = fabs(frontier - ljX) < 1.5;

  // If there are still trees to fell and we've arrived, start chopping.
  if (displayedDown < targetDown && atFrontier && !chopping) {
    chopping = true;
    chopStartMs = millis();
  }

  if (chopping) {
    unsigned long t = millis() - chopStartMs;
    swingFrame = (t / 120) % 4;          // swing animation
    if (t > 900) {                        // after ~0.9s of chopping, tree falls
      displayedDown++;
      chopping = false;
    }
  } else {
    swingFrame = 0;
  }
}

// ---- Rendering ------------------------------------------------------------
void render() {
  display.clearDisplay();

  if (!haveData) {
    display.setCursor(8, 28);
    display.println("waiting for usage...");
    display.display();
    return;
  }

  drawHeader();
  drawGround();
  for (int i = 0; i < TOTAL_TREES; i++) {
    if (i < displayedDown) drawStump(treeX(i));
    else                   drawTree(treeX(i));
  }
  drawLumberjack((int)ljX, chopping ? swingFrame : -1);

  display.display();
}

void drawHeader() {
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("BURN ");
  display.print((int)round(percentUsed));
  display.print("%");

  // Countdown (account for time elapsed since last data).
  long elapsed = (millis() - lastDataMs) / 1000;
  long remain = secondsToReset - elapsed;
  if (remain < 0) remain = 0;

  int h = remain / 3600;
  int m = (remain % 3600) / 60;
  int sec = remain % 60;
  char buf[12];
  snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, sec);
  int16_t bx, by; uint16_t bw, bh;
  display.getTextBounds(buf, 0, 0, &bx, &by, &bw, &bh);
  display.setCursor(SCREEN_WIDTH - bw, 0);
  display.print(buf);

  // Thin usage bar under the header.
  int barW = (int)((percentUsed / 100.0) * (SCREEN_WIDTH - 2));
  display.drawRect(0, 10, SCREEN_WIDTH, 4, SSD1306_WHITE);
  if (barW > 0) display.fillRect(1, 11, barW, 2, SSD1306_WHITE);
}

void drawGround() {
  display.drawFastHLine(0, GROUND_Y, SCREEN_WIDTH, SSD1306_WHITE);
}

void drawTree(int x) {
  // trunk
  display.fillRect(x - 1, GROUND_Y - 6, 2, 6, SSD1306_WHITE);
  // layered canopy (two triangles)
  display.fillTriangle(x - 5, GROUND_Y - 6, x + 5, GROUND_Y - 6, x, GROUND_Y - 15, SSD1306_WHITE);
  display.fillTriangle(x - 4, GROUND_Y - 11, x + 4, GROUND_Y - 11, x, GROUND_Y - 18, SSD1306_WHITE);
}

void drawStump(int x) {
  // little stump
  display.fillRect(x - 1, GROUND_Y - 3, 3, 3, SSD1306_WHITE);
  // a felled log lying to the right
  display.drawRoundRect(x + 2, GROUND_Y - 3, 8, 3, 1, SSD1306_WHITE);
}

// frame = -1 idle, otherwise 0..3 swing
void drawLumberjack(int x, int frame) {
  int hipY = GROUND_Y - 6;
  // legs
  display.drawLine(x, GROUND_Y, x - 2, hipY, SSD1306_WHITE);
  display.drawLine(x, GROUND_Y, x + 2, hipY, SSD1306_WHITE);
  // body
  int shoulderY = hipY - 6;
  display.drawLine(x, hipY, x, shoulderY, SSD1306_WHITE);
  // head
  display.fillCircle(x, shoulderY - 3, 2, SSD1306_WHITE);

  // arms + axe
  int axeTipX, axeTipY;
  if (frame <= 0 || frame == 3) {        // axe raised
    axeTipX = x + 6; axeTipY = shoulderY - 7;
  } else if (frame == 1) {               // mid swing
    axeTipX = x + 8; axeTipY = shoulderY - 1;
  } else {                               // axe down, striking the tree
    axeTipX = x + 9; axeTipY = GROUND_Y - 8;
  }
  // arm
  display.drawLine(x, shoulderY, (x + axeTipX) / 2, (shoulderY + axeTipY) / 2, SSD1306_WHITE);
  // axe handle
  display.drawLine((x + axeTipX) / 2, (shoulderY + axeTipY) / 2, axeTipX, axeTipY, SSD1306_WHITE);
  // axe head
  display.fillRect(axeTipX - 1, axeTipY - 1, 3, 3, SSD1306_WHITE);
}
