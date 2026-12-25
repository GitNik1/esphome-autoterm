/*
 * Autoterm / Planar bus sniffer  -  ARDUINO MEGA 2560
 * ------------------------------------------------------------------------
 * Passively logs the UART traffic between the control panel and the heater.
 * The Mega is 5V logic, so the 5V bus connects DIRECTLY to the RX pins
 * (no level shifter / divider needed) - just share GND.
 *
 * The bus is two unidirectional lines (full duplex):
 *     heater -> panel   and   panel -> heater
 * The Mega has 4 hardware UARTs, so we tap both at once and label direction.
 *
 *   USB Serial  (pins 0/1)  -> PC, 115200, capture output
 *   Serial2 RX  = pin 17    <- HEATER TX line   (heater -> panel)
 *   Serial1 RX  = pin 19    <- PANEL  TX line   (panel  -> heater)
 *   Heater GND ------------- Mega GND
 *
 * (Do NOT connect anything to the Mega TX pins 18/16 - we only listen.)
 * If you only have one shared half-duplex wire, tap it to pin 19 and set
 * SINGLE_LINE 1 (direction can't be told apart then; labelled "BUS").
 *
 * WHY THE PREVIOUS CAPTURE WAS GARBAGE
 * ------------------------------------
 * A log full of 0x00/0x78/0x80/0xF8 (all multiples of 8) = the sampler ran at
 * ~4x the real baud (each real bit sampled 4 times). The Air 2D bus is 9600;
 * the Flow 5D autobauds LOWER - almost certainly 2400 (= 9600 / 4). Keep
 * AUTO_SCAN on: it tries each baud and locks onto the one giving valid frames.
 *
 * Frame format:  AA | SRC | LEN | 00 | CMD | payload[LEN] | CRC_HI | CRC_LO
 * SRC: 0x03 panel->heater, 0x04 heater->panel.  CRC16-MODBUS, HI then LO.
 */

#include "bus_types.h"   // struct Streambus - included at top so the type is
                         // known before the Arduino 1.x auto-prototype block.

// ----------------------------- configuration -----------------------------
#define SINGLE_LINE   0           // 1 = only pin 19 tapped, no direction label
#define AUTO_SCAN     1           // 1 = probe bauds and lock onto the good one
const unsigned long BUS_BAUD      = 2400;    // used when AUTO_SCAN = 0
const unsigned long SCAN_DWELL_MS = 4000UL;  // listen time per baud while scanning

// Idle gap that ends a frame. MUST be > one character time, else a single byte
// at low baud (2400 -> 4.17 ms/byte) is mistaken for a frame boundary. We use
// ~3.5 character times, recomputed from the active baud in beginBus().
unsigned long frameGapUs = 14000UL;

const unsigned long CANDIDATE_BAUDS[] = {2400, 4800, 9600, 1200, 19200};
const uint8_t NUM_BAUDS = sizeof(CANDIDATE_BAUDS) / sizeof(CANDIDATE_BAUDS[0]);

// ----------------------------- CRC16-MODBUS ------------------------------
uint16_t crc16(const uint8_t *d, uint8_t n) {
  uint16_t crc = 0xFFFF;
  for (uint8_t i = 0; i < n; i++) {
    crc ^= d[i];
    for (uint8_t b = 0; b < 8; b++)
      crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : (crc >> 1);
  }
  return crc;
}

// Validate a complete buffer as a frame; sets crcOk. Returns false if not a
// well-formed AA frame of the expected length.
bool frameValid(const uint8_t *f, uint8_t n, bool &crcOk) {
  crcOk = false;
  if (n < 7 || f[0] != 0xAA) return false;
  uint8_t flen = 5 + f[2] + 2;
  if (flen != n) return false;
  uint16_t c = crc16(f, n - 2);
  crcOk = (((c >> 8) & 0xFF) == f[n - 2]) && ((c & 0xFF) == f[n - 1]);
  return true;
}

// --------------------------- per-stream buffer ---------------------------
#if SINGLE_LINE
Streambus sHeater = {&Serial1, "BUS", {}, 0, 0};      // the one shared wire, pin 19
#else
Streambus sHeater = {&Serial2, "HEATER", {}, 0, 0};
#endif
Streambus sPanel  = {&Serial1, "PANEL", {}, 0, 0};

