// ============================================================================
//  Settings. Patterns were measured on the car; change them only after a test.
// ============================================================================
#pragma once
#include <Arduino.h>

// ---------------------------------------------------------------------------
//  Pins (Arduino Nano)
// ---------------------------------------------------------------------------
const uint8_t MATRIX_PINS[5] = { 2, 3, 4, 5, 6 };   // position switch matrix S1..S5 (pin to pin, not to GND)

const uint8_t PIN_RPWM = 9;     // BTS7960 RPWM: motor towards 2WD ("R")
const uint8_t PIN_LPWM = 10;    // BTS7960 LPWM: motor towards 4LO ("L")

const uint8_t PIN_KNOB_4WD = A2;
const uint8_t PIN_KNOB_2WD = A3;
const uint8_t PIN_KNOB_4LO = A4;
const bool    KNOB_ACTIVE_LOW = true;   // COM to GND, inputs with pull-up. Check your wiring first!

const uint8_t PIN_LIMIT_1 = A6;          // helper limit switches (analog only on the Nano)
const uint8_t PIN_LIMIT_2 = A7;
const int     LIMIT_THRESHOLD = 800;     // analogRead() above this = switch active

const uint8_t PIN_STATUS_LED = LED_BUILTIN;   // on = position OK, slow blink = moving, fast blink = error

// ---------------------------------------------------------------------------
//  Matrix patterns (20 bits, read by scanMatrix())
// ---------------------------------------------------------------------------
const uint32_t PATTERN_2WD_A = 0x102;     // seen at 2WD
const uint32_t PATTERN_2WD_B = 0x5506;    // seen at 2WD
const uint32_t PATTERN_4WD   = 0xDDD0E;   // latest confirmed 4WD
const uint32_t PATTERN_4LO   = 0x5090A;   // ideal 4LO
const uint32_t PATTERN_FAULT = 0xFFFFF;   // every line connected = wiring fault

// ---------------------------------------------------------------------------
//  Motor
// ---------------------------------------------------------------------------
const uint8_t       MOVE_PWM      = 255;   // automatic shift: pulse strength
const unsigned long MOVE_PULSE_MS = 10;    // automatic shift: pulse length, then the matrix is read
const uint8_t       JOG_PWM       = 90;    // manual R / L step
const unsigned long JOG_PULSE_MS  = 40;
const unsigned long SETTLE_MS     = 150;   // after reaching the target: wait, read again (springs may push the gear back)

// ---------------------------------------------------------------------------
//  Safety
// ---------------------------------------------------------------------------
const unsigned long MAX_MOVE_MS      = 6000;  // a shift that takes longer stops with an error
const unsigned long KNOB_DEBOUNCE_MS = 200;
const unsigned long COOLDOWN_MS      = 2000;  // pause after a shift before the knob can start another one

// ---------------------------------------------------------------------------
//  Serial Monitor (115200 baud)
// ---------------------------------------------------------------------------
const bool PRINT_PATTERN_CHANGES = true;   // print every new matrix pattern while standing still
