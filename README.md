# Nissan Navara D40 transfer case controller

An Arduino Nano that shifts the **Nissan Navara D40** electric transfer case between **2WD, 4WD and 4LO**, without the original Nissan control units. Built for an engine swap (BMW M57) where the Nissan ECU was removed, so the stock 4×4 switch no longer works.

It reads the position switch matrix on the shift actuator, drives the actuator motor through a **BTS7960** H-bridge and follows a 3-position knob in the cab.

> **Work in progress.** Earlier versions were developed and tested on the car; this cleaned-up version has not been tested in the car yet. The 2WD pattern is not unique and the 4WD pattern is still being confirmed. A shift that stops halfway leaves the gears partly engaged, which grinds and wears them. Test on a lifted car and keep the Serial Monitor open until you trust it.

<p align="center"><img src="docs/positions.svg" alt="Actuator positions and matrix patterns" width="100%"></p>

[![Compile](https://github.com/Radivv/navara-d40-transfer-case-controller/actions/workflows/compile.yml/badge.svg)](https://github.com/Radivv/navara-d40-transfer-case-controller/actions/workflows/compile.yml)
![Board: Arduino Nano](https://img.shields.io/badge/board-Arduino%20Nano-00979D)
![Status: work in progress](https://img.shields.io/badge/status-work%20in%20progress-orange)
![License: MIT](https://img.shields.io/badge/license-MIT-blue)

## Features

* **Knob or Serial Monitor:** turn the knob in the cab, or type `2WD`, `4WD`, `4LO`.
* **Step-and-check driving:** the motor is pulsed for 10 ms, then the matrix is read, so it stops right on the target pattern.
* **One position at a time:** 2WD ↔ 4LO always stops at 4WD first, which also tells the controller which 2WD-looking pattern is the real 2WD.
* **Checks the gear stays put:** after the target pattern, it waits 150 ms and reads again; if a spring pushed the gear back, it keeps going.
* **Hard limits:** 6 s per shift, then the motor stops with an error. `STOP` works at any time, also during a shift.
* **Remembers the position** in EEPROM and never moves the motor on power-up.
* **Status LED:** on = in position, slow blink = shifting, fast blink = error or unknown position.
* Manual steps `R` / `L` and diagnostics for the matrix, the helper limit switches and the knob.

## Hardware

| Part | Notes |
|---|---|
| Arduino Nano (ATmega328P) | |
| BTS7960 H-bridge (43 A) | drives the transfer case actuator motor |
| Stock Navara D40 shift actuator | motor + 5-wire position switch matrix |
| 3-position rotary knob | 2WD / 4WD / 4LO, common to GND |
| 12 V → 5 V converter | with protection suitable for a car |

### Wiring

| Arduino Nano | Connected to |
|---|---|
| D2, D3, D4, D5, D6 | matrix lines S1–S5 (pin to pin, not to ground) |
| D9 | BTS7960 RPWM – motor towards 2WD (`R`) |
| D10 | BTS7960 LPWM – motor towards 4LO (`L`) |
| A2 | knob 4WD |
| A3 | knob 2WD |
| A4 | knob 4LO |
| A6, A7 | helper limit switches (optional) |
| D13 | status LED (on-board) |

BTS7960: R_EN and L_EN to 5 V, VCC to 5 V, B+ / B− to the 12 V supply (fused), M+ / M− to the actuator motor. If `R` drives towards 4LO, swap the motor wires.

The knob uses `INPUT_PULLUP` with COM to ground (active LOW). If yours feeds 5 V to the inputs instead, set `KNOB_ACTIVE_LOW = false` and add pull-down resistors – check the real wiring with `!` before driving.

## How it reads the position

The actuator has a 5-line switch matrix. The Nano drives one line LOW, reads the other four with pull-ups, and repeats for all five lines: 5 × 4 = **20 bits**. Each actuator position gives its own pattern:

| Position | Pattern | Note |
|---|---|---|
| 2WD | `0x102`, `0x5506` | both seen at 2WD, but they also show up elsewhere – accepted only on the 2WD side of 4WD |
| 4WD | `0xDDD0E` | latest confirmed |
| 4LO | `0x5090A` | ideal 4LO |
| – | `0x4400`, `0x6660`, `0xE0AA0`, `0xEEEE0` | between positions |
| – | `0x7777`, `0x70BBB` | gears not engaged |
| – | `0xFFFFF` | fault (all lines connected) |

The helper switches on A6 / A7 are not accurate enough on their own; they are only used as a hint at power-up and never override the matrix.

## Commands (Serial Monitor, 115200 baud)

| Command | What it does |
|---|---|
| `2WD` / `4WD` / `4LO` | shift automatically |
| `R` / `L` | one manual step towards 2WD / towards 4LO |
| `?` | current pattern, what it means and the known position |
| `S` | helper limit switches A6 / A7 |
| `SW` | knob position |
| `!` | raw knob inputs and the decoded position |
| `STOP` | stop the motor at once |

Works with any line ending setting.

## Settings

Everything is in [`navara_transfer_case/config.h`](navara_transfer_case/config.h): pins, patterns, motor pulse strength and length, the 6 s limit, knob debounce (200 ms) and cooldown after a shift (2 s).

## Open questions

* Are `0x102` and `0x5506` both real 2WD, or does it depend on the direction?
* Is `0xDDD0E` always 4WD?
* A real 50 % slower motor (a shorter pulse is not the same as a slower mechanism).
* Position display in the cab, blinking on errors.
* Whether the Nissan ECU must stay for ESP/VDC in the next swap.

## Related

* [M57 → Navara D40 CAN converter](https://github.com/Radivv/m57-navara-d40-can-converter) – RPM and coolant temperature on the stock cluster after the same swap.

## Licence

[MIT](LICENSE). This drives a drivetrain component: use at your own risk and never shift into 4LO while driving.
