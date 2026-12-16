// =============================================================================
//  Elkøbing v2 – Energiby YderZonen
//  Teensy 4.1
//
//  Consumption : 7 city sectors, each a toggle switch + a MOSFET (PWM) for its lights.
//                Demand = sectors switched on / 7  (all on = 100 %).
//  Production  : Wind (stochastic model, drives the model windmill)
//                Sun  (time-of-day model, drives the 16x16 NeoPixel "sun" in the lid)
//                Power plant (potentiometer)
//  Balance     : production < demand  -> lights flicker (more gap = more flicker)
//                gap > 20 % of demand -> sectors drop out one by one (blackout)
//  Panel       : NeoPixel LED meters, three 7-segment displays (clock, sun, wind),
//                START/PAUSE and RESET buttons for the day/night cycle.
//
//  All energy values are fractions of the full city demand (1.0 = all 7 sectors on).
//
//  Libraries: Adafruit_NeoPixel, Adafruit_LED_Backpack, Adafruit_GFX, Bounce2
// =============================================================================

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_LEDBackpack.h>
#include <Adafruit_NeoPixel.h>
#include <Bounce2.h>


// Box (Network Cable Colors)
// 3.3V             Orange
// GND:             Orange Line
// StartButton:     Brown
// StartButton Led: Brown Line
// SDA:             Blue
// SCL:             BlueLine
// Reset:           Green
// Reset LED:       Green Line



// =============================================================================
//  CONFIG – PINS  (change these when installing)
// =============================================================================

// Board connectors (EasyEDA "Energiby YderZonen"):
//   BU1-BU4  26/27 28/29 30/31 32/33   digital inputs
//   AN1-AN4  14/15 16/17 18/19 20/21   analog inputs (AN3 = I2C)
//   LE1-LE6  0/1 2/3 4/5 6/7 8/9 10/11 3.3V outputs via 220R
//   VU1-VU6  22 23 24 25 12 13         on-board FQP30N06L MOSFETs (+5V, low side)
//   LS1-LS4  34/35 36/37 38/39 40/41   5V level-shifted (74AHCT125 + 470R)
// PWM-capable pins on Teensy 4.1: 0-15, 18, 19, 22-25, 28, 29, 33, 36, 37

// --- City sectors: toggle switch (BU) + PWM to external MOSFET (LE) ---------
#define SECTOR1_SWITCH_PIN   26   // Etagebolig             BU1.1
#define SECTOR2_SWITCH_PIN   27   // Enfamilie Bolig        BU1.2
#define SECTOR3_SWITCH_PIN   28   // Offentlig Sektor       BU2.1
#define SECTOR4_SWITCH_PIN   29   // Industri / Produktion  BU2.2
#define SECTOR5_SWITCH_PIN   30   // Handel / Service       BU3.1
#define SECTOR6_SWITCH_PIN   31   // Jernbane               BU3.2
#define SECTOR7_SWITCH_PIN   32   // Landbrug               BU4.1

#define SECTOR1_PWM_PIN       0   // LE1.1
#define SECTOR2_PWM_PIN       1   // LE1.2
#define SECTOR3_PWM_PIN       2   // LE2.1
#define SECTOR4_PWM_PIN       3   // LE2.2
#define SECTOR5_PWM_PIN       4   // LE3.1
#define SECTOR6_PWM_PIN       5   // LE3.2
#define SECTOR7_PWM_PIN       6   // LE4.1

#define SWITCH_ON_LEVEL      HIGH // sector switches (INPUT_PULLUP): ON when open, OFF when closed to GND

// --- Windmill motor (on-board MOSFET) ---------------------------------------
#define WINDMILL_PWM_PIN     22   // VU1
#define WINDMILL_LED_PIN      7   // LE4.2 – LED on while the windmill turns
#define WINDMILL_LED_ON     LOW   // LED pulls to GND when on

// --- Time buttons (to GND, INPUT_PULLUP) ------------------------------------
#define TIME_START_PAUSE_PIN 16   // AN2.1 – next to the pots (AN1)
#define TIME_RESET_PIN       17   // AN2.2
#define START_PAUSE_LED_PIN  11   // LE6.2 – LED in the START/PAUSE button, on while time runs
#define START_PAUSE_LED_ON  HIGH

// --- Power plant potentiometer -----------------------------------------------
#define PLANT_POT_PIN        A0   // pin 14, AN1.1
#define KV_POT_PIN           A1   // pin 15, AN1.2 – KRAFT/VARME (also drives FJERNVARME)

// --- Sun: 16x16 NeoPixel matrix ---------------------------------------------
#define SUN_MATRIX_PIN      41   // must be one of the level-shifted pins 34-41
#define SUN_MATRIX_LEDS     256
#define SUN_MATRIX_TYPE     (NEO_GRB + NEO_KHZ800)

// --- 7-segment displays (I2C: SDA 18, SCL 19) -------------------------------
#define DISPLAY_CLOCK_ADDR 0x70   // KL. I ELKØBING
#define DISPLAY_SUN_ADDR   0x71   // SOL  [W/m2]
#define DISPLAY_WIND_ADDR  0x72   // VIND [m/s]

// --- NeoPixel meter strip (source meters) ------------------------------------
// VIND -> SOL -> KRAFT/VARME -> KULKRAFT in one chain. Each meter's FIRST is the
// previous meter's FIRST + LEDS. To change the physical order, reorder the FIRSTs.
#define NEO_METER_PIN        38   // LS3.1 – must be one of the level-shifted pins 34-41
#define NEO_METER_TYPE       (NEO_GRB + NEO_KHZ800)
#define NEO_METER_BRIGHTNESS 255
#define NEO_METER_NUM_LEDS   (METER_KUL_FIRST + METER_KUL_LEDS)   // total of all meters in series

#define METER_VIND_FIRST        0      // VINDENERGI
#define METER_VIND_LEDS        20
#define METER_VIND_REVERSE  false

#define METER_SOL_FIRST        (METER_VIND_FIRST + METER_VIND_LEDS)   // SOLENERGI
#define METER_SOL_LEDS         20
#define METER_SOL_REVERSE   false

#define METER_KV_FIRST         (METER_SOL_FIRST + METER_SOL_LEDS)     // KRAFT/VARME (potentiometer AN1.2)
#define METER_KV_LEDS          20
#define METER_KV_REVERSE    false

#define METER_KUL_FIRST        (METER_KV_FIRST + METER_KV_LEDS)       // KULKRAFT (potentiometer)
#define METER_KUL_LEDS         20
#define METER_KUL_REVERSE   false

