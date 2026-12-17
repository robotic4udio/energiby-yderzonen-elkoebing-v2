# energiby-yderzonen-elkoebing-v2
Den gamle energiby i YderZonen. Koden til v1 er forsvundet, så dette repo (v2) genskaber funktionaliteten med lidt opgraderinger og nye features (se `Elkøbing vejrstation v2.pdf`).

Sketch: [Elkoebing_v2/Elkoebing_v2.ino](Elkoebing_v2/Elkoebing_v2.ino) – Teensy 4.1.

## How it works

**Consumption** – 7 toggle switches turn the city sectors on/off. Each sector's lights are PWM-driven through a MOSFET.
Demand = sectors on / 7 (all on = 100 %), shown on *ELKØBINGS ENERGIBEHOV*.

**Production** (all as a fraction of full demand)
- **Wind** – stochastic model (slow weather + gusts + afternoon bump), mean ~7 m/s. Drives the model windmill motor and *VINDENERGI*. Max 45 %.
- **Sun** – follows the day/night cycle (sunrise 06:00, sunset 20:00). Drives the 16x16 NeoPixel sun in the lid (orange at sunrise/sunset, bright yellow at noon) and *SOLENERGI*. Max 30 %.
- **Coal plant** – potentiometer on AN1.1, 0–100 %. Shown on *KULKRAFT*.
- **Combined heat and power** – potentiometer on AN1.2, 0–50 % (`KV_MAX_POWER`). Shown on *KRAFT/VARME*; *FJERNVARME* shows the same pot.
- **Total** – *SAMLET ENERGIPRODUKTION* (0–150 %): purple up to demand, green up to demand + 15 %, red above.

**Balance** – if production < demand the lights flicker, more as the gap grows.
If the gap is more than 20 % of demand, sectors drop out one by one (blackout). They come back one by one when the gap is below 15 %.

**Time** – a day lasts 2 minutes. START/PAUSE starts and pauses time (sun and wind freeze while paused), RESET stops time at 00:00.
The weather panel shows the clock, sun (W/m²) and wind (m/s) on three 7-segment displays.

## Libraries

- Adafruit_NeoPixel, Adafruit_LED_Backpack, Adafruit_GFX, Bounce2 (Bounce2 ships with Teensyduino)

## Teensy 4.1 pins (defaults – all are `#define`s at the top of the sketch)

Board: EasyEDA project *Energiby YderZonen* (see `yz_circuit_board.png`). All signal connectors are 2-pin and carry no GND/power – wire those separately.

| Connector | Pin     | Circuit on board                  | Use                                   |
| --------- | ------- | --------------------------------- | ------------------------------------- |
| BU1       | 26 / 27 | direct input                      | Switch Etagebolig / Enfamilie Bolig   |
| BU2       | 28 / 29 | direct input                      | Switch Offentlig Sektor / Industri    |
| BU3       | 30 / 31 | direct input                      | Switch Handel/Service / Jernbane      |
| BU4       | 32 / 33 | direct input                      | Switch Landbrug / spare               |
| AN1       | 14 / 15 | direct input                      | Potentiometers Kulkraft / Kraft/varme |
| AN2       | 16 / 17 | direct input                      | DØGNRYTME START/PAUSE / RESET buttons |
| AN3       | 18 / 19 | direct (I2C SDA / SCL)            | 7-segment displays                    |
| AN4       | 20 / 21 | direct input                      | spare                                 |
| LE1       | 0 / 1   | 3.3 V via 220 Ω                   | PWM → external MOSFET: Etagebolig / Enfamilie Bolig |
| LE2       | 2 / 3   | 3.3 V via 220 Ω                   | PWM → external MOSFET: Offentlig Sektor / Industri |
| LE3       | 4 / 5   | 3.3 V via 220 Ω                   | PWM → external MOSFET: Handel/Service / Jernbane |
| LE4       | 6 / 7   | 3.3 V via 220 Ω                   | PWM → external MOSFET: Landbrug / Windmill LED (on = LOW, on while the windmill turns) |
| LE5       | 8 / 9   | 3.3 V via 220 Ω                   | spare                                 |
| LE6       | 10 / 11 | 3.3 V via 220 Ω                   | spare                                 |
| VU1       | 22      | FQP30N06L MOSFET, +5 V low side   | Windmill motor (PWM)                  |
| VU2–VU4   | 23, 24, 25 | FQP30N06L MOSFET, +5 V low side | spare (PWM)                         |
| VU5, VU6  | 12, 13  | FQP30N06L MOSFET, +5 V low side   | spare (PWM)                           |
| LS1       | 34 / 35 | 5 V via 74AHCT125 + 470 Ω         | START/PAUSE button LED (on = HIGH) / spare |
| LS2       | 36 / 37 | 5 V via 74AHCT125 + 470 Ω         | NeoPixel BEHOV + FJERNVARME / NeoPixel SAMLET |
| LS3       | 38 / 39 | 5 V via 74AHCT125 + 470 Ω         | NeoPixel meters (VIND, SOL, KRAFT/VARME, KUL) / spare |
| LS4       | 40 / 41 | 5 V via 74AHCT125 + 470 Ω         | spare / Sun (NeoPixel 16x16)          |

Switches and buttons are wired to GND (internal pull-ups). A sector is ON when its switch is open and OFF when it is closed (`SWITCH_ON_LEVEL`).
All LED data/clock lines must be on LS (pins 34–41), the only pins with 3.3 V → 5 V level shifting.
Sector and windmill outputs must be PWM pins – the sketch refuses to compile otherwise. PWM-capable pins on Teensy 4.1: 0–15, 18, 19, 22–25, 28, 29, 33, 36, 37.

### 7-segment display addresses
The three I2C backpacks share SDA/SCL and must have different addresses. Set them with the solder jumpers on the back (bridge = add to 0x70: A0 +1, A1 +2, A2 +4). Power-cycle after soldering.

| Display | Address | Jumpers bridged |
| ------- | ------- | --------------- |
| Clock (KL. I ELKØBING) | 0x70 | none |
| Sun (SOL)              | 0x71 | A0   |
| Wind (VIND)            | 0x72 | A1   |

At startup the sketch prints `Displays  clock:ok  sun:ok  wind:ok` on Serial; `MISSING` means no display answered on that address. Addresses can be changed with `DISPLAY_*_ADDR` in the sketch.

### LED meter wiring
Each LED meter is a range of LEDs in a NeoPixel strip. (`LEDMeter<Strip>` also works with DotStar strips.)

**NeoPixel source strip** (pin 38, `NEO_METER_*` defines), 20 LEDs each, in this order:
VINDENERGI → SOLENERGI → KRAFT/VARME → KULKRAFT.

**NeoPixel grid strip** (pin 36, `NEO_GRID_*` defines), in this order:
ENERGIBEHOV (50) → FJERNVARME (10).

**NeoPixel production strip** (pin 37, `NEO_PROD_*` defines): SAMLET ENERGIPRODUKTION (74).

On each strip each meter starts where the previous one ends, and the strip's total (`NEO_xxx_NUM_LEDS`) is worked out for you, so you only set the `METER_xxx_LEDS` counts. To change the physical order, reorder the `METER_xxx_FIRST` definitions.
- `METER_xxx_REVERSE` flips a strip's direction.
- The startup test lights the meters one at a time in order, which makes it easy to check the order and lengths.

## Serial commands (115200 baud)
`s` start/pause · `r` reset · `t12.5` jump to 12:30 · `d` toggle status print · `v` print build time · `l` run the startup test again
