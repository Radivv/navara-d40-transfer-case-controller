// ============================================================================
//  Nissan Navara D40 transfer case shift controller (2WD / 4WD / 4LO)
//
//  Replaces the stock transfer case control unit, e.g. after an engine swap
//  that removed the Nissan ECU. An Arduino Nano reads the position switch
//  matrix on the shift actuator, drives the actuator motor through a BTS7960
//  H-bridge and follows a 3-position knob in the cab.
//
//  Mechanical order of the actuator:
//    [end] 2WD  ...  4WD  ...  4LO [end]
//    motor "R" turns towards 2WD, "L" towards 4LO.
//  A shift between 2WD and 4LO always stops at 4WD first.
//
//  Settings: config.h.   Serial Monitor: 115200 baud, see printHelp().
// ============================================================================
#include <EEPROM.h>
#include "config.h"

enum Position : uint8_t { POS_2WD = 0, POS_4WD = 1, POS_4LO = 2, POS_UNKNOWN = 3 };
enum Dir : int8_t { DIR_NONE = 0, DIR_R = -1, DIR_L = 1 };   // R = towards 2WD, L = towards 4LO

const char* const POS_NAME[] = { "2WD", "4WD", "4LO", "UNKNOWN" };

// ---------------------------------------------------------------------------
//  State
// ---------------------------------------------------------------------------
Position position = POS_UNKNOWN;       // where the gear is now (UNKNOWN between positions)
Position lastConfirmed = POS_UNKNOWN;  // last position the gear was confirmed in
Dir      jogSince4wd = DIR_NONE;       // direction of manual steps since the last confirmed 4WD

bool     moving = false;
bool     fault = false;
Position goal = POS_UNKNOWN;         // final target of the shift
Position leg = POS_UNKNOWN;          // next stop on the way (one position at a time)
Dir      legDir = DIR_NONE;
bool     leftStart = false;          // pattern changed since the leg started
uint32_t legStartPattern = 0;
unsigned long moveStarted = 0;
unsigned long settleStarted = 0;
bool     settling = false;
uint8_t  settleRetries = 0;
unsigned long lastShiftEnd = 0;

uint32_t lastPrintedPattern = 0xFFFFFFFF;

// ---------------------------------------------------------------------------
//  Matrix: drive one line LOW, read the other four (pull-up), 5 x 4 = 20 bits.
//  Bit order is the one all patterns in config.h were measured with.
// ---------------------------------------------------------------------------
uint32_t scanMatrix() {
  uint32_t pattern = 0;
  uint8_t bit = 0;
  for (uint8_t ref = 0; ref < 5; ref++) {
    for (uint8_t i = 0; i < 5; i++) {
      if (i == ref) { pinMode(MATRIX_PINS[i], OUTPUT); digitalWrite(MATRIX_PINS[i], LOW); }
      else          { pinMode(MATRIX_PINS[i], INPUT_PULLUP); }
    }
    delayMicroseconds(30);
    for (uint8_t j = 0; j < 5; j++) {
      if (j == ref) continue;
      if (digitalRead(MATRIX_PINS[j]) == LOW) pattern |= (1UL << bit);
      bit++;
    }
  }
  for (uint8_t i = 0; i < 5; i++) pinMode(MATRIX_PINS[i], INPUT_PULLUP);
  return pattern;
}

bool is2wdPattern(uint32_t p) { return p == PATTERN_2WD_A || p == PATTERN_2WD_B; }

bool patternMatches(Position pos, uint32_t p) {
  switch (pos) {
    case POS_2WD: return is2wdPattern(p);
    case POS_4WD: return p == PATTERN_4WD;
    case POS_4LO: return p == PATTERN_4LO;
    default:      return false;
  }
}

const __FlashStringHelper* patternName(uint32_t p) {
  if (p == PATTERN_4WD)   return F("4WD");
  if (p == PATTERN_4LO)   return F("4LO");
  if (is2wdPattern(p))    return F("2WD (also seen elsewhere - needs direction)");
  if (p == PATTERN_FAULT) return F("FAULT - all lines connected");
  if (p == 0x4400 || p == 0x6660 || p == 0xE0AA0 || p == 0xEEEE0) return F("between positions");
  if (p == 0x7777 || p == 0x70BBB) return F("NOT ENGAGED");
  return F("unknown");
}