// All LED outputs must be on pins 34-41: those have 3.3->5V level shifting.
// 36 = grid meters, 37 = production meter, 38 = source meters, 41 = sun,
// 34/35/39/40 = spare.

// --- NeoPixel grid strip: BEHOV -> FJERNVARME in one chain ------------------
#define NEO_GRID_PIN         36   // LS2.1
#define NEO_GRID_TYPE        (NEO_GRB + NEO_KHZ800)
#define NEO_GRID_BRIGHTNESS  255
#define NEO_GRID_NUM_LEDS    (METER_FJV_FIRST + METER_FJV_LEDS)   // total of all meters in series

#define METER_BEHOV_FIRST       0      // ELKØBINGS ENERGIBEHOV
#define METER_BEHOV_LEDS       50
#define METER_BEHOV_REVERSE false

#define METER_FJV_FIRST        (METER_BEHOV_FIRST + METER_BEHOV_LEDS)     // FJERNVARME (same value as KRAFT/VARME)
#define METER_FJV_LEDS         10
#define METER_FJV_REVERSE   false

// --- NeoPixel production strip: SAMLET on its own ---------------------------
#define NEO_PROD_PIN         37   // LS2.2
#define NEO_PROD_TYPE        (NEO_GRB + NEO_KHZ800)
#define NEO_PROD_BRIGHTNESS  255
#define NEO_PROD_NUM_LEDS    (METER_SAMLET_FIRST + METER_SAMLET_LEDS)

#define METER_SAMLET_FIRST      0      // SAMLET ENERGIPRODUKTION
#define METER_SAMLET_LEDS      74
#define METER_SAMLET_REVERSE false


// =============================================================================
//  CONFIG – BEHAVIOUR
// =============================================================================

// --- General ---
#define RUN_STARTUP_TEST          1      // wipe meters, sectors, windmill, sun at boot
#define DEBUG_PRINT               1      // status line on Serial every second

// --- Time ---
#define DAY_LENGTH_SECONDS     120.0f    // one model day in real seconds
#define CLOCK_DISPLAY_STEP_MIN    1      // clock display resolution in model minutes

// --- PWM ---
#define PWM_RESOLUTION_BITS      12
#define SECTOR_PWM_FREQUENCY   4000.0f
#define WINDMILL_PWM_FREQUENCY 20000.0f  // above hearing, no motor whine
#define SECTOR_GAMMA            2.2f     // perceptual dimming of sector lights
#define SECTOR1_MAX_LEVEL       1.0f     // per-sector brightness trim 0..1
#define SECTOR2_MAX_LEVEL       1.0f
#define SECTOR3_MAX_LEVEL       1.0f
#define SECTOR4_MAX_LEVEL       1.0f
#define SECTOR5_MAX_LEVEL       1.0f
#define SECTOR6_MAX_LEVEL       1.0f
#define SECTOR7_MAX_LEVEL       1.0f
#define SWITCH_DEBOUNCE_MS       20

// --- Sun ---
#define SUNRISE_HOUR             6.0f
#define SUNSET_HOUR             20.0f
#define TWILIGHT_HOURS          0.75f    // glow before sunrise / after sunset
#define SUN_PEAK_IRRADIANCE   1000.0f    // W/m2 at solar noon (display)
#define SUN_IRRADIANCE_EXP      1.3f     // shape of the irradiance curve
#define SUN_MAX_POWER           0.30f    // solar park peak, fraction of full demand

// --- Sun matrix colour ---
#define SUN_COLOR_LOW         0xFF5000   // sunrise / sunset: orange
#define SUN_COLOR_NOON        0xFFD040   // midday: bright yellow
#define SUN_COLOR_TRANSITION    0.5f     // elevation (0..1) where colour reaches NOON
#define SUN_MATRIX_MAX_LEVEL    160      // 0..255 brightness cap (256 LEDs ≈ 15 A at full white!)
#define SUN_MATRIX_GAMMA        2.0f

// --- Wind (Ornstein-Uhlenbeck: slow weather + faster gusts, in model hours) ---
#define WIND_MEAN_SPEED         7.0f     // m/s, typical for Zealand
#define WIND_BASE_STD           2.5f     // m/s, spread of the weather
#define WIND_BASE_TAU_HOURS     3.0f     // how fast the weather changes
#define WIND_GUST_STD           0.5f     // m/s
#define WIND_GUST_TAU_HOURS     0.5f
#define WIND_SMOOTH_HOURS       0.3f     // low-pass on the final wind speed (0 = off); higher = calmer
#define WIND_DIURNAL_AMP        1.0f     // m/s, windier in the afternoon
#define WIND_DIURNAL_PEAK_HOUR 14.0f
#define WIND_MAX_SPEED         25.0f

// --- Wind turbine power curve ---
#define TURBINE_CUT_IN          3.0f     // m/s
#define TURBINE_RATED          12.0f     // m/s
#define TURBINE_CUT_OUT        25.0f     // m/s
#define WIND_MAX_POWER          0.45f    // fraction of full demand at rated wind

// --- Windmill model motor ---
#define WINDMILL_MIN_WIND       2.0f     // m/s – below this the windmill stands still
#define WINDMILL_FULL_WIND     15.0f     // m/s – full speed
#define WINDMILL_PWM_MIN        0.25f    // lowest level where the motor still turns
#define WINDMILL_PWM_MAX        0.5f     // max duty – motor must not get more
#define WINDMILL_KICK_LEVEL     0.5f     // start pulse to overcome stiction
#define WINDMILL_KICK_MS        150
#define WINDMILL_SMOOTH_SEC     1.5f     // inertia of the rotor

// --- Power plant ---
#define PLANT_MAX_POWER         1.0f
#define POT_RAW_MIN              10      // analogRead (10 bit) at the bottom end
#define POT_RAW_MAX            1013
#define POT_REVERSED          false

// --- Kraft/varme plant (CHP) ---
#define KV_MAX_POWER            0.5f     // electricity at full pot, fraction of full demand
#define KV_POT_RAW_MIN          10
#define KV_POT_RAW_MAX        1013
#define KV_POT_REVERSED       false

// --- Grid balance ---
#define BLACKOUT_THRESHOLD      0.20f    // shortage (of demand) where blackout starts
#define BLACKOUT_RECOVER        0.15f    // shortage below which sectors come back
#define BLACKOUT_FIRST_DELAY_MS  800
#define BLACKOUT_STEP_MS         700
#define RECONNECT_FIRST_DELAY_MS 600
#define RECONNECT_STEP_MS        500
#define BLACKOUT_ORDER   { 3, 6, 4, 2, 5, 1, 0 }   // sector index order for drop-out
#define BROWNOUT_DIM            0.25f    // lights dim this much at max stress
#define FLICKER_MAX_RATE_HZ     12.0f    // flicker events per second at max stress
#define FLICKER_MIN_MS           20
#define FLICKER_MAX_MS          120
#define SECTOR_DROPOUT_MS       450      // stutter before a sector goes dark

