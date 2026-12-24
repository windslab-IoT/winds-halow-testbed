/*
  WiNDS Lab - LoRaWAN node 2 with status screen
  Board : Elecrow "LoRaWAN LR1262 Development Board" (RP2040 + LR1262 module, our IN865 firmware v4)
  Arduino board setting: Raspberry Pi Pico (Earle Philhower core)
  Library: "Adafruit ST7735 and ST7789 Library" (+ Adafruit GFX)

  What it does
  - Joins The Things Network by itself after power-on (keys already saved in the module).
  - Every SEND_INTERVAL_S seconds it sends 4 bytes: a counter and the RP2040 chip temperature
    (same payload as the RA-08H node, so the same TTN payload formatter and dashboard work).
  - The screen shows: join status, messages sent / done / downlinks, frequency and data rate,
    RSSI / SNR of the last packet received from the network, temperature, counter, countdown.
  - The USB port still works as an AT-command bridge (Serial Monitor, 115200, Both NL & CR).

  Payload (4 bytes, hex): [counter high][counter low][temp*10 high][temp*10 low]
*/
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

// ---------------- settings ----------------
#define SEND_INTERVAL_S   60     // seconds between messages (TTN fair use: keep this >= 60)
#define JOIN_RETRY_S      30     // seconds between join attempts
#define MODULE_BAUD       9600

// Screen pins
#define TFT_CS   17
#define TFT_DC   16
#define TFT_MOSI 19
#define TFT_SCK  18
#define TFT_RST  22
#define TFT_BLK  23

Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCK, TFT_RST);

#define C_BG     ST77XX_BLACK
#define C_TEXT   ST77XX_WHITE
#define C_LABEL  0x8C71
#define C_TITLE  0x7810   // purple, to tell it apart from node 1
#define C_OK     ST77XX_GREEN
#define C_WARN   ST77XX_YELLOW
#define C_ERR    ST77XX_RED
#define C_INFO   ST77XX_CYAN

// ---------------- state ----------------
enum NodeState { ST_BOOT, ST_JOINING, ST_ONLINE, ST_RETRY };
NodeState state = ST_BOOT;

uint16_t counter     = 0;
uint32_t nSent       = 0;   // AT+SEND issued
uint32_t nDone       = 0;   // "MAC txDone" after a data send
uint32_t nDown       = 0;   // downlinks with data
float    lastFreqMHz = 0;
int      lastDR      = -1;
int      lastRssi    = 0;
int      lastSnr     = 0;
bool     haveSignal  = false;
float    tempC       = 0;
bool     sendPending = false;

unsigned long nextSendAt = 0;
unsigned long nextJoinAt = 0;
unsigned long lastSecond = 0;
String moduleLine = "";
String usbLine = "";

// ---------------- screen ----------------
void field(int y, const char *label, const String &value, uint16_t color) {
  tft.fillRect(0, y, 160, 11, C_BG);
  tft.setCursor(2, y + 2);
  tft.setTextColor(C_LABEL);
  tft.print(label);
  tft.setTextColor(color);
  tft.print(value);
}

void drawFrame() {
  tft.fillScreen(C_BG);
  tft.fillRect(0, 0, 160, 14, C_TITLE);
  tft.setTextColor(C_TEXT);
  tft.setCursor(3, 3);
  tft.print("WiNDS Node 2 LR1262 IN865");
  tft.drawFastHLine(0, 104, 160, C_LABEL);
}

void drawStatus() {
  switch (state) {
    case ST_BOOT:    field(16, "Status : ", "STARTING",     C_WARN); break;
    case ST_JOINING: field(16, "Status : ", "JOINING...",   C_WARN); break;
    case ST_ONLINE:  field(16, "Status : ", "ONLINE (TTN)", C_OK);   break;
    case ST_RETRY:   field(16, "Status : ", "NOT JOINED",   C_ERR);  break;
  }
}

void drawCounts() {
  field(28, "Sent : ", String(nSent) + "  OK: " + String(nDone) + "  Dn: " + String(nDown), C_TEXT);
}

void drawRadio() {
  String v = (lastDR < 0) ? String("--") : (String(lastFreqMHz, 3) + " MHz DR" + String(lastDR));
  field(40, "Radio: ", v, C_INFO);
}

void drawSignal() {
  String v = haveSignal ? (String(lastRssi) + " dBm  SNR " + String(lastSnr)) : String("--");
  uint16_t col = !haveSignal ? C_TEXT : (lastRssi > -100 ? C_OK : (lastRssi > -115 ? C_WARN : C_ERR));
  field(52, "RSSI : ", v, col);
}

void drawData() {
  field(64, "Temp : ", String(tempC, 1) + " C", C_TEXT);
  field(76, "Count: ", String(counter), C_TEXT);
}

void drawCountdown() {
  String v = "--";
  if (state == ST_ONLINE) {
    long s = (long)(nextSendAt - millis()) / 1000;
    v = String(s < 0 ? 0 : s) + " s";
  } else if (state == ST_JOINING || state == ST_RETRY) {
    long s = (long)(nextJoinAt - millis()) / 1000;
    v = "join retry " + String(s < 0 ? 0 : s) + " s";
  }
  field(88, "Next : ", v, C_TEXT);
}

