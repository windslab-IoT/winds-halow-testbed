/*
  LR1262 USB <-> AT bridge (Elecrow LR1262 dev board, RP2040)
  RP2040 GP0 (TX) -> LR1262 RXD, GP1 (RX) <- LR1262 TXD  = Serial1
  Type AT commands in Serial Monitor (Both NL & CR).
  Type  #9600  or  #115200  to change the module baud rate.
*/
long baud = 9600;
String line;

void setup() {
  Serial.begin(115200);
  Serial1.setTX(0);
  Serial1.setRX(1);
  Serial1.setFIFOSize(4096);   // big buffer so long replies (AT?) are not cut
  Serial1.begin(baud);
  delay(2000);
  Serial.println("LR1262 bridge ready. Module baud = 9600. Type #115200 to switch.");
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    line += c;
    if (c == '\n') {
      String t = line; t.trim();
      if (t.startsWith("#")) {
        baud = t.substring(1).toInt();
        Serial1.end(); Serial1.begin(baud);
        Serial.print("Module baud now "); Serial.println(baud);
      } else {
        Serial1.print(t); Serial1.print("\r\n");
      }
      line = "";
    }
  }
  while (Serial1.available()) Serial.write(Serial1.read());
  Serial.flush();
}