// --- Meters ---
#define PRODUCTION_METER_MAX    1.5f     // SAMLET strip full scale (fraction of full demand)
#define DEMAND_METER_MAX        1.0f
#define PRODUCTION_GREEN_MARGIN 0.15f    // overproduction shown green up to demand + this

#define COLOR_VIND            0x3060FF
#define COLOR_SOL             0xFFB000
#define COLOR_KRAFTVARME      0xFF7000
#define COLOR_KUL             0xFF1800
#define COLOR_BEHOV           0x40A0FF
#define COLOR_FJERNVARME      0xFF3030
#define COLOR_PROD_UNDER      0xB000FF   // purple: production up to demand
#define COLOR_PROD_OK         0x00FF30   // green : slight overproduction
#define COLOR_PROD_OVER       0xFF0000   // red   : too much overproduction

// --- 7-segment ---
#define DISPLAY_BRIGHTNESS       15      // 0..15

// --- Update rates ---
#define MODEL_UPDATE_MS           5
#define STRIP_UPDATE_MS          20
#define MATRIX_UPDATE_MS         33
#define DISPLAY_UPDATE_MS       100
#define POT_READ_MS              10


// =============================================================================
//  Helpers
// =============================================================================

const uint32_t PWM_MAX_VALUE = (1UL << PWM_RESOLUTION_BITS) - 1;

float randUniform(){                       // (0, 1]
  return (random(0x7FFFFFFF) + 1.0f) / 2147483648.0f;
}

float randGauss(){                         // N(0,1), Box-Muller
  static bool  hasSpare = false;
  static float spare    = 0.0f;
  if(hasSpare){ hasSpare = false; return spare; }
  float r  = sqrtf(-2.0f * logf(randUniform()));
  float th = 2.0f * PI * randUniform();
  spare    = r * sinf(th);
  hasSpare = true;
  return r * cosf(th);
}