// ---------------------------------------------------------------------------
//  Helper limit switches A6 / A7 - only a hint, never overrides the matrix
// ---------------------------------------------------------------------------
Position limitHint() {
  bool a = analogRead(PIN_LIMIT_1) > LIMIT_THRESHOLD;
  bool b = analogRead(PIN_LIMIT_2) > LIMIT_THRESHOLD;
  if (!a && !b) return POS_2WD;
  if (a && !b)  return POS_4WD;
  if (a && b)   return POS_4LO;
  return POS_UNKNOWN;
}

// ---------------------------------------------------------------------------
//  Motor
// ---------------------------------------------------------------------------
void motorOff() {
  analogWrite(PIN_RPWM, 0);
  analogWrite(PIN_LPWM, 0);
}

void pulse(Dir d, uint8_t pwm, unsigned long ms) {
  if (d == DIR_R) { analogWrite(PIN_LPWM, 0); analogWrite(PIN_RPWM, pwm); }
  else            { analogWrite(PIN_RPWM, 0); analogWrite(PIN_LPWM, pwm); }
  delay(ms);
  motorOff();
}

// ---------------------------------------------------------------------------
//  Remembered position (EEPROM) - the gear does not move while the power is off
// ---------------------------------------------------------------------------
const uint8_t EEPROM_MAGIC = 0xD4;

void savePosition(Position p) {
  EEPROM.update(0, EEPROM_MAGIC);
  EEPROM.update(1, (uint8_t)p);
}

Position loadPosition() {
  if (EEPROM.read(0) != EEPROM_MAGIC) return POS_UNKNOWN;
  uint8_t p = EEPROM.read(1);
  return p <= POS_4LO ? (Position)p : POS_UNKNOWN;
}

void setPosition(Position p) {
  position = p;
  if (p == POS_UNKNOWN) return;
  lastConfirmed = p;
  jogSince4wd = DIR_NONE;
  savePosition(p);
}

// Recognise the position while standing still.
// 4WD and 4LO patterns are unique. A 2WD pattern also shows up between other
// positions, so it is accepted only on the 2WD side of the actuator.
void recogniseIdle() {
  uint32_t p = scanMatrix();
  if (p == PATTERN_4WD) { if (position != POS_4WD) setPosition(POS_4WD); return; }
  if (p == PATTERN_4LO) { if (position != POS_4LO) setPosition(POS_4LO); return; }
  if (is2wdPattern(p)) {
    bool from2wdSide = lastConfirmed == POS_2WD || (lastConfirmed == POS_4WD && jogSince4wd == DIR_R);
    if (from2wdSide) { if (position != POS_2WD) setPosition(POS_2WD); }
    else position = POS_UNKNOWN;
    return;
  }
  position = POS_UNKNOWN;   // between positions
}

// ---------------------------------------------------------------------------
//  Automatic shift
// ---------------------------------------------------------------------------
void startLeg() {
  if (position == goal) { finishShift(true, nullptr); return; }
  leg = (Position)(position + (goal > position ? 1 : -1));   // one position at a time
  legDir = goal > position ? DIR_L : DIR_R;
  legStartPattern = scanMatrix();
  leftStart = false;
  moveStarted = millis();          // the 6 s limit applies to every leg
  settling = false;
  settleRetries = 0;
  Serial.print(F("  -> ")); Serial.print(POS_NAME[leg]); Serial.println(legDir == DIR_R ? F(" (R)") : F(" (L)"));
}

void requestShift(Position target) {
  if (moving) { Serial.println(F("Busy - send STOP first")); return; }
  if (target > POS_4LO) return;
  if (position == POS_UNKNOWN) {
    Serial.println(F("Position unknown - step with R / L until ? shows 4WD or 4LO"));
    return;
  }
  if (position == target) { Serial.print(F("Already in ")); Serial.println(POS_NAME[target]); return; }

  Serial.print(F("Shift ")); Serial.print(POS_NAME[position]); Serial.print(F(" -> ")); Serial.println(POS_NAME[target]);
  fault = false;
  moving = true;
  goal = target;
  moveStarted = millis();
  startLeg();
}