void drawModuleLine(const String &s) {
  tft.fillRect(0, 106, 160, 22, C_BG);
  tft.setTextColor(C_LABEL);
  tft.setCursor(2, 108);
  tft.print(s.substring(0, 26));
  if (s.length() > 26) { tft.setCursor(2, 118); tft.print(s.substring(26, 52)); }
}

// ---------------- module ----------------
void sendAT(const String &cmd) { Serial1.print(cmd); Serial1.print("\r\n"); }

void startJoin() {
  sendAT("AT+JOIN=1");
  state = ST_JOINING;
  nextJoinAt = millis() + JOIN_RETRY_S * 1000UL;
  drawStatus();
  drawCountdown();
}

void sendReading() {
  tempC = analogReadTemp();
  int16_t t10 = (int16_t)(tempC * 10.0f);
  char hex[9];
  snprintf(hex, sizeof(hex), "%04X%04X", counter, (uint16_t)t10);
  sendAT(String("AT+SEND=2:0:") + hex);
  sendPending = true;
  nSent++;
  counter++;
  nextSendAt = millis() + SEND_INTERVAL_S * 1000UL;
  drawCounts();
  drawData();
}

long numberAfter(const String &s, const String &key) {
  int i = s.indexOf(key);
  if (i < 0) return 0;
  i += key.length();
  while (i < (int)s.length() && s[i] == ' ') i++;
  return s.substring(i).toInt();
}

void handleModuleLine(String line) {
  line.trim();
  if (line.length() == 0 || line == "OK") return;
  if (line.startsWith("######")) return;            // key dump: don't show keys on the screen
  drawModuleLine(line);

  if (line.indexOf("TX on freq") >= 0) {             // "12s304:TX on freq 865062500 Hz at DR 0"
    lastFreqMHz = numberAfter(line, "freq") / 1e6;
    lastDR = (int)numberAfter(line, "DR");
    drawRadio();
  }
  if (line.indexOf("MAC txDone") >= 0 && sendPending) {
    sendPending = false;
    nDone++;
    drawCounts();
  }
  if (line.indexOf("+EVT:JOINED") >= 0) {
    state = ST_ONLINE;
    nextSendAt = millis() + 5000UL;                  // first reading 5 s after joining
    drawStatus();
  }
  if (line.indexOf("+EVT:JOIN FAILED") >= 0) {
    state = ST_RETRY;
    drawStatus();
  }
  if (line.indexOf("+EVT:RX_") >= 0) {               // "+EVT:RX_1, PORT 0, DR 0, RSSI -41, SNR 7"
    lastRssi = (int)numberAfter(line, "RSSI");
    lastSnr  = (int)numberAfter(line, "SNR");
    haveSignal = true;
    drawSignal();
  }
  if (line.startsWith("+EVT:") && line.length() > 5 && isDigit(line[5])) {   // "+EVT:2:04:AABBCCDD"
    nDown++;
    drawCounts();
  }
  if (line.indexOf("AT_NO_NETWORK_JOINED") >= 0) {   // lost the session: join again
    state = ST_RETRY;
    drawStatus();
    nextJoinAt = millis() + 2000UL;
  }
}

// ---------------- setup / loop ----------------
void setup() {
  pinMode(TFT_BLK, OUTPUT);
  digitalWrite(TFT_BLK, HIGH);
  tft.initR(INITR_BLACKTAB);
  tft.setRotation(1);
  tft.setTextSize(1);
  tft.setTextWrap(false);
  drawFrame();

  Serial.begin(115200);
  Serial1.setTX(0);                 // GP0 -> LR1262 RX
  Serial1.setRX(1);                 // GP1 <- LR1262 TX
  Serial1.setFIFOSize(4096);
  Serial1.begin(MODULE_BAUD);

  tempC = analogReadTemp();
  drawStatus(); drawCounts(); drawRadio(); drawSignal(); drawData(); drawCountdown();
  drawModuleLine("Waiting for LoRa module...");

  delay(3000);                      // let the LoRa module finish starting
  startJoin();
}

void loop() {
  // USB -> module (manual AT commands still work)
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n') { usbLine.trim(); if (usbLine.length()) sendAT(usbLine); usbLine = ""; }
    else if (c != '\r') usbLine += c;
  }

  // module -> USB, and parse each line for the screen
  while (Serial1.available()) {
    char c = Serial1.read();
    Serial.write(c);
    if (c == '\n') { handleModuleLine(moduleLine); moduleLine = ""; }
    else if (c != '\r' && moduleLine.length() < 120) moduleLine += c;
  }

  unsigned long now = millis();
  if (state == ST_ONLINE && (long)(now - nextSendAt) >= 0) sendReading();
  if ((state == ST_JOINING || state == ST_RETRY) && (long)(now - nextJoinAt) >= 0) startJoin();
  if (now - lastSecond >= 1000) { lastSecond = now; drawCountdown(); }
}