float clamp01(float v){ return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

float smoothstep01(float x){ x = clamp01(x); return x * x * (3.0f - 2.0f * x); }

uint32_t scaleColor(uint32_t c, float s){
  s = clamp01(s);
  uint8_t r = ((c >> 16) & 0xFF) * s;
  uint8_t g = ((c >>  8) & 0xFF) * s;
  uint8_t b = ( c        & 0xFF) * s;
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

// First-order low-pass with a time constant (seconds)
struct OnePole {
  float value = 0.0f;
  float process(float in, float dtSec, float tauSec){
    float a = (tauSec <= 0.0f) ? 1.0f : 1.0f - expf(-dtSec / tauSec);
    value += (in - value) * a;
    return value;
  }
};


// =============================================================================
//  ModelClock – the day/night cycle of Elkøbing
// =============================================================================

class ModelClock {
public:
  // Advance by real seconds; returns elapsed model hours (0 while paused)
  float advance(float dtSec){
    if(!m_running) return 0.0f;
    float dh = dtSec * 24.0f / DAY_LENGTH_SECONDS;
    m_hours += dh;
    while(m_hours >= 24.0f) m_hours -= 24.0f;
    return dh;
  }
  void  toggle()            { m_running = !m_running; }
  void  reset()             { m_running = false; m_hours = 0.0f; }
  void  setHours(float h)   { while(h < 0) h += 24.0f; while(h >= 24.0f) h -= 24.0f; m_hours = h; }
  float hours() const       { return m_hours; }
  bool  running() const     { return m_running; }

private:
  float m_hours   = 0.0f;
  bool  m_running = false;
};


// =============================================================================
//  SunModel – follows the time of day slavishly
// =============================================================================

class SunModel {
public:
  void update(float hourOfDay){
    float dayLen = SUNSET_HOUR - SUNRISE_HOUR;

    float x = (hourOfDay - SUNRISE_HOUR) / dayLen;
    m_elevation  = (x > 0.0f && x < 1.0f) ? sinf(PI * x) : 0.0f;
    m_irradiance = SUN_PEAK_IRRADIANCE * powf(m_elevation, SUN_IRRADIANCE_EXP);
    m_power      = SUN_MAX_POWER * m_irradiance / SUN_PEAK_IRRADIANCE;

    // Light in the model includes a short twilight glow
    float xt = (hourOfDay - (SUNRISE_HOUR - TWILIGHT_HOURS)) / (dayLen + 2.0f * TWILIGHT_HOURS);
    m_light  = (xt > 0.0f && xt < 1.0f) ? sinf(PI * xt) : 0.0f;

    // 0 = orange (low sun) .. 1 = bright yellow (high sun)
    m_warmth = smoothstep01(m_elevation / SUN_COLOR_TRANSITION);
  }

  float elevation()  const { return m_elevation; }   // 0..1
  float irradiance() const { return m_irradiance; }  // W/m2
  float power()      const { return m_power; }       // fraction of full demand
  float light()      const { return m_light; }       // 0..1 incl. twilight
  float warmth()     const { return m_warmth; }      // 0..1 colour mix

private:
  float m_elevation = 0, m_irradiance = 0, m_power = 0, m_light = 0, m_warmth = 0;
};


// =============================================================================
//  WindModel – stochastic wind: slow weather + gusts + afternoon bump.
//  Runs in model time, so it freezes when the clock is paused.
// =============================================================================

class WindModel {
public:
  void begin(float hourOfDay){
    m_base = WIND_MEAN_SPEED + WIND_BASE_STD * randGauss();
    m_gust = 0.0f;
    m_speed = rawSpeed(hourOfDay);
    m_power = WIND_MAX_POWER * turbineCurve(m_speed);
  }

  void update(float dtHours, float hourOfDay){
    if(dtHours <= 0.0f) return;
    // Exact Ornstein-Uhlenbeck steps (stable for any dt)
    float a = expf(-dtHours / WIND_BASE_TAU_HOURS);
    m_base  = WIND_MEAN_SPEED + (m_base - WIND_MEAN_SPEED) * a
            + WIND_BASE_STD * sqrtf(1.0f - a * a) * randGauss();
    float g = expf(-dtHours / WIND_GUST_TAU_HOURS);
    m_gust  = m_gust * g + WIND_GUST_STD * sqrtf(1.0f - g * g) * randGauss();

    // Smooth the result, in model time so it also freezes on pause
    float v = rawSpeed(hourOfDay);
    float k = (WIND_SMOOTH_HOURS > 0.0f) ? 1.0f - expf(-dtHours / WIND_SMOOTH_HOURS) : 1.0f;
    m_speed += (v - m_speed) * k;
    m_power  = WIND_MAX_POWER * turbineCurve(m_speed);
  }

  float speed() const { return m_speed; }   // m/s
  float power() const { return m_power; }   // fraction of full demand

  static float turbineCurve(float v){       // 0..1
    if(v < TURBINE_CUT_IN || v >= TURBINE_CUT_OUT) return 0.0f;
    if(v >= TURBINE_RATED) return 1.0f;
    const float ci3 = TURBINE_CUT_IN * TURBINE_CUT_IN * TURBINE_CUT_IN;
    const float r3  = TURBINE_RATED  * TURBINE_RATED  * TURBINE_RATED;
    return (v * v * v - ci3) / (r3 - ci3);
  }

private:
  float rawSpeed(float hourOfDay) const {
    float diurnal    = WIND_DIURNAL_AMP * cosf(2.0f * PI * (hourOfDay - WIND_DIURNAL_PEAK_HOUR) / 24.0f);
    float turbulence = (m_base > 0.0f ? m_base : 0.0f) / WIND_MEAN_SPEED;   // gusts scale with wind
    float v = m_base + diurnal + m_gust * turbulence;
    return constrain(v, 0.0f, WIND_MAX_SPEED);
  }

  float m_base = WIND_MEAN_SPEED, m_gust = 0, m_speed = 0, m_power = 0;
};


// =============================================================================
//  Windmill – the physical model windmill (DC motor on a MOSFET)
// =============================================================================

class Windmill {
public:
  Windmill(uint8_t pin) : m_pin(pin) {}

  void begin(){
    pinMode(m_pin, OUTPUT);
    analogWriteFrequency(m_pin, WINDMILL_PWM_FREQUENCY);
    write(0.0f);
  }

  void update(float windSpeed, float dtSec, uint32_t nowMs){
    float target = 0.0f;
    if(windSpeed >= WINDMILL_MIN_WIND){
      float x = (windSpeed - WINDMILL_MIN_WIND) / (WINDMILL_FULL_WIND - WINDMILL_MIN_WIND);
      target  = WINDMILL_PWM_MIN + clamp01(x) * (WINDMILL_PWM_MAX - WINDMILL_PWM_MIN);
    }
    float level = m_smooth.process(target, dtSec, WINDMILL_SMOOTH_SEC);

    bool shouldTurn = level >= WINDMILL_PWM_MIN * 0.9f;
    if(shouldTurn && !m_turning) m_kickUntilMs = nowMs + WINDMILL_KICK_MS;
    m_turning = shouldTurn;

    if(!m_turning)                  write(0.0f);
    else if(nowMs < m_kickUntilMs)  write(max(level, WINDMILL_KICK_LEVEL));
    else                            write(level);
  }

  void write(float level){ m_level = clamp01(level); analogWrite(m_pin, m_level * PWM_MAX_VALUE); }
  float level() const { return m_level; }
  bool  turning() const { return m_level > 0.0f; }

private:
  uint8_t  m_pin;
  OnePole  m_smooth;
  bool     m_turning     = false;
  uint32_t m_kickUntilMs = 0;
  float    m_level       = 0.0f;
};


// =============================================================================
//  CitySector – one sector of Elkøbing: toggle switch + lights on a MOSFET.
//  The PowerGrid tells it how stressed the grid is and whether it is connected.
// =============================================================================

class CitySector {
public:
  CitySector(const char* name, uint8_t switchPin, uint8_t pwmPin, float maxLevel = 1.0f)
    : m_name(name), m_switchPin(switchPin), m_pwmPin(pwmPin), m_maxLevel(maxLevel) {}

  void begin(){
    m_switch.attach(m_switchPin, INPUT_PULLUP);
    m_switch.interval(SWITCH_DEBOUNCE_MS);
    m_switchedOn = (digitalRead(m_switchPin) == SWITCH_ON_LEVEL);
    pinMode(m_pwmPin, OUTPUT);
    analogWriteFrequency(m_pwmPin, SECTOR_PWM_FREQUENCY);
    write(0.0f);
  }

  // Returns true when the switch changed
  bool readSwitch(){
    if(m_switch.update()){
      bool on = (m_switch.read() == SWITCH_ON_LEVEL);
      if(on != m_switchedOn){ m_switchedOn = on; return true; }
    }
    return false;
  }

  void setConnected(bool connected, uint32_t nowMs){
    if(connected == m_connected) return;
    m_connected     = connected;
    m_glitchUntilMs = 0;
    if(!connected && m_switchedOn) m_dyingUntilMs = nowMs + SECTOR_DROPOUT_MS;
  }

  void setStress(float stress){ m_stress = clamp01(stress); }   // 0 = stable, 1 = about to fail

  void update(uint32_t nowMs, float dtSec){
    float level = 0.0f;

    if(m_switchedOn && m_connected){
      level = 1.0f - BROWNOUT_DIM * m_stress;
      if(nowMs < m_glitchUntilMs){
        level *= m_glitchLevel;
      }
      else if(m_stress > 0.0f && randUniform() < m_stress * FLICKER_MAX_RATE_HZ * dtSec){
        startGlitch(nowMs, 0.2f + 0.8f * m_stress);
        level *= m_glitchLevel;
      }
    }
    else if(m_switchedOn && nowMs < m_dyingUntilMs){
      // Being dropped from the grid: stutter before going dark
      if(nowMs >= m_glitchUntilMs){
        startGlitch(nowMs, 0.5f);
        if(random(2)) m_glitchLevel = 0.0f;
      }
      level = m_glitchLevel;
    }

    write(level);
  }

  // Direct output, used by the startup test
  void write(float level){
    m_level = clamp01(level);
    analogWrite(m_pwmPin, powf(m_level, SECTOR_GAMMA) * m_maxLevel * PWM_MAX_VALUE);
  }

  const char* name()      const { return m_name; }
  bool  isSwitchedOn()    const { return m_switchedOn; }
  bool  isConnected()     const { return m_connected; }
  bool  isLit()           const { return m_switchedOn && m_connected; }
  float level()           const { return m_level; }

private:
  // depth 0..1: how deep the dip can go
  void startGlitch(uint32_t nowMs, float depth){
    m_glitchLevel   = 1.0f - depth * randUniform();
    m_glitchUntilMs = nowMs + random(FLICKER_MIN_MS, FLICKER_MAX_MS + 1);
  }

  const char* m_name;
  uint8_t  m_switchPin, m_pwmPin;
  float    m_maxLevel;
  Bounce   m_switch;

  bool     m_switchedOn    = false;
  bool     m_connected     = true;
  float    m_stress        = 0.0f;
  float    m_level         = 0.0f;
  float    m_glitchLevel   = 1.0f;
  uint32_t m_glitchUntilMs = 0;
  uint32_t m_dyingUntilMs  = 0;
};


// =============================================================================
//  PowerGrid – compares production with demand, drives flicker and blackout
// =============================================================================

class PowerGrid {
public:
  PowerGrid(CitySector** sectors, uint8_t count, const uint8_t* order)
    : m_sectors(sectors), m_count(count), m_order(order) {}

  void update(float production, uint32_t nowMs){
    uint8_t on = 0;
    for(uint8_t i = 0; i < m_count; i++) if(m_sectors[i]->isSwitchedOn()) on++;

    m_demand     = (float)on / m_count;
    m_production = production;
    m_shortage   = (m_demand > 0.0f) ? clamp01((m_demand - production) / m_demand) : 0.0f;

    if(!m_blackout && m_shortage > BLACKOUT_THRESHOLD){
      m_blackout   = true;
      m_nextStepMs = nowMs + BLACKOUT_FIRST_DELAY_MS;
    }
    else if(m_blackout && m_shortage < BLACKOUT_RECOVER){
      m_blackout   = false;
      m_nextStepMs = nowMs + RECONNECT_FIRST_DELAY_MS;
    }

    if((int32_t)(nowMs - m_nextStepMs) >= 0){
      if(m_blackout){ if(dropNext(nowMs))      m_nextStepMs = nowMs + BLACKOUT_STEP_MS;  }
      else          { if(reconnectNext(nowMs)) m_nextStepMs = nowMs + RECONNECT_STEP_MS; }
    }

    float stress = m_blackout ? 1.0f : m_shortage / BLACKOUT_THRESHOLD;
    for(uint8_t i = 0; i < m_count; i++) m_sectors[i]->setStress(stress);
  }

  float demand()     const { return m_demand; }      // 0..1
  float production() const { return m_production; }
  float shortage()   const { return m_shortage; }    // 0..1 of demand
  bool  blackout()   const { return m_blackout; }

  uint8_t droppedCount() const {
    uint8_t n = 0;
    for(uint8_t i = 0; i < m_count; i++) if(!m_sectors[i]->isConnected()) n++;
    return n;
  }

private:
  bool dropNext(uint32_t nowMs){
    for(uint8_t k = 0; k < m_count; k++){
      CitySector* s = m_sectors[m_order[k]];
      if(s->isConnected() && s->isSwitchedOn()){ s->setConnected(false, nowMs); return true; }
    }
    return false;
  }

  bool reconnectNext(uint32_t nowMs){
    for(uint8_t k = 0; k < m_count; k++){
      CitySector* s = m_sectors[m_order[k]];
      if(!s->isConnected()){
        s->setConnected(true, nowMs);
        if(s->isSwitchedOn()) return true;   // dark sectors reconnect without waiting
      }
    }
    return false;
  }

  CitySector**   m_sectors;
  uint8_t        m_count;
  const uint8_t* m_order;

  float    m_demand = 0, m_production = 0, m_shortage = 0;
  bool     m_blackout   = false;
  uint32_t m_nextStepMs = 0;
};


// =============================================================================
//  LEDMeter – a bar meter on a range of LEDs in a strip
//
//  LEDMeterBase holds the bar logic. LEDMeter<Strip> puts it on any strip class
//  with setPixelColor(n, 0xRRGGBB) and numPixels(), e.g. Adafruit_NeoPixel
//  or Adafruit_DotStar. Keep meters in a LEDMeterBase* array to
//  update them together whatever strip they are on.
// =============================================================================

class LEDMeterBase {
public:
  LEDMeterBase(uint16_t first, uint16_t count, bool reverse,
               float minValue, float maxValue, uint32_t color)
    : m_first(first), m_count(count), m_reverse(reverse)
    , m_min(minValue), m_max(maxValue), m_color(color) {}

  virtual ~LEDMeterBase() {}

  void     setValue(float v)    { m_value = v; }
  float    value() const        { return m_value; }
  void     setColor(uint32_t c) { m_color = c; }
  uint32_t color() const        { return m_color; }

  void update(){
    if(!valid()) return;
    float pct = (m_max == m_min) ? 0.0f : clamp01((m_value - m_min) / (m_max - m_min));
    float numOn    = pct * m_count;
    int   numFull  = (int)numOn;
    float fraction = numOn - numFull;

    for(uint16_t i = 0; i < m_count; i++){
      uint32_t c = 0;
      if(i < numFull)                       c = colorAt(i);
      else if(i == numFull && fraction > 0) c = scaleColor(colorAt(i), fraction);
      setPixel(pixel(i), c);
    }
  }

  void fill(uint32_t c){
    if(!valid()) return;
    for(uint16_t i = 0; i < m_count; i++) setPixel(pixel(i), c);
  }

protected:
  virtual uint32_t colorAt(uint16_t /*i*/){ return m_color; }

  // The strip behind the meter
  virtual void     setPixel(uint16_t n, uint32_t c) = 0;
  virtual uint16_t stripPixels() const = 0;

  // The value a pixel represents (its centre)
  float pixelValue(uint16_t i) const { return m_min + (i + 0.5f) / m_count * (m_max - m_min); }

private:
  bool     valid() const       { return m_count > 0 && m_first + m_count <= stripPixels(); }
  uint16_t pixel(uint16_t i) const { return m_first + (m_reverse ? m_count - 1 - i : i); }

  uint16_t m_first, m_count;
  bool     m_reverse;
  float    m_min, m_max;
  float    m_value = 0.0f;
  uint32_t m_color;
};

template<class Strip>
class LEDMeter : public LEDMeterBase {
public:
  LEDMeter(Strip* strip, uint16_t first, uint16_t count, bool reverse,
           float minValue, float maxValue, uint32_t color)
    : LEDMeterBase(first, count, reverse, minValue, maxValue, color), m_strip(strip) {}

protected:
  void     setPixel(uint16_t n, uint32_t c) override { m_strip->setPixelColor(n, c); }
  uint16_t stripPixels() const override { return m_strip ? m_strip->numPixels() : 0; }

private:
  Strip* m_strip;
};

// SAMLET ENERGIPRODUKTION: purple up to demand, green for slight, red for large overproduction
template<class Strip>
class ProductionMeter : public LEDMeter<Strip> {
public:
  using LEDMeter<Strip>::LEDMeter;
  void setDemand(float d){ m_demand = d; }

protected:
  uint32_t colorAt(uint16_t i) override {
    float v = this->pixelValue(i);
    if(v <= m_demand)                           return COLOR_PROD_UNDER;
    if(v <= m_demand + PRODUCTION_GREEN_MARGIN) return COLOR_PROD_OK;
    return COLOR_PROD_OVER;
  }

private:
  float m_demand = 0.0f;
};


// =============================================================================
//  SunMatrix – the 16x16 NeoPixel sun in the lid. One colour, dimmed by the sun.
// =============================================================================

class SunMatrix {
public:
  SunMatrix() : m_pixels(SUN_MATRIX_LEDS, SUN_MATRIX_PIN, SUN_MATRIX_TYPE) {}

  void begin(){ m_pixels.begin(); m_pixels.clear(); m_pixels.show(); }

  void render(float light, float warmth){
    float level = (SUN_MATRIX_MAX_LEVEL / 255.0f) * powf(clamp01(light), SUN_MATRIX_GAMMA);
    uint32_t c  = mix(SUN_COLOR_LOW, SUN_COLOR_NOON, clamp01(warmth));
    show(scaleColor(c, level));
  }

  void show(uint32_t c){
    if(c == m_last) return;   // a show() takes ~8 ms – only when something changed
    m_pixels.fill(c);
    m_pixels.show();
    m_last = c;
  }

private:
  static uint32_t mix(uint32_t a, uint32_t b, float t){
    uint8_t r = ((a >> 16) & 0xFF) + (((int)((b >> 16) & 0xFF) - (int)((a >> 16) & 0xFF)) * t);
    uint8_t g = ((a >>  8) & 0xFF) + (((int)((b >>  8) & 0xFF) - (int)((a >>  8) & 0xFF)) * t);
    uint8_t bl= ( a        & 0xFF) + (((int)( b        & 0xFF) - (int)( a        & 0xFF)) * t);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | bl;
  }

  Adafruit_NeoPixel m_pixels;
  uint32_t          m_last = 0xFFFFFFFF;
};


// =============================================================================
//  PanelDisplays – the three 7-segment displays on the weather panel
// =============================================================================

class PanelDisplays {
public:
  void begin(){
    m_clockOk = m_clock.begin(DISPLAY_CLOCK_ADDR);
    m_sunOk   = m_sun  .begin(DISPLAY_SUN_ADDR);
    m_windOk  = m_wind .begin(DISPLAY_WIND_ADDR);
    if(m_clockOk) m_clock.setBrightness(DISPLAY_BRIGHTNESS);
    if(m_sunOk)   m_sun  .setBrightness(DISPLAY_BRIGHTNESS);
    if(m_windOk)  m_wind .setBrightness(DISPLAY_BRIGHTNESS);
  }

  void showClock(float hours, bool colon){
    if(!m_clockOk) return;
    int minutes = ((int)(hours * 60.0f) / CLOCK_DISPLAY_STEP_MIN) * CLOCK_DISPLAY_STEP_MIN;
    int hh = (minutes / 60) % 24, mm = minutes % 60;
    m_clock.writeDigitNum(0, hh / 10);
    m_clock.writeDigitNum(1, hh % 10);
    m_clock.drawColon(colon);
    m_clock.writeDigitNum(3, mm / 10);
    m_clock.writeDigitNum(4, mm % 10);
    m_clock.writeDisplay();
  }

  void showSun(float wattPerM2){
    if(!m_sunOk) return;
    m_sun.print((int)(wattPerM2 + 0.5f));
    m_sun.writeDisplay();
  }

  void showWind(float metersPerSecond){
    if(!m_windOk) return;
    m_wind.print(metersPerSecond, 1);
    m_wind.writeDisplay();
  }

  void showTest(){
    if(m_clockOk){ m_clock.print(8888); m_clock.drawColon(true); m_clock.writeDisplay(); }
    if(m_sunOk)  { m_sun  .print(8888); m_sun  .writeDisplay(); }
    if(m_windOk) { m_wind .print(8888); m_wind .writeDisplay(); }
  }

  bool clockOk() const { return m_clockOk; }
  bool sunOk()   const { return m_sunOk; }
  bool windOk()  const { return m_windOk; }

private:
  Adafruit_7segment m_clock, m_sun, m_wind;
  bool m_clockOk = false, m_sunOk = false, m_windOk = false;
};


// =============================================================================
//  Objects
// =============================================================================

// --- Sectors ---
#define NUM_SECTORS 7
CitySector sectorEtagebolig  ("Etagebolig"          , SECTOR1_SWITCH_PIN, SECTOR1_PWM_PIN, SECTOR1_MAX_LEVEL);
CitySector sectorEnfamilie   ("Enfamilie Bolig"     , SECTOR2_SWITCH_PIN, SECTOR2_PWM_PIN, SECTOR2_MAX_LEVEL);
CitySector sectorOffentlig   ("Offentlig Sektor"    , SECTOR3_SWITCH_PIN, SECTOR3_PWM_PIN, SECTOR3_MAX_LEVEL);
CitySector sectorIndustri    ("Industri/Produktion" , SECTOR4_SWITCH_PIN, SECTOR4_PWM_PIN, SECTOR4_MAX_LEVEL);
CitySector sectorHandel      ("Handel/Service"      , SECTOR5_SWITCH_PIN, SECTOR5_PWM_PIN, SECTOR5_MAX_LEVEL);
CitySector sectorJernbane    ("Jernbane"            , SECTOR6_SWITCH_PIN, SECTOR6_PWM_PIN, SECTOR6_MAX_LEVEL);
CitySector sectorLandbrug    ("Landbrug"            , SECTOR7_SWITCH_PIN, SECTOR7_PWM_PIN, SECTOR7_MAX_LEVEL);

CitySector* sectors[NUM_SECTORS] = {
  &sectorEtagebolig, &sectorEnfamilie, &sectorOffentlig, &sectorIndustri,
  &sectorHandel, &sectorJernbane, &sectorLandbrug
};
const uint8_t blackoutOrder[NUM_SECTORS] = BLACKOUT_ORDER;

// Every dimmed output must be on a PWM-capable pin
static_assert(digitalPinHasPWM(SECTOR1_PWM_PIN) && digitalPinHasPWM(SECTOR2_PWM_PIN) &&
              digitalPinHasPWM(SECTOR3_PWM_PIN) && digitalPinHasPWM(SECTOR4_PWM_PIN) &&
              digitalPinHasPWM(SECTOR5_PWM_PIN) && digitalPinHasPWM(SECTOR6_PWM_PIN) &&
              digitalPinHasPWM(SECTOR7_PWM_PIN), "SECTORn_PWM_PIN must be a PWM pin");
static_assert(digitalPinHasPWM(WINDMILL_PWM_PIN), "WINDMILL_PWM_PIN must be a PWM pin");

PowerGrid grid(sectors, NUM_SECTORS, blackoutOrder);

// --- Models ---
ModelClock modelClock;
SunModel   sun;
WindModel  wind;
Windmill   windmill(WINDMILL_PWM_PIN);

// --- NeoPixel grid strip ---
Adafruit_NeoPixel neoGrid(NEO_GRID_NUM_LEDS, NEO_GRID_PIN, NEO_GRID_TYPE);

// --- NeoPixel production strip ---
Adafruit_NeoPixel neoProd(NEO_PROD_NUM_LEDS, NEO_PROD_PIN, NEO_PROD_TYPE);

// --- NeoPixel meter strip ---
Adafruit_NeoPixel neoMeters(NEO_METER_NUM_LEDS, NEO_METER_PIN, NEO_METER_TYPE);

#define IS_LS_PIN(p) ((p) >= 34 && (p) <= 41)
static_assert(IS_LS_PIN(NEO_METER_PIN) && IS_LS_PIN(NEO_GRID_PIN) && IS_LS_PIN(NEO_PROD_PIN) &&
              IS_LS_PIN(SUN_MATRIX_PIN), "LED pins must be level-shifted pins 34-41");
static_assert(NEO_METER_PIN != NEO_GRID_PIN && NEO_METER_PIN != NEO_PROD_PIN &&
              NEO_METER_PIN != SUN_MATRIX_PIN && NEO_GRID_PIN != NEO_PROD_PIN &&
              NEO_GRID_PIN != SUN_MATRIX_PIN && NEO_PROD_PIN != SUN_MATRIX_PIN,
              "Each LED strip needs its own pin");

// --- LED meters ---  values are fractions; source meters show % of their own capacity
typedef LEDMeter<Adafruit_NeoPixel> NeoMeter;

NeoMeter meterVind      (&neoMeters, METER_VIND_FIRST, METER_VIND_LEDS, METER_VIND_REVERSE, 0, 1, COLOR_VIND);
NeoMeter meterSol       (&neoMeters, METER_SOL_FIRST , METER_SOL_LEDS , METER_SOL_REVERSE , 0, 1, COLOR_SOL);
NeoMeter meterKraftVarme(&neoMeters, METER_KV_FIRST  , METER_KV_LEDS  , METER_KV_REVERSE  , 0, 1, COLOR_KRAFTVARME);
NeoMeter meterKul       (&neoMeters, METER_KUL_FIRST , METER_KUL_LEDS , METER_KUL_REVERSE , 0, 1, COLOR_KUL);
NeoMeter meterBehov     (&neoGrid, METER_BEHOV_FIRST , METER_BEHOV_LEDS , METER_BEHOV_REVERSE , 0, DEMAND_METER_MAX, COLOR_BEHOV);
ProductionMeter<Adafruit_NeoPixel> meterSamlet(&neoProd, METER_SAMLET_FIRST, METER_SAMLET_LEDS, METER_SAMLET_REVERSE, 0, PRODUCTION_METER_MAX, COLOR_PROD_UNDER);
NeoMeter meterFjernvarme(&neoGrid, METER_FJV_FIRST   , METER_FJV_LEDS   , METER_FJV_REVERSE   , 0, 1, COLOR_FJERNVARME);

#define NUM_METERS 7
LEDMeterBase* meters[NUM_METERS] = {
  &meterVind, &meterSol, &meterKraftVarme, &meterKul, &meterBehov, &meterSamlet, &meterFjernvarme
};

// --- Panel ---
SunMatrix     sunMatrix;
PanelDisplays displays;
Bounce        startPauseButton;
Bounce        resetButton;

// --- Power plant ---
float   plantPot = 0.0f;       // 0..1
OnePole plantPotFilter;
float   plantPower = 0.0f;
float   kvPot = 0.0f;          // 0..1
OnePole kvPotFilter;
float   kvPower = 0.0f;

// --- Display smoothing ---
OnePole sunDisplayFilter, windDisplayFilter;

// --- Timers ---
elapsedMillis modelTimer, stripTimer, matrixTimer, displayTimer, potTimer, debugTimer;
bool debugEnabled = DEBUG_PRINT;


// =============================================================================
//  Setup
// =============================================================================

void showMeterStrips(){
  neoGrid.show();
  neoProd.show();
  neoMeters.show();
}

float readPotPin(uint8_t pin, int rawMin, int rawMax, bool reversed){
  float v = clamp01((float)(analogRead(pin) - rawMin) / (rawMax - rawMin));
  return reversed ? 1.0f - v : v;
}

void readPot(float dtSec){
  plantPot = plantPotFilter.process(readPotPin(PLANT_POT_PIN, POT_RAW_MIN, POT_RAW_MAX, POT_REVERSED), dtSec, 0.05f);
  kvPot    = kvPotFilter   .process(readPotPin(KV_POT_PIN, KV_POT_RAW_MIN, KV_POT_RAW_MAX, KV_POT_REVERSED), dtSec, 0.05f);
}

void seedRandom(){
  uint32_t seed = micros();
  for(int i = 0; i < 32; i++){
    seed = (seed << 1) ^ (analogRead(PLANT_POT_PIN) & 1) ^ micros();
    delayMicroseconds(37);
  }
  randomSeed(seed);
}

void startupTest(){
  Serial.println("Startup test");
  displays.showTest();
  digitalWrite(START_PAUSE_LED_PIN, START_PAUSE_LED_ON);

  for(uint8_t i = 0; i < NUM_METERS; i++){
    meters[i]->fill(meters[i]->color());
    showMeterStrips();
    delay(300);
  }
  delay(500);
  for(uint8_t i = 0; i < NUM_METERS; i++) meters[i]->fill(0);
  showMeterStrips();

  for(uint8_t i = 0; i < NUM_SECTORS; i++){ sectors[i]->write(1.0f); delay(250); }
  delay(500);
  for(uint8_t i = 0; i < NUM_SECTORS; i++) sectors[i]->write(0.0f);

  windmill.write(WINDMILL_KICK_LEVEL);
  delay(1000);
  windmill.write(0.0f);

  for(int k = 0; k <= 100; k++){ sunMatrix.render(k / 100.0f, k / 100.0f); delay(15); }
  for(int k = 100; k >= 0; k--){ sunMatrix.render(k / 100.0f, k / 100.0f); delay(15); }
}

void setup(){
  Serial.begin(115200);
  while(!Serial && millis() < 1500) {}
  Serial.println("Elkøbing v2  build " __DATE__ " " __TIME__);

  analogWriteResolution(PWM_RESOLUTION_BITS);
  analogReadResolution(10);
  analogReadAveraging(16);

  Wire.begin();
  Wire.setClock(400000);

  for(uint8_t i = 0; i < NUM_SECTORS; i++) sectors[i]->begin();
  windmill.begin();
  pinMode(WINDMILL_LED_PIN, OUTPUT);
  digitalWrite(WINDMILL_LED_PIN, !WINDMILL_LED_ON);
  pinMode(START_PAUSE_LED_PIN, OUTPUT);
  digitalWrite(START_PAUSE_LED_PIN, !START_PAUSE_LED_ON);

  startPauseButton.attach(TIME_START_PAUSE_PIN, INPUT_PULLUP);
  startPauseButton.interval(SWITCH_DEBOUNCE_MS);
  resetButton.attach(TIME_RESET_PIN, INPUT_PULLUP);
  resetButton.interval(SWITCH_DEBOUNCE_MS);

  neoGrid.begin();
  neoGrid.setBrightness(NEO_GRID_BRIGHTNESS);
  neoGrid.clear();
  neoGrid.show();
  neoProd.begin();
  neoProd.setBrightness(NEO_PROD_BRIGHTNESS);
  neoProd.clear();
  neoProd.show();
  neoMeters.begin();
  neoMeters.setBrightness(NEO_METER_BRIGHTNESS);
  neoMeters.clear();
  neoMeters.show();

  sunMatrix.begin();
  displays.begin();
  Serial.printf("Displays  clock:%s  sun:%s  wind:%s\n",
                displays.clockOk() ? "ok" : "MISSING",
                displays.sunOk()   ? "ok" : "MISSING",
                displays.windOk()  ? "ok" : "MISSING");

  seedRandom();

  if(RUN_STARTUP_TEST) startupTest();

  modelClock.reset();                      // paused at 00:00, night
  sun.update(modelClock.hours());
  wind.begin(modelClock.hours());
  for(int i = 0; i < 20; i++) readPot(0.05f);
  plantPotFilter.value = plantPot;
  kvPotFilter.value = kvPot;
  windDisplayFilter.value = wind.speed();

  Serial.println("Commands: s = start/pause, r = reset, t<hour> = set time (e.g. t12.5), d = debug on/off");
}


// =============================================================================
//  Loop
// =============================================================================

void handleSerial(){
  if(!Serial.available()) return;
  char c = Serial.read();
  switch(c){
    case 's': modelClock.toggle(); Serial.println(modelClock.running() ? "RUN" : "PAUSE"); break;
    case 'r': modelClock.reset();  Serial.println("RESET"); break;
    case 't': modelClock.setHours(Serial.parseFloat()); break;
    case 'd': debugEnabled = !debugEnabled; break;
    case 'v': Serial.println("Elkøbing v2  build " __DATE__ " " __TIME__); break;
    case 'l': startupTest(); break;
    default: break;
  }
}

void readInputs(){
  for(uint8_t i = 0; i < NUM_SECTORS; i++) sectors[i]->readSwitch();

  startPauseButton.update();
  resetButton.update();
  if(startPauseButton.fell()) modelClock.toggle();
  if(resetButton.fell())      modelClock.reset();

  if(potTimer >= POT_READ_MS){
    float dt = potTimer / 1000.0f;
    potTimer = 0;
    readPot(dt);
  }
}

void updateModel(float dtSec){
  uint32_t now = millis();

  digitalWrite(START_PAUSE_LED_PIN, modelClock.running() ? START_PAUSE_LED_ON : !START_PAUSE_LED_ON);

  float dtHours = modelClock.advance(dtSec);
  float hour    = modelClock.hours();
  sun.update(hour);
  wind.update(dtHours, hour);
  plantPower = plantPot * PLANT_MAX_POWER;
  kvPower    = kvPot    * KV_MAX_POWER;

  float production = wind.power() + sun.power() + plantPower + kvPower;
  grid.update(production, now);

  for(uint8_t i = 0; i < NUM_SECTORS; i++) sectors[i]->update(now, dtSec);
  windmill.update(wind.speed(), dtSec, now);
  digitalWrite(WINDMILL_LED_PIN, windmill.turning() ? WINDMILL_LED_ON : !WINDMILL_LED_ON);
}

void updateStrips(){
  meterVind  .setValue(wind.power() / WIND_MAX_POWER);
  meterSol   .setValue(sun.power()  / SUN_MAX_POWER);
  meterKul   .setValue(plantPower   / PLANT_MAX_POWER);
  meterBehov .setValue(grid.demand());
  meterSamlet.setDemand(grid.demand());
  meterSamlet.setValue(grid.production());
  meterKraftVarme.setValue(kvPot);   // KRAFT/VARME and FJERNVARME show the same pot
  meterFjernvarme.setValue(kvPot);

  for(uint8_t i = 0; i < NUM_METERS; i++) meters[i]->update();
  showMeterStrips();
}

void updateDisplays(float dtSec){
  bool colon = !modelClock.running() || (millis() % 1000) < 500;   // blinks while running
  displays.showClock(modelClock.hours(), colon);
  displays.showSun (sunDisplayFilter .process(sun.irradiance(), dtSec, 0.2f));
  displays.showWind(windDisplayFilter.process(wind.speed()    , dtSec, 1.0f));
}

void printStatus(){
  int minutes = (int)(modelClock.hours() * 60.0f);
  Serial.printf("%02d:%02d %s | sun %4.0f W/m2 P=%.2f | wind %4.1f m/s P=%.2f | plant %.2f kv %.2f"
                " | prod %.2f dem %.2f short %.2f | %s dropped %d\n",
                minutes / 60, minutes % 60, modelClock.running() ? "RUN  " : "PAUSE",
                sun.irradiance(), sun.power(), wind.speed(), wind.power(), plantPower, kvPower,
                grid.production(), grid.demand(), grid.shortage(),
                grid.blackout() ? "BLACKOUT" : "ok", grid.droppedCount());
}

void loop(){
  handleSerial();
  readInputs();

  if(modelTimer >= MODEL_UPDATE_MS){
    float dt = modelTimer / 1000.0f;
    modelTimer = 0;
    updateModel(dt);
  }

  if(stripTimer >= STRIP_UPDATE_MS){
    stripTimer = 0;
    updateStrips();
  }

  if(matrixTimer >= MATRIX_UPDATE_MS){
    matrixTimer = 0;
    sunMatrix.render(sun.light(), sun.warmth());
  }

  if(displayTimer >= DISPLAY_UPDATE_MS){
    float dt = displayTimer / 1000.0f;
    displayTimer = 0;
    updateDisplays(dt);
  }

  if(debugEnabled && debugTimer >= 1000){
    debugTimer = 0;
    printStatus();
  }
}