// Explicit prototypes for the struct-taking functions, so the IDE does not
// auto-generate (and mis-place) its own above the struct definition.
void flushFrame(Streambus &s);
void pump(Streambus &s);

void printHex(uint8_t b) {
  if (b < 0x10) Serial.print('0');
  Serial.print(b, HEX);
  Serial.print(' ');
}

void flushFrame(Streambus &s) {
  if (s.len == 0) return;
  bool crcOk = false;
  bool ok = frameValid(s.buf, s.len, crcOk);
  Serial.print(s.label);
  Serial.print(s.label[0] == 'P' ? "  " : " ");   // align PANEL/HEATER
  for (uint8_t i = 0; i < s.len; i++) printHex(s.buf[i]);
  if (ok) Serial.print(crcOk ? "| CRC ok" : "| CRC BAD");
  Serial.println();
  s.len = 0;
}

// Read pending bytes; flush the buffered frame after an idle gap.
void pump(Streambus &s) {
  if (s.len > 0 && (micros() - s.lastByteUs) > frameGapUs)
    flushFrame(s);
  while (s.uart->available()) {
    uint8_t b = s.uart->read();
    if (s.len < sizeof(s.buf)) s.buf[s.len++] = b;
    s.lastByteUs = micros();
  }
}

void beginBus(unsigned long baud) {
  frameGapUs = 35000000UL / baud;   // ~3.5 character times for this baud
  Serial1.begin(baud, SERIAL_8N1);
#if !SINGLE_LINE
  Serial2.begin(baud, SERIAL_8N1);
#endif
}

// Count valid CRC frames seen during one dwell window at the given baud.
int scoreBaud(unsigned long baud) {
  beginBus(baud);
  sHeater.len = sPanel.len = 0;
  int score = 0;
  unsigned long t0 = millis();
  while (millis() - t0 < SCAN_DWELL_MS) {
    Streambus *streams[2] = {&sHeater, &sPanel};
    uint8_t count = SINGLE_LINE ? 1 : 2;
    for (uint8_t k = 0; k < count; k++) {
      Streambus &s = *streams[k];
      if (s.len > 0 && (micros() - s.lastByteUs) > frameGapUs) {
        bool crcOk = false;
        if (frameValid(s.buf, s.len, crcOk) && crcOk) score++;
        s.len = 0;
      }
      while (s.uart->available()) {
        uint8_t b = s.uart->read();
        if (s.len < sizeof(s.buf)) s.buf[s.len++] = b;
        s.lastByteUs = micros();
      }
    }
  }
  Serial1.end();
#if !SINGLE_LINE
  Serial2.end();
#endif
  return score;
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println(F("=== Autoterm bus sniffer (Mega) ==="));

#if AUTO_SCAN
  Serial.println(F("AUTO_SCAN: probing bauds for clean 0xAA/CRC frames..."));
  unsigned long bestBaud = 2400;
  int bestScore = -1;
  for (uint8_t i = 0; i < NUM_BAUDS; i++) {
    unsigned long baud = CANDIDATE_BAUDS[i];
    int score = scoreBaud(baud);
    Serial.print(F("  "));
    Serial.print(baud);
    Serial.print(F(" baud -> "));
    Serial.print(score);
    Serial.println(F(" valid frames"));
    if (score > bestScore) { bestScore = score; bestBaud = baud; }
  }
  Serial.print(F(">> "));
  if (bestScore > 0) {
    Serial.print(F("locking onto "));
    Serial.print(bestBaud);
    Serial.println(F(" baud"));
  } else {
    Serial.println(F("no clean frames; defaulting to 2400. Check wiring/GND/polarity."));
  }
  beginBus(bestBaud);
#else
  beginBus(BUS_BAUD);
  Serial.print(F("Listening at "));
  Serial.print(BUS_BAUD);
  Serial.println(F(" baud"));
#endif
  // Drop anything buffered during scanning so the first live frame is clean.
  sHeater.len = sPanel.len = 0;
  sHeater.lastByteUs = sPanel.lastByteUs = micros();
  while (Serial1.available()) Serial1.read();
#if !SINGLE_LINE
  while (Serial2.available()) Serial2.read();
#endif
  Serial.println(F("---- live capture ----"));
}

void loop() {
  pump(sHeater);
#if !SINGLE_LINE
  pump(sPanel);
#endif
}