void finishShift(bool ok, const __FlashStringHelper* why) {
  motorOff();
  moving = false;
  settling = false;
  lastShiftEnd = millis();
  if (ok) {
    Serial.print(F("OK: ")); Serial.println(POS_NAME[position]);
  } else {
    fault = true;
    position = POS_UNKNOWN;
    if (lastConfirmed == POS_4WD) jogSince4wd = legDir;   // remember the side of 4WD
    Serial.print(F("ERROR: ")); Serial.println(why);
    Serial.println(F("Motor stopped. Check with ? and move by hand with R / L."));
  }
}

void stopShift() {
  motorOff();
  if (moving) {
    moving = false;
    position = POS_UNKNOWN;
    if (lastConfirmed == POS_4WD) jogSince4wd = legDir;   // remember the side of 4WD
    lastShiftEnd = millis();
  }
  Serial.println(F("STOP"));
}

// One step of the shift; called from loop() so STOP and the knob stay responsive.
void runShift() {
  if (millis() - moveStarted > MAX_MOVE_MS) { finishShift(false, F("target pattern not found in time (MAX_MOVE_MS)")); return; }

  if (settling) {
    if (millis() - settleStarted < SETTLE_MS) return;
    uint32_t p = scanMatrix();
    if (patternMatches(leg, p)) {
      Serial.print(F("  at ")); Serial.println(POS_NAME[leg]);
      setPosition(leg);
      if (position == goal) finishShift(true, nullptr);
      else startLeg();
    } else {
      // the spring pushed the gear back - keep going in the same direction
      settling = false;
      if (++settleRetries > 5) finishShift(false, F("position does not hold"));
    }
    return;
  }

  pulse(legDir, MOVE_PWM, MOVE_PULSE_MS);
  uint32_t p = scanMatrix();
  if (p == PATTERN_FAULT) { finishShift(false, F("matrix fault pattern 0xFFFFF")); return; }
  if (p != legStartPattern) leftStart = true;

  if (leftStart && patternMatches(leg, p)) {
    settling = true;
    settleStarted = millis();
  }
}

// ---------------------------------------------------------------------------
//  Knob in the cab
// ---------------------------------------------------------------------------
bool knobActive(uint8_t pin) {
  bool low = digitalRead(pin) == LOW;
  return KNOB_ACTIVE_LOW ? low : !low;
}

Position readKnob() {
  bool k2 = knobActive(PIN_KNOB_2WD), k4 = knobActive(PIN_KNOB_4WD), kl = knobActive(PIN_KNOB_4LO);
  if (k2 + k4 + kl != 1) return POS_UNKNOWN;   // none or several = no request
  return k2 ? POS_2WD : k4 ? POS_4WD : POS_4LO;
}

Position knobStable = POS_UNKNOWN, knobRaw = POS_UNKNOWN, knobActed = POS_UNKNOWN;
unsigned long knobChanged = 0;

void handleKnob() {
  Position k = readKnob();
  if (k != knobRaw) { knobRaw = k; knobChanged = millis(); }
  if (millis() - knobChanged < KNOB_DEBOUNCE_MS) return;
  knobStable = knobRaw;

  if (knobStable == POS_UNKNOWN || knobStable == knobActed) return;
  if (moving || millis() - lastShiftEnd < COOLDOWN_MS) return;
  knobActed = knobStable;
  Serial.print(F("Knob: ")); Serial.println(POS_NAME[knobStable]);
  requestShift(knobStable);
}

// ---------------------------------------------------------------------------
//  Serial commands
// ---------------------------------------------------------------------------
void printHelp() {
  Serial.println(F("Commands: 2WD  4WD  4LO  R (step to 2WD)  L (step to 4LO)  ?  S  SW  !  STOP"));
}

void printPattern() {
  uint32_t p = scanMatrix();
  Serial.print(F("Pattern 0x")); Serial.print(p, HEX);
  Serial.print(F("  = ")); Serial.print(patternName(p));
  Serial.print(F("   position: ")); Serial.println(POS_NAME[position]);
}

void printLimits() {
  Serial.print(F("A6=")); Serial.print(analogRead(PIN_LIMIT_1));
  Serial.print(F(" A7=")); Serial.print(analogRead(PIN_LIMIT_2));
  Serial.print(F("  hint: ")); Serial.println(POS_NAME[limitHint()]);
}

