/*
  WiNDS Lab - LoRaWAN node with status screen
  Board : Elecrow "Lora RA-08H Development Board" (RP2040 + Ai-Thinker RA-08H, IN865 firmware)
  Arduino board setting: Raspberry Pi Pico (Earle Philhower core)
  Library: "Adafruit ST7735 and ST7789 Library" (+ Adafruit GFX)

  What it does
  - Joins The Things Network by itself after power-on (OTAA keys already saved in the module).
  - Every SEND_INTERVAL_S seconds it sends 4 bytes: a counter and the RP2040 chip temperature.
  - The screen shows: join status, messages sent / confirmed / downlinks, frequency and data rate,
    last RSSI / SNR heard from the network, temperature, counter and a countdown to the next send.
  - The USB port still works as an AT-command bridge, so at.py keeps working.

  Payload (4 bytes, hex): [counter high][counter low][temp*10 high][temp*10 low]
*/
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

// ---------------- settings ----------------
#define SEND_INTERVAL_S   60     // seconds between messages (TTN fair use: keep this >= 60)
#define JOIN_WAIT_S       30     // seconds to wait after a join attempt before the first send
#define MODULE_BAUD       9600

// Screen pins (printed on the back of the board)
#define TFT_CS   17
#define TFT_DC   16
#define TFT_MOSI 19
#define TFT_SCK  18
#define TFT_RST  22
#define TFT_BLK  23

Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCK, TFT_RST);

// Colours
#define C_BG     ST77XX_BLACK
#define C_TEXT   ST77XX_WHITE
#define C_LABEL  0x8C71   // grey
#define C_TITLE  0x1A5F   // blue
#define C_OK     ST77XX_GREEN
#define C_WARN   ST77XX_YELLOW
#define C_ERR    ST77XX_RED
#define C_INFO   ST77XX_CYAN

// ---------------- state ----------------
enum NodeState { ST_BOOT, ST_JOINING, ST_ONLINE, ST_RETRY };
NodeState state = ST_BOOT;

uint16_t counter     = 0;
uint32_t nSent       = 0;   // AT+DTRX commands issued
uint32_t nConfirmed  = 0;   // OK+SENT received
uint32_t nDown       = 0;   // OK+RECV received
float    lastFreqMHz = 0;
int      lastDR      = -1;
int      lastRssi    = 0;
int      lastSnr     = 0;
bool     haveSignal  = false;
float    tempC       = 0;

unsigned long nextSendAt  = 0;
unsigned long lastSecond  = 0;
String moduleLine = "";

// ---------------- screen helpers ----------------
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
  tft.print("WiNDS LoRa Node  IN865");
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
  field(28, "Sent : ", String(nSent) + "  OK: " + String(nConfirmed) + "  Dn: " + String(nDown), C_TEXT);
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
  String v;
  if (state == ST_BOOT) v = "--";
  else {
    long s = (long)(nextSendAt - millis()) / 1000;
    if (s < 0) s = 0;
    v = String(s) + " s";
  }
  field(88, "Next : ", v, C_TEXT);
}

void drawModuleLine(const String &s) {
  // last line printed by the LoRa module, two short lines at the bottom
  tft.fillRect(0, 106, 160, 22, C_BG);
  tft.setTextColor(C_LABEL);
  tft.setCursor(2, 108);
  tft.print(s.substring(0, 26));
  if (s.length() > 26) {
    tft.setCursor(2, 118);
    tft.print(s.substring(26, 52));
  }
}

// ---------------- module commands ----------------
void sendAT(const String &cmd) {
  Serial2.print(cmd);
  Serial2.print("\r\n");
}

void startJoin() {
  sendAT("AT+CJOIN=1,0,10,8");
  state = ST_JOINING;
  nextSendAt = millis() + JOIN_WAIT_S * 1000UL;
  drawStatus();
  drawCountdown();
}

void sendReading() {
  tempC = analogReadTemp();
  int16_t t10 = (int16_t)(tempC * 10.0f);
  char hex[9];
  snprintf(hex, sizeof(hex), "%04X%04X", counter, (uint16_t)t10);
  sendAT(String("AT+DTRX=0,2,4,") + hex);
  nSent++;
  counter++;
  nextSendAt = millis() + SEND_INTERVAL_S * 1000UL;
  drawCounts();
  drawData();
}

// Read numbers like "866185000" or "-22" that follow a keyword
long numberAfter(const String &s, const String &key) {
  int i = s.indexOf(key);
  if (i < 0) return 0;
  i += key.length();
  while (i < (int)s.length() && s[i] == ' ') i++;
  return s.substring(i).toInt();
}

void handleModuleLine(String line) {
  line.trim();
  if (line.length() == 0 || line.startsWith("ASR6601")) return;
  drawModuleLine(line);

  if (line.indexOf("TX on freq") >= 0) {                 // "TX on freq 866185000 Hz at DR 3"
    lastFreqMHz = numberAfter(line, "freq") / 1e6;
    lastDR = (int)numberAfter(line, "DR");
    drawRadio();
  }
  if (line.indexOf("Start to Join") >= 0 && state != ST_ONLINE) {
    state = ST_JOINING;
    drawStatus();
  }
  if (line.indexOf("rssi") >= 0) {                       // "receive data: rssi = -22, snr = 11, ..."
    lastRssi = (int)numberAfter(line, "rssi =");
    lastSnr  = (int)numberAfter(line, "snr =");
    haveSignal = true;
    drawSignal();
  }
  if (line.indexOf("+CJOIN:OK") >= 0 || line.indexOf("OK+SENT") >= 0) {
    if (line.indexOf("OK+SENT") >= 0) { nConfirmed++; drawCounts(); }
    state = ST_ONLINE;
    drawStatus();
  }
  if (line.indexOf("OK+RECV") >= 0) {
    nDown++;
    drawCounts();
  }
  if (line.indexOf("ERR+SEND") >= 0) {                   // not joined: join again
    state = ST_RETRY;
    drawStatus();
    startJoin();
  }
}

// ---------------- setup / loop ----------------
void setup() {
  pinMode(TFT_BLK, OUTPUT);
  digitalWrite(TFT_BLK, HIGH);
  tft.initR(INITR_BLACKTAB);      // if colours or edges look wrong, try INITR_GREENTAB
  tft.setRotation(1);
  tft.setTextSize(1);
  tft.setTextWrap(false);
  drawFrame();

  Serial.begin(115200);
  Serial2.setTX(4);               // GP4 -> RA-08H LPRXD
  Serial2.setRX(5);               // GP5 <- RA-08H TXD
  Serial2.begin(MODULE_BAUD);

  tempC = analogReadTemp();
  drawStatus(); drawCounts(); drawRadio(); drawSignal(); drawData(); drawCountdown();
  drawModuleLine("Waiting for LoRa module...");

  delay(3000);                    // give the LoRa module time to start
  startJoin();
}

void loop() {
  // USB -> module (keeps at.py working)
  while (Serial.available()) Serial2.write(Serial.read());

  // module -> USB, and parse each line for the screen
  while (Serial2.available()) {
    char c = Serial2.read();
    Serial.write(c);
    if (c == '\n') { handleModuleLine(moduleLine); moduleLine = ""; }
    else if (c != '\r' && moduleLine.length() < 120) moduleLine += c;
  }

  unsigned long now = millis();
  if ((long)(now - nextSendAt) >= 0 && state != ST_BOOT) {
    sendReading();
  }
  if (now - lastSecond >= 1000) {
    lastSecond = now;
    drawCountdown();
  }
}
