// Bitling hardware test: OLED (SH1106/SSD1306) + 6 buttons.
#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>

U8G2_SH1106_128X64_NONAME_F_HW_I2C sh1106(U8G2_R0, U8X8_PIN_NONE);
U8G2_SSD1306_128X64_NONAME_F_HW_I2C ssd1306(U8G2_R0, U8X8_PIN_NONE);
U8G2 *oled = &sh1106;
bool useSh1106 = true;

struct Btn { const char *name; uint8_t pin; };
const Btn buttons[] = {
  {"LEFT", 4}, {"UP", 16}, {"DOWN", 17}, {"RIGHT", 18}, {"B", 19}, {"A", 23},
};
const int N = sizeof(buttons) / sizeof(buttons[0]);
bool last[N];

bool pressed(int i) { return digitalRead(buttons[i].pin) == LOW; }

void startDisplay() {
  oled = useSh1106 ? (U8G2 *)&sh1106 : (U8G2 *)&ssd1306;
  oled->begin();
  Serial.printf("Display driver: %s\n", useSh1106 ? "SH1106" : "SSD1306");
}

void scanI2C() {
  Serial.print("I2C devices:");
  int found = 0;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { Serial.printf(" 0x%02X", a); found++; }
  }
  Serial.println(found ? "" : " none");
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\nBitling hwtest");
  for (int i = 0; i < N; i++) { pinMode(buttons[i].pin, INPUT_PULLUP); last[i] = false; }
  Wire.begin(21, 22);
  scanI2C();
  startDisplay();
}

void drawArrow(int cx, int cy, bool on, const char *label) {
  if (on) oled->drawBox(cx - 7, cy - 7, 15, 15);
  else oled->drawFrame(cx - 7, cy - 7, 15, 15);
  oled->setDrawColor(on ? 0 : 1);
  oled->drawStr(cx - 2, cy + 4, label);
  oled->setDrawColor(1);
}

void loop() {
  bool now[N];
  for (int i = 0; i < N; i++) {
    now[i] = pressed(i);
    if (now[i] != last[i]) Serial.printf("%s %s\n", buttons[i].name, now[i] ? "down" : "up");
  }

  memcpy(last, now, sizeof(last));

  oled->clearBuffer();
  oled->drawFrame(0, 0, 128, 64);            // border: must touch all 4 edges
  oled->setFont(u8g2_font_5x7_tr);
  oled->drawStr(4, 9, useSh1106 ? "SH1106" : "SSD1306");
  
  drawArrow(24, 24, now[1], "U");
  drawArrow(24, 52, now[2], "D");
  drawArrow(9, 38, now[0], "L");
  drawArrow(39, 38, now[3], "R");
  drawArrow(84, 44, now[4], "B");
  drawArrow(108, 34, now[5], "A");
  oled->sendBuffer();
  delay(16);
}