void printKnob(bool detailed) {
  if (detailed) {
    Serial.print(F("A2(4WD)=")); Serial.print(digitalRead(PIN_KNOB_4WD));
    Serial.print(F(" A3(2WD)=")); Serial.print(digitalRead(PIN_KNOB_2WD));
    Serial.print(F(" A4(4LO)=")); Serial.print(digitalRead(PIN_KNOB_4LO));
    Serial.print(KNOB_ACTIVE_LOW ? F("  (active LOW)") : F("  (active HIGH)"));
    Serial.print(F("  -> "));
  } else {
    Serial.print(F("Knob: "));
  }
  Position k = readKnob();
  Serial.println(k == POS_UNKNOWN ? "none / several" : POS_NAME[k]);
}

void jog(Dir d) {
  if (moving) { Serial.println(F("Busy - send STOP first")); return; }
  pulse(d, JOG_PWM, JOG_PULSE_MS);
  if (lastConfirmed == POS_4WD) jogSince4wd = d;    // remembers on which side of 4WD we are
  delay(20);
  recogniseIdle();
  printPattern();
}

void runCommand(String c) {
  c.trim(); c.toUpperCase();
  if (c.length() == 0) return;
  if (c == "STOP")      stopShift();
  else if (c == "2WD")  requestShift(POS_2WD);
  else if (c == "4WD")  requestShift(POS_4WD);
  else if (c == "4LO")  requestShift(POS_4LO);
  else if (c == "R")    jog(DIR_R);
  else if (c == "L")    jog(DIR_L);
  else if (c == "?")    printPattern();
  else if (c == "S")    printLimits();
  else if (c == "SW")   printKnob(false);
  else if (c == "!")    printKnob(true);
  else printHelp();
}

String line;
unsigned long lastChar = 0;

void handleSerial() {
  while (Serial.available()) {
    char ch = Serial.read();
    lastChar = millis();
    if (ch == '\n' || ch == '\r') { runCommand(line); line = ""; }
    else if (line.length() < 16) line += ch;
  }
  // Serial Monitor set to "No line ending": run the command after a short pause
  if (line.length() && millis() - lastChar > 150) { runCommand(line); line = ""; }
}

// ---------------------------------------------------------------------------
//  Status LED: on = OK, slow blink = moving, fast blink = error / unknown
// ---------------------------------------------------------------------------
void updateLed() {
  bool on;
  if (moving)                               on = (millis() / 250) % 2;
  else if (fault || position == POS_UNKNOWN) on = (millis() / 80) % 2;
  else                                      on = true;
  digitalWrite(PIN_STATUS_LED, on);
}

// ---------------------------------------------------------------------------
void setup() {
  motorOff();
  pinMode(PIN_RPWM, OUTPUT);
  pinMode(PIN_LPWM, OUTPUT);
  motorOff();
  for (uint8_t i = 0; i < 5; i++) pinMode(MATRIX_PINS[i], INPUT_PULLUP);
  pinMode(PIN_KNOB_2WD, INPUT_PULLUP);
  pinMode(PIN_KNOB_4WD, INPUT_PULLUP);
  pinMode(PIN_KNOB_4LO, INPUT_PULLUP);
  pinMode(PIN_STATUS_LED, OUTPUT);

  Serial.begin(115200);
  Serial.println(F("Navara D40 transfer case controller"));
  printHelp();

  // Start-up never moves the motor. The remembered position is trusted only if
  // the matrix agrees with it.
  Position saved = loadPosition();
  uint32_t p = scanMatrix();
  if (patternMatches(saved, p)) setPosition(saved);
  else if (p == PATTERN_4WD) setPosition(POS_4WD);
  else if (p == PATTERN_4LO) setPosition(POS_4LO);
  else if (is2wdPattern(p) && limitHint() == POS_2WD) setPosition(POS_2WD);
  else position = POS_UNKNOWN;

  // the knob position at power-up is not a request
  knobRaw = knobStable = knobActed = readKnob();
  knobChanged = millis();

  printPattern();
}

void loop() {
  handleSerial();
  if (moving) runShift();
  else {
    recogniseIdle();
    handleKnob();
    if (PRINT_PATTERN_CHANGES) {
      uint32_t p = scanMatrix();
      if (p != lastPrintedPattern) { lastPrintedPattern = p; printPattern(); }
    }
  }
  updateLed();
}
