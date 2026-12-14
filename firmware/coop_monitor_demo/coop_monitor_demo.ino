#include <Arduino.h>
#include <Wire.h>
#include "dashboard_runtime.h"
#include <Preferences.h>
#include "aht20_reader.h"
#include "bmp280_reader.h"
#include <math.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#if !CONFIG_IDF_TARGET_ESP32
#error "coop_monitor_demo targets the classic ESP32 DevKit (esp32:esp32:esp32). Do not flash this onto the field ESP32-C3 SuperMini."
#endif

struct Reading; // Arduino-generated prototypes can appear before the full sensor/calibration structs.
struct Calibration;

// ============================================================================
// Classic ESP32 DevKit Demo/Showcase Firmware for Coop Monitor
// ============================================================================
// Uses REAL connected sensors (MQ-135 on GPIO34 via 10k/10k divider, AHT20 +
// BMP280 on GPIO25 SDA / GPIO26 SCL) by default, with simulated in-RAM microSD
// backup (since no SD module is attached) and USB Serial on-demand triggers to
// showcase EVERY firmware, cloud, dashboard, and alert feature cleanly.
//
// MQ-135 measures relative gas response, NOT calibrated ammonia ppm.
// OLED is omitted (no longer used per 18 November 2026 project decision).
// ============================================================================

constexpr int MQ_ANALOG_PIN = 34;  // ADC1_CH6 (input-only; works while Wi-Fi is active)
constexpr int I2C_SDA_PIN = 25;    // Matches this board's wired AHT20+BMP280 bus
constexpr int I2C_SCL_PIN = 26;    // Matches this board's wired AHT20+BMP280 bus
constexpr uint8_t AHT20_ADDRESS = 0x38;
constexpr uint8_t BMP280_ADDRESS_1 = 0x76;
constexpr uint8_t BMP280_ADDRESS_2 = 0x77;
constexpr float MQ_DIVIDER_SCALE = 2.0f;
constexpr uint16_t ADC_WARNING_MV = 2400;
constexpr char SENSOR_ID[] = "mq135-demo";
constexpr uint32_t I2C_CLOCK_HZ = 100000;

constexpr uint32_t SAMPLE_INTERVAL_MS = 2000;
constexpr uint32_t PROD_BOOT_WARMUP_MS = 10UL * 60UL * 1000UL;
constexpr uint32_t DEMO_DEFAULT_WARMUP_MS = 15UL * 1000UL;  // Brief 15 s warmup on boot so demo starts fast while still showing WARMUP.
constexpr uint32_t PROD_CAL_STABILIZE_MS = 10UL * 60UL * 1000UL;
constexpr uint32_t PROD_CAL_COLLECT_MS = 5UL * 60UL * 1000UL;
constexpr uint32_t PROD_MIN_CAL_SAMPLES = 60;
constexpr uint32_t DEMO_CAL_STABILIZE_MS = 10UL * 1000UL;   // 10 s settle + 20 s collect = 30 s full live calibration demo!
constexpr uint32_t DEMO_CAL_COLLECT_MS = 20UL * 1000UL;
constexpr uint32_t DEMO_MIN_CAL_SAMPLES = 5;

constexpr float ALERT_RISE_FRACTION = 0.15f;
constexpr float ALERT_SIGMA_MULTIPLIER = 3.0f;
constexpr uint16_t CAL_VERSION = 1;
constexpr char PREF_NAMESPACE[] = "coopcal";
constexpr char DEMO_PREF_NAMESPACE[] = "coopdemo";
constexpr char CAL_ACTIVE_KEY[] = "demo_active";
constexpr char CAL_SLOT_A[] = "demo_cal_a";
constexpr char CAL_SLOT_B[] = "demo_cal_b";
constexpr uint32_t CAL_STORAGE_MAGIC = 0x43414C31UL;

Aht20Reader aht20;
Bmp280Reader bmp280;
Preferences preferences;
bool ahtReady = false;
bool bmpReady = false;
uint8_t bmpAddress = 0;
uint32_t startedMs = 0;
uint64_t startedUptimeMs = 0;
uint32_t lastSampleMs = 0;
uint32_t sampleNumber = 0;
uint8_t warningStreak = 0;
uint32_t lastI2cRetryMs = 0;

// Dynamic demo-friendly timings (fast by default; toggleable to production timings via DEMO CAL TIMING REAL).
uint64_t warmupEndUptimeMs = 0;
bool fastCalTiming = true;
uint32_t calStabilizeMs() { return fastCalTiming ? DEMO_CAL_STABILIZE_MS : PROD_CAL_STABILIZE_MS; }
uint32_t calCollectMs() { return fastCalTiming ? DEMO_CAL_COLLECT_MS : PROD_CAL_COLLECT_MS; }
uint32_t minCalSamples() { return fastCalTiming ? DEMO_MIN_CAL_SAMPLES : PROD_MIN_CAL_SAMPLES; }

struct Calibration {
  bool valid = false;
  float baselineMv = NAN;
  float thresholdMv = NAN;
  float sdMv = NAN;
  uint32_t samples = 0;
  float temperatureC = NAN;
  float humidityPercent = NAN;
};
Calibration calibration;

struct StoredCalibration {
  uint32_t magic;
  uint16_t version;
  uint16_t reserved;
  float baselineMv;
  float thresholdMv;
  float sdMv;
  uint32_t samples;
  float temperatureC;
  float humidityPercent;
};
static_assert(sizeof(StoredCalibration) == 32, "Calibration storage size changed");

enum class CalState { IDLE, STABILIZING, COLLECTING };
CalState calState = CalState::IDLE;
uint32_t calStateStartedMs = 0;

struct RunningStats {
  uint32_t count = 0;
  double mean = 0.0;
  double m2 = 0.0;
  void clear() { count = 0; mean = 0.0; m2 = 0.0; }
  void add(double value) {
    ++count;
    const double delta = value - mean;
    mean += delta / count;
    m2 += delta * (value - mean);
  }
  double sd() const { return count > 1 ? sqrt(m2 / (count - 1)) : 0.0; }
};
RunningStats mqMvStats, tempStats, humidityStats;

struct Reading {
  uint16_t mqRaw;
  uint16_t mqAdcMv;
  float mqModuleV;
  float ahtTemperatureC;
  float humidityPercent;
  float bmpTemperatureC;
  float pressureHpa;
  bool ahtValid;
  bool bmpValid;
};
Reading lastRealReading{};

// ---------- On-demand Demo Overrides (all OFF by default = real sensors!) ----------
struct DemoOverrides {
  bool mqSim = false;             // NVS-persisted: simulate clean-air MQ (~180 mV) when real MQ-135 is unplugged/broken
  bool gasActive = false;
  uint16_t gasTargetMv = 0;       // Target divided ADC mV (natural tiny jitter applied unless exact)
  bool gasJitter = true;

  bool tempRhActive = false;      // Overrides AHT20 temp & RH (for THI bands / thermal demos)
  float targetTempC = 25.0f;
  float targetRhPct = 60.0f;

  bool pressureActive = false;    // Overrides BMP280 pressure
  float targetPressureHpa = 1009.5f;

  bool faultAht = false;
  bool faultBmp = false;
  bool faultAdcHigh = false;
  bool faultOled = false;

  uint32_t simAhtFailed = 0, simAhtRecovered = 0;
  uint32_t simBmpFailed = 0, simBmpRecovered = 0;
};
DemoOverrides demo;

char commandBuffer[320];
size_t commandLength = 0;
bool commandOverflow = false;

// Small deterministic oscillation so overridden chart traces look realistic rather than flat.
float demoWave(float amplitude, float periodSamples) {
  return amplitude * sinf(static_cast<float>(sampleNumber) * 6.2831853f / periodSamples);
}

uint32_t calibrationRevision() {
  if (!calibration.valid) return 0;
  const StoredCalibration profile = {
    CAL_STORAGE_MAGIC, CAL_VERSION, 0,
    calibration.baselineMv, calibration.thresholdMv, calibration.sdMv,
    calibration.samples, calibration.temperatureC, calibration.humidityPercent
  };
  const uint32_t fingerprint = dashboard::crc32(&profile, sizeof(profile));
  return fingerprint ? fingerprint : 1;
}

float warningThreshold() {
  if (!calibration.valid) return NAN;
  const auto config = cloud::config();
  return config.manual ? config.manualThresholdMv : calibration.thresholdMv;
}

void addFlag(char *status, size_t capacity, const char *flag) {
  const size_t length = strlen(status);
  if (length < capacity) snprintf(status + length, capacity - length, "%s%s", length ? "|" : "", flag);
}

void printFloatOrNA(float value, uint8_t decimals) {
  if (isfinite(value)) Serial.print(value, decimals);
  else Serial.print("NA");
}

bool validCalibration(const Calibration &value) {
  return isfinite(value.baselineMv) && isfinite(value.thresholdMv) &&
         isfinite(value.sdMv) && value.baselineMv >= 10.0f &&
         value.baselineMv < ADC_WARNING_MV &&
         value.thresholdMv > value.baselineMv &&
         value.thresholdMv < ADC_WARNING_MV && value.sdMv >= 0.0f &&
         value.samples >= DEMO_MIN_CAL_SAMPLES &&
         (!isfinite(value.humidityPercent) ||
          (value.humidityPercent >= 0.0f && value.humidityPercent <= 100.0f));
}

void loadCalibration() {
  if (!preferences.begin(PREF_NAMESPACE, true)) return;
  const uint8_t active = preferences.getUChar(CAL_ACTIVE_KEY, 0);
  for (uint8_t attempt = 0; attempt < 2; ++attempt) {
    const uint8_t slot = attempt == 0 ? active : 1 - active;
    const char *key = slot == 0 ? CAL_SLOT_A : CAL_SLOT_B;
    if (preferences.getBytesLength(key) != sizeof(StoredCalibration)) continue;
    StoredCalibration stored;
    if (preferences.getBytes(key, &stored, sizeof(stored)) != sizeof(stored) ||
        stored.magic != CAL_STORAGE_MAGIC || stored.version != CAL_VERSION) continue;
    Calibration loaded;
    loaded.baselineMv = stored.baselineMv;
    loaded.thresholdMv = stored.thresholdMv;
    loaded.sdMv = stored.sdMv;
    loaded.samples = stored.samples;
    loaded.temperatureC = stored.temperatureC;
    loaded.humidityPercent = stored.humidityPercent;
    loaded.valid = validCalibration(loaded);
    if (loaded.valid) {
      calibration = loaded;
      preferences.end();
      return;
    }
  }
  preferences.end();
}

bool saveCalibration(const Calibration &value) {
  if (!validCalibration(value) || !preferences.begin(PREF_NAMESPACE, false)) return false;
  const uint8_t active = preferences.getUChar(CAL_ACTIVE_KEY, 0);
  const uint8_t target = active == 0 ? 1 : 0;
  const char *key = target == 0 ? CAL_SLOT_A : CAL_SLOT_B;
  const StoredCalibration stored = {
    CAL_STORAGE_MAGIC, CAL_VERSION, 0, value.baselineMv, value.thresholdMv,
    value.sdMv, value.samples, value.temperatureC, value.humidityPercent
  };
  const bool written = preferences.putBytes(key, &stored, sizeof(stored)) == sizeof(stored);
  const bool selected = written && preferences.putUChar(CAL_ACTIVE_KEY, target) > 0;
  preferences.end();
  if (selected) calibration = value;
  return selected;
}

void clearCalibration() {
  calibration = Calibration{};
  warningStreak = 0;
  if (preferences.begin(PREF_NAMESPACE, false)) {
    preferences.remove(CAL_ACTIVE_KEY);
    preferences.remove(CAL_SLOT_A);
    preferences.remove(CAL_SLOT_B);
    preferences.end();
  }
}

void loadDemoPrefs() {
  if (!preferences.begin(DEMO_PREF_NAMESPACE, true)) return;
  demo.mqSim = preferences.getBool("mq_sim", false);
  preferences.end();
}

bool saveMqSimPref(bool enabled) {
  demo.mqSim = enabled;
  if (!preferences.begin(DEMO_PREF_NAMESPACE, false)) return false;
  const bool ok = preferences.putBool("mq_sim", enabled) > 0;
  preferences.end();
  return ok;
}

bool seedDemoCalibration() {
  Calibration seeded;
  float base = (!demo.mqSim && lastRealReading.mqAdcMv >= 40 && lastRealReading.mqAdcMv < 1800)
      ? static_cast<float>(lastRealReading.mqAdcMv) : 180.0f;
  seeded.baselineMv = base;
  seeded.sdMv = 3.2f;
  seeded.thresholdMv = max(base * (1.0f + ALERT_RISE_FRACTION),
                           base + ALERT_SIGMA_MULTIPLIER * seeded.sdMv);
  seeded.samples = 150;
  seeded.temperatureC = lastRealReading.ahtValid ? lastRealReading.ahtTemperatureC : 25.0f;
  seeded.humidityPercent = lastRealReading.ahtValid ? lastRealReading.humidityPercent : 60.0f;
  seeded.valid = validCalibration(seeded);
  if (!seeded.valid || !saveCalibration(seeded)) return false;
  warningStreak = 0;
  return true;
}

void exportCalibration() {
  if (!calibration.valid) {
    Serial.printf("@CAL,MISSING,%s\n", SENSOR_ID);
    return;
  }
  Serial.printf("@CAL,DATA,%u,%s,%d,", CAL_VERSION, SENSOR_ID, MQ_ANALOG_PIN);
  Serial.print(MQ_DIVIDER_SCALE, 3);
  Serial.print(",RISING,");
  Serial.print(calibration.baselineMv, 3);
  Serial.print(',');
  Serial.print(calibration.thresholdMv, 3);
  Serial.print(',');
  Serial.print(calibration.sdMv, 3);
  Serial.print(',');
  Serial.print(calibration.samples);
  Serial.print(',');
  printFloatOrNA(calibration.temperatureC, 2);
  Serial.print(',');
  printFloatOrNA(calibration.humidityPercent, 2);
  Serial.println();
}

bool i2cDevicePresent(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

bool beginBmp280() {
  if (i2cDevicePresent(BMP280_ADDRESS_1) && bmp280.begin(Wire, BMP280_ADDRESS_1)) {
    bmpAddress = BMP280_ADDRESS_1; return true;
  }
  if (i2cDevicePresent(BMP280_ADDRESS_2) && bmp280.begin(Wire, BMP280_ADDRESS_2)) {
    bmpAddress = BMP280_ADDRESS_2; return true;
  }
  return false;
}

void retryMissingI2cDevices() {
  if (millis() - lastI2cRetryMs < 10000) return;
  lastI2cRetryMs = millis();
  if (!ahtReady) {
    ahtReady = aht20.begin(Wire, AHT20_ADDRESS);
    if (ahtReady) Serial.println("@I2C,AHT,initialized");
  }
  if (!bmpReady) {
    bmpReady = beginBmp280();
    if (bmpReady) Serial.printf("@I2C,BMP,initialized,0x%02X\n", bmpAddress);
  }
}

void scanI2cBus() {
  Serial.printf("@I2C,BUS,SDA=%d,SCL=%d,hz=%lu,sda=%d,scl=%d,aht=%s,aht_error=%s,aht_recovered=%lu,aht_failed=%lu\n",
      I2C_SDA_PIN, I2C_SCL_PIN, static_cast<unsigned long>(Wire.getClock()),
      digitalRead(I2C_SDA_PIN), digitalRead(I2C_SCL_PIN),
      ahtReady ? "ready" : "error", aht20.error(),
      static_cast<unsigned long>(aht20.recoveredReads()), static_cast<unsigned long>(aht20.failedReads()));
  for (uint8_t address = 8; address < 120; ++address) {
    if (i2cDevicePresent(address)) Serial.printf("@I2C,ACK,0x%02X\n", address);
  }
  Serial.println("@I2C,SCAN_DONE");
}

Reading readRealSensors() {
  constexpr uint8_t MQ_READS = 32;
  uint32_t rawTotal = 0;
  uint32_t mvTotal = 0;
  for (uint8_t i = 0; i < MQ_READS; ++i) {
    rawTotal += analogRead(MQ_ANALOG_PIN);
    mvTotal += analogReadMilliVolts(MQ_ANALOG_PIN);
    delay(2);
  }
  Reading value;
  value.mqRaw = rawTotal / MQ_READS;
  value.mqAdcMv = mvTotal / MQ_READS;
  value.mqModuleV = value.mqAdcMv * MQ_DIVIDER_SCALE / 1000.0f;
  value.ahtTemperatureC = NAN;
  value.humidityPercent = NAN;
  value.bmpTemperatureC = NAN;
  value.pressureHpa = NAN;
  value.ahtValid = false;
  value.bmpValid = false;
  if (ahtReady) {
    if (aht20.read(value.ahtTemperatureC, value.humidityPercent)) {
      value.ahtValid = isfinite(value.ahtTemperatureC) && value.ahtTemperatureC >= -50 && value.ahtTemperatureC <= 150 &&
                       isfinite(value.humidityPercent) && value.humidityPercent >= 0.0f && value.humidityPercent <= 100.0f;
    }
    if (!value.ahtValid) ahtReady = false;
  }
  if (bmpReady) {
    value.bmpValid = bmp280.read(value.bmpTemperatureC, value.pressureHpa);
    if (!value.bmpValid) bmpReady = false;
  }
  return value;
}

Reading applyDemoOverrides(const Reading &real) {
  Reading out = real;
  if (demo.faultAdcHigh) {
    out.mqAdcMv = 2480;
    out.mqRaw = static_cast<uint16_t>(min(4095L, lroundf(out.mqAdcMv * 4095.0f / 3300.0f)));
    out.mqModuleV = out.mqAdcMv * MQ_DIVIDER_SCALE / 1000.0f;
  } else if (demo.gasActive) {
    float mv = static_cast<float>(demo.gasTargetMv) + (demo.gasJitter ? demoWave(3.0f, 11.0f) : 0.0f);
    if (mv < 0.0f) mv = 0.0f;
    if (mv > 3250.0f) mv = 3250.0f;
    out.mqAdcMv = static_cast<uint16_t>(lroundf(mv));
    out.mqRaw = static_cast<uint16_t>(min(4095L, lroundf(mv * 4095.0f / 3300.0f)));
    out.mqModuleV = out.mqAdcMv * MQ_DIVIDER_SCALE / 1000.0f;
  } else if (demo.mqSim) {
    float base = calibration.valid ? calibration.baselineMv : 180.0f;
    float mv = constrain(base + demoWave(2.5f, 13.0f), 10.0f, 2300.0f);
    out.mqAdcMv = static_cast<uint16_t>(lroundf(mv));
    out.mqRaw = static_cast<uint16_t>(min(4095L, lroundf(mv * 4095.0f / 3300.0f)));
    out.mqModuleV = out.mqAdcMv * MQ_DIVIDER_SCALE / 1000.0f;
  }

  if (demo.faultAht) {
    out.ahtValid = false;
    out.ahtTemperatureC = NAN;
    out.humidityPercent = NAN;
    ++demo.simAhtFailed;
  } else if (demo.tempRhActive) {
    out.ahtValid = true;
    out.ahtTemperatureC = demo.targetTempC + demoWave(0.12f, 15.0f);
    out.humidityPercent = constrain(demo.targetRhPct + demoWave(0.4f, 19.0f), 0.0f, 100.0f);
  }

  if (demo.faultBmp) {
    out.bmpValid = false;
    out.bmpTemperatureC = NAN;
    out.pressureHpa = NAN;
    ++demo.simBmpFailed;
  } else if (demo.pressureActive) {
    out.bmpValid = true;
    out.pressureHpa = demo.targetPressureHpa + demoWave(0.15f, 23.0f);
    out.bmpTemperatureC = out.ahtValid ? (out.ahtTemperatureC + 0.3f) : 25.5f;
  } else if (demo.tempRhActive && !out.bmpValid) {
    // If BMP280 is not physically attached while showing THI presets, supply clean nominal pressure so warnings aren't suppressed.
    out.bmpValid = true;
    out.bmpTemperatureC = out.ahtTemperatureC + 0.3f;
    out.pressureHpa = 1009.5f + demoWave(0.15f, 23.0f);
  }
  return out;
}

void sensorStatus() {
  uint8_t chip = 0;
  const bool chipRead = bmpAddress && bmp280.probeId(chip);
  Serial.printf("@SENSOR,hz=%lu,aht=%s,aht_error=%s,aht_recovered=%lu,aht_failed=%lu,bmp=%s,bmp_addr=0x%02X,bmp_chip=0x%02X,bmp_chip_read=%s,bmp_error=%s,bmp_recovered=%lu,bmp_failed=%lu,mq_module=%s,mq_calibration=%s\n",
      static_cast<unsigned long>(Wire.getClock()), ahtReady ? "ready" : "error", aht20.error(),
      static_cast<unsigned long>(aht20.recoveredReads()), static_cast<unsigned long>(aht20.failedReads()),
      bmpReady ? "ready" : "error", bmpAddress, chip, chipRead ? "ok" : "failed", bmp280.error(),
      static_cast<unsigned long>(bmp280.recoveredReads()), static_cast<unsigned long>(bmp280.failedReads()),
      SENSOR_ID, calibration.valid ? "valid" : "missing");
}

void setDiagnosticI2cRate(const char *rate) {
  uint32_t hz = 0;
  if (strcmp(rate, "10000") == 0) hz = 10000;
  else if (strcmp(rate, "50000") == 0) hz = 50000;
  else if (strcmp(rate, "100000") == 0) hz = 100000;
  else { Serial.println("@I2C,RATE,invalid_use_10000_50000_100000"); return; }
  Wire.setClock(hz);
  Serial.printf("@I2C,RATE,hz=%lu,temporary_until_reset\n", static_cast<unsigned long>(Wire.getClock()));
  sensorStatus();
}

void checkMqAdc() {
  constexpr uint16_t count = 256;
  RunningStats rawStats, mvStats;
  uint16_t rawMin = UINT16_MAX, rawMax = 0, mvMin = UINT16_MAX, mvMax = 0;
  uint16_t zeroRaw = 0, fullRaw = 0, highMv = 0;
  for (uint16_t i = 0; i < count; ++i) {
    const uint16_t raw = analogRead(MQ_ANALOG_PIN);
    const uint16_t mv = analogReadMilliVolts(MQ_ANALOG_PIN);
    rawStats.add(raw); mvStats.add(mv);
    if (raw < rawMin) rawMin = raw;
    if (raw > rawMax) rawMax = raw;
    if (mv < mvMin) mvMin = mv;
    if (mv > mvMax) mvMax = mv;
    if (!raw) ++zeroRaw;
    if (raw >= 4095) ++fullRaw;
    if (mv >= ADC_WARNING_MV) ++highMv;
    delay(2);
  }
  Serial.printf("@MQ,ADC,n=%u,pin=%d,raw_mean=%.2f,raw_min=%u,raw_max=%u,adc_mv_mean=%.3f,adc_mv_sd=%.3f,adc_mv_min=%u,adc_mv_max=%u,module_v_est=%.4f,zero_raw=%u,full_raw=%u,adc_high=%u\n",
      count, MQ_ANALOG_PIN, rawStats.mean, rawMin, rawMax, mvStats.mean, mvStats.sd(), mvMin, mvMax,
      mvStats.mean * MQ_DIVIDER_SCALE / 1000.0, zeroRaw, fullRaw, highMv);
}

bool startCalibration() {
  if (calState != CalState::IDLE) { Serial.println("@CAL,FAILED,ALREADY_RUNNING"); return false; }
  if (demo.faultAht) { Serial.println("@CAL,FAILED,AHT_FAULT_ACTIVE"); return false; }
  if (!ahtReady && !demo.tempRhActive) ahtReady = aht20.begin(Wire, AHT20_ADDRESS);
  if (!ahtReady && !demo.tempRhActive) {
    Serial.println("@CAL,FAILED,AHT_NOT_DETECTED");
    return false;
  }
  mqMvStats.clear();
  tempStats.clear();
  humidityStats.clear();
  warningStreak = 0;
  calState = CalState::STABILIZING;
  calStateStartedMs = millis();
  Serial.printf("@CAL,STATE,STABILIZING,stabilize_s=%lu,collect_s=%lu,min_samples=%lu\n",
                static_cast<unsigned long>(calStabilizeMs() / 1000UL),
                static_cast<unsigned long>(calCollectMs() / 1000UL),
                static_cast<unsigned long>(minCalSamples()));
  cloud::log("info", fastCalTiming
      ? "Calibration stabilization started (demo fast timing: 10 s settle + 20 s collect)"
      : "Calibration stabilization started in confirmed reference conditions");
  return true;
}

void finishCalibration() {
  calState = CalState::IDLE;
  const uint32_t need = minCalSamples();
  if (mqMvStats.count < need || tempStats.count < need || humidityStats.count < need) {
    Serial.println("@CAL,FAILED,TOO_FEW_VALID_SAMPLES");
    cloud::finishCalibrationCommand(false, "Too few valid calibration samples");
    cloud::log("error", "Calibration failed: too few valid samples");
    return;
  }
  Calibration next;
  next.baselineMv = mqMvStats.mean;
  next.sdMv = mqMvStats.sd();
  next.thresholdMv = max(next.baselineMv * (1.0f + ALERT_RISE_FRACTION),
                         next.baselineMv + ALERT_SIGMA_MULTIPLIER * next.sdMv);
  next.samples = mqMvStats.count;
  next.temperatureC = tempStats.mean;
  next.humidityPercent = humidityStats.mean;
  next.valid = validCalibration(next);
  if (!next.valid) {
    Serial.println("@CAL,FAILED,UNSTABLE_OR_OUT_OF_RANGE");
    cloud::finishCalibrationCommand(false, "Calibration unstable or out of range");
    cloud::log("error", "Calibration failed: unstable or out of range");
    return;
  }
  if (!saveCalibration(next)) {
    Serial.println("@CAL,FAILED,STORAGE_ERROR");
    cloud::finishCalibrationCommand(false, "Calibration NVS write failed");
    cloud::log("error", "Calibration storage failed; prior calibration retained");
    return;
  }
  Serial.println("@CAL,SAVED");
  cloud::finishCalibrationCommand(true, "Calibration collected, validated and saved to NVS");
  cloud::log("info", "Calibration saved");
  exportCalibration();
}

void updateCalibration(const Reading &reading, uint32_t now) {
  if (calState == CalState::STABILIZING) {
    if (now - calStateStartedMs >= calStabilizeMs()) {
      calState = CalState::COLLECTING;
      calStateStartedMs = now;
      Serial.println("@CAL,STATE,COLLECTING");
    }
  } else if (calState == CalState::COLLECTING) {
    if (reading.mqAdcMv < ADC_WARNING_MV && reading.ahtValid) {
      mqMvStats.add(reading.mqAdcMv);
      tempStats.add(reading.ahtTemperatureC);
      humidityStats.add(reading.humidityPercent);
    }
    if (now - calStateStartedMs >= calCollectMs()) finishCalibration();
  }
}

void formatReadableStatus(const char *status, char *output, size_t capacity) {
  const char *flags[] = {"CAL_STABILIZING", "CAL_COLLECTING", "WARMUP",
                         "CAL_MISSING", "AHT_ERROR", "BMP_ERROR", "OLED_ERROR",
                         "MQ_ADC_HIGH", "GAS_WARNING"};
  const char *labels[] = {"Calibration stabilizing", "Calibration collecting",
                          "Warming up", "Calibration missing", "AHT sensor error",
                          "BMP sensor error", "OLED error", "MQ ADC high",
                          "Gas warning"};
  output[0] = '\0';
  for (size_t i = 0; i < sizeof(flags) / sizeof(flags[0]); ++i) {
    if (!strstr(status, flags[i])) continue;
    const size_t length = strlen(output);
    if (length < capacity) snprintf(output + length, capacity - length, "%s%s", length ? " | " : "", labels[i]);
  }
  if (!output[0]) snprintf(output, capacity, "OK");
}

void printReadingBlock(const Reading &reading, const char *status, uint32_t uptime) {
  if (Serial.availableForWrite() < 512) return;
  Serial.printf("--- Sample %lu | Uptime %02lu:%02lu:%02lu ---\n",
                (unsigned long)sampleNumber, (unsigned long)(uptime / 3600UL),
                (unsigned long)((uptime / 60UL) % 60UL), (unsigned long)(uptime % 60UL));
  Serial.printf("MQ-135  : ADC %u mV | Output %.3f V | Raw %u%s\n",
                reading.mqAdcMv, reading.mqModuleV, reading.mqRaw,
                (demo.gasActive || demo.faultAdcHigh) ? " [DEMO OVERRIDE]" : (demo.mqSim ? " [MQ SIM]" : ""));
  Serial.print("Baseline: ");
  if (calibration.valid) {
    const float ratio = reading.mqAdcMv / calibration.baselineMv;
    Serial.printf("%.4fx (%+.1f%%) | Warning threshold %.0f mV\n",
                  ratio, (ratio - 1.0f) * 100.0f, warningThreshold());
  } else {
    Serial.println("NA | Warning threshold NA mV");
  }
  Serial.print("AHT20   : Temperature ");
  printFloatOrNA(reading.ahtValid ? reading.ahtTemperatureC : NAN, 2);
  Serial.print(" C | Humidity ");
  printFloatOrNA(reading.ahtValid ? reading.humidityPercent : NAN, 2);
  Serial.printf(" %%RH%s\n", (demo.tempRhActive || demo.faultAht) ? " [DEMO OVERRIDE]" : "");
  Serial.print("BMP280  : Temperature ");
  printFloatOrNA(reading.bmpValid ? reading.bmpTemperatureC : NAN, 2);
  Serial.print(" C | Pressure ");
  printFloatOrNA(reading.bmpValid ? reading.pressureHpa : NAN, 2);
  Serial.printf(" hPa%s\n", (demo.pressureActive || demo.faultBmp) ? " [DEMO OVERRIDE]" : "");
  char readable[192];
  formatReadableStatus(status, readable, sizeof(readable));
  Serial.printf("Status  : %s\n\n", readable);
}

bool inWarmup(uint32_t *remainingSec = nullptr) {
  const uint64_t up = cloud::uptimeMs();
  if (up < warmupEndUptimeMs) {
    if (remainingSec) *remainingSec = static_cast<uint32_t>((warmupEndUptimeMs - up + 999) / 1000);
    return true;
  }
  if (remainingSec) *remainingSec = 0;
  return false;
}

void logReading(const Reading &reading, const char *status) {
  dashboard::Sample record;
  record.seq = sampleNumber;
  record.uptimeMs = cloud::uptimeMs();
  record.sampledUtcMs = cloud::utcMs();
  const auto config = cloud::config();
  record.configRevision = config.revision;
  record.calibrationRevision = calibrationRevision();
  record.mqRaw = reading.mqRaw;
  record.mqMv = reading.mqAdcMv;
  record.mqRatio = calibration.valid ? reading.mqAdcMv / calibration.baselineMv : NAN;
  record.mqThresholdMv = warningThreshold();
  record.ahtTemperatureC = reading.ahtValid ? reading.ahtTemperatureC : NAN;
  record.humidityPct = reading.ahtValid ? reading.humidityPercent : NAN;
  record.bmpTemperatureC = reading.bmpValid ? reading.bmpTemperatureC : NAN;
  record.pressureHpa = reading.bmpValid ? reading.pressureHpa : NAN;
  snprintf(record.status, sizeof(record.status), "%s", status);

  dashboard::Report report;
  report.applied = config;
  report.calibrated = calibration.valid;
  uint32_t remWarmup = 0;
  inWarmup(&remWarmup);
  report.warmupRemainingSec = remWarmup;
  report.calibrationRevision = record.calibrationRevision;
  report.calibrationSamples = calibration.samples;
  report.baselineMv = calibration.baselineMv;
  report.calibrationThresholdMv = calibration.thresholdMv;
  report.sdMv = calibration.sdMv;
  report.temperatureC = calibration.temperatureC;
  report.humidityPct = calibration.humidityPercent;
  snprintf(report.status, sizeof(report.status), "%s", status);

  cloud::publish(record, report);
  cloud::setSensorHealth(
      !demo.faultAht && (ahtReady || demo.tempRhActive),
      aht20.recoveredReads() + demo.simAhtRecovered,
      aht20.failedReads() + demo.simAhtFailed,
      !demo.faultBmp && (bmpReady || demo.pressureActive || demo.tempRhActive),
      bmp280.recoveredReads() + demo.simBmpRecovered,
      bmp280.failedReads() + demo.simBmpFailed);
}

void takeReading() {
  const uint32_t now = millis();
  lastRealReading = readRealSensors();
  const Reading reading = applyDemoOverrides(lastRealReading);
  if (sampleNumber == UINT32_MAX) { cloud::log("error", "Sequence exhausted; logical boot must change before more samples"); return; }
  ++sampleNumber;
  updateCalibration(reading, now);

  char status[160] = "";
  if (calState == CalState::STABILIZING) addFlag(status, sizeof(status), "CAL_STABILIZING");
  if (calState == CalState::COLLECTING) addFlag(status, sizeof(status), "CAL_COLLECTING");
  if (inWarmup()) addFlag(status, sizeof(status), "WARMUP");
  if (!calibration.valid) addFlag(status, sizeof(status), "CAL_MISSING");
  if (!reading.ahtValid) addFlag(status, sizeof(status), "AHT_ERROR");
  if (!reading.bmpValid) addFlag(status, sizeof(status), "BMP_ERROR");
  if (demo.faultOled) addFlag(status, sizeof(status), "OLED_ERROR");
  const bool adcHigh = reading.mqAdcMv >= ADC_WARNING_MV;
  if (adcHigh) addFlag(status, sizeof(status), "MQ_ADC_HIGH");

  if (calState != CalState::IDLE || inWarmup() || !calibration.valid ||
      adcHigh || !reading.ahtValid || !reading.bmpValid) {
    warningStreak = 0;
  } else {
    if (reading.mqAdcMv >= warningThreshold()) {
      if (warningStreak < 255) ++warningStreak;
    } else {
      warningStreak = 0;
    }
    if (warningStreak >= cloud::config().consecutive) {
      addFlag(status, sizeof(status), "GAS_WARNING");
    }
  }
  if (!status[0]) strcpy(status, "OK");

  const uint32_t uptime = (now - startedMs) / 1000UL;
  logReading(reading, status);
  printReadingBlock(reading, status, uptime);
}

bool parseUnsigned(const char *text, uint32_t &value) {
  if (!text[0] || text[0] == '-') return false;
  errno = 0; char *end = nullptr;
  const unsigned long parsed = strtoul(text, &end, 10);
  if (errno != 0 || *end != '\0') return false;
  value = parsed;
  return true;
}

bool parseNumber(const char *text, float &value, bool optional = false) {
  if (optional && strcmp(text, "NA") == 0) { value = NAN; return true; }
  if (!text[0]) return false;
  errno = 0; char *end = nullptr;
  value = strtof(text, &end);
  return errno == 0 && *end == '\0' && isfinite(value);
}

void importCalibration(char *fieldsText) {
  if (calState != CalState::IDLE) { Serial.println("@CAL,ERROR,CALIBRATION_IN_PROGRESS"); return; }
  char *parts[11]; size_t count = 1; parts[0] = fieldsText;
  for (char *cursor = fieldsText; *cursor; ++cursor) {
    if (*cursor == ',') {
      *cursor = '\0';
      if (count >= 11) { Serial.println("@CAL,ERROR,IMPORT_FORMAT"); return; }
      parts[count++] = cursor + 1;
    }
  }
  if (count != 11) { Serial.println("@CAL,ERROR,IMPORT_FORMAT"); return; }
  uint32_t version, pin, samples; float divider; Calibration incoming;
  const bool parsed = parseUnsigned(parts[0], version) &&
                      strcmp(parts[1], SENSOR_ID) == 0 &&
                      parseUnsigned(parts[2], pin) &&
                      parseNumber(parts[3], divider) &&
                      strcmp(parts[4], "RISING") == 0 &&
                      parseNumber(parts[5], incoming.baselineMv) &&
                      parseNumber(parts[6], incoming.thresholdMv) &&
                      parseNumber(parts[7], incoming.sdMv) &&
                      parseUnsigned(parts[8], samples) &&
                      parseNumber(parts[9], incoming.temperatureC, true) &&
                      parseNumber(parts[10], incoming.humidityPercent, true);
  if (!parsed || version != CAL_VERSION || pin != MQ_ANALOG_PIN || fabsf(divider - MQ_DIVIDER_SCALE) > 0.001f) {
    Serial.println("@CAL,ERROR,IMPORT_MISMATCH"); return;
  }
  incoming.samples = samples; incoming.valid = validCalibration(incoming);
  if (!incoming.valid || !saveCalibration(incoming)) { Serial.println("@CAL,ERROR,IMPORT_INVALID_OR_STORAGE_ERROR"); return; }
  warningStreak = 0;
  Serial.println("@CAL,IMPORTED");
}

void cancelCalibration(const char *reason) {
  calState = CalState::IDLE;
  warningStreak = 0;
  cloud::finishCalibrationCommand(false, reason);
  cloud::log("info", reason);
  Serial.println("@CAL,CANCELLED");
}

// ============================================================================
// Demo Command Handler (USB Serial only; all real sensors active by default)
// ============================================================================
void printDemoHelp() {
  Serial.println(F("========== COOP MONITOR DEMO COMMANDS (USB Serial, Newline) =========="));
  Serial.println(F("One-command scenes:"));
  Serial.println(F("  DEMO SCENE NORMAL       - Clear overrides, finish warmup, ensure calibrated"));
  Serial.println(F("  DEMO SCENE WARNING      - Ensure calibrated & drive MQ above threshold (GAS_WARNING)"));
  Serial.println(F("  DEMO SCENE HEAT         - Set THI to Emergency (31.5 C, 78 %RH, THI ~85.0)"));
  Serial.println(F("  DEMO SCENE FAULT        - Inject AHT error + SD error + weak Wi-Fi (Needs attention)"));
  Serial.println(F("  DEMO SCENE WARMUP       - Trigger 30 s WARMUP warning guard"));
  Serial.println(F("  DEMO SCENE UNCALIBRATED - Clear calibration (CAL_MISSING guard)"));
  Serial.println(F("  DEMO RESET              - Clear ALL demo overrides back to pure real sensors"));
  Serial.println(F("  DEMO STATUS             - Print active overrides, calibration, SD, and cloud state"));
  Serial.println(F("Gas (MQ-135) triggers:"));
  Serial.println(F("  DEMO GAS WARN           - Lock MQ above active threshold (+65 mV) -> GAS_WARNING"));
  Serial.println(F("  DEMO GAS APPROACH       - Lock MQ at 94% of threshold (yellow gauge, no warning)"));
  Serial.println(F("  DEMO GAS CLEAN          - Lock MQ at calibrated baseline (clean air)"));
  Serial.println(F("  DEMO GAS MV <0..3250>   - Pin MQ ADC input to an exact mV (e.g. DEMO GAS MV 320)"));
  Serial.println(F("  DEMO GAS REAL           - Clear gas override (uses real MQ ADC, or MQ SIM if enabled)"));
  Serial.println(F("  DEMO MQ SIM ON | OFF    - Persist simulated clean-air MQ (~180 mV) across reboots when MQ is unplugged"));
  Serial.println(F("Temperature / Humidity / THI / Pressure triggers:"));
  Serial.println(F("  DEMO THI COMFORT        - 21.5 C, 55 %RH (THI ~67.6, Comfort < 70)"));
  Serial.println(F("  DEMO THI ALERT          - 24.8 C, 68 %RH (THI ~73.4, Alert 70-75)"));
  Serial.println(F("  DEMO THI DANGER         - 28.0 C, 72 %RH (THI ~78.6, Danger 75-81)"));
  Serial.println(F("  DEMO THI EMERGENCY      - 31.5 C, 78 %RH (THI ~85.0, Emergency >= 81)"));
  Serial.println(F("  DEMO TEMP <C> <RH>      - Custom AHT20 temperature & humidity (e.g. DEMO TEMP 29.5 74)"));
  Serial.println(F("  DEMO PRESSURE <hPa>     - Custom BMP280 pressure (e.g. DEMO PRESSURE 1004.2)"));
  Serial.println(F("  DEMO ENV REAL           - Return AHT20 & BMP280 to real I2C sensor readings"));
  Serial.println(F("Faults & warning guards:"));
  Serial.println(F("  DEMO FAULT AHT | BMP | ADC_HIGH | OLED  - Inject a sensor/ADC/display fault"));
  Serial.println(F("  DEMO FAULT RECOVER      - Clear all faults & increment recovery counters"));
  Serial.println(F("  DEMO WARMUP <sec>       - Set warmup countdown (0 = finish now, 30 = 30 s warmup)"));
  Serial.println(F("Calibration shortcuts:"));
  Serial.println(F("  DEMO CAL SEED           - Instant valid calibration from current reading"));
  Serial.println(F("  DEMO CAL CLEAR          - Remove calibration (shows CAL_MISSING)"));
  Serial.println(F("  DEMO CAL TIMING FAST    - 10 s stabilize + 20 s collect, min 5 samples (default)"));
  Serial.println(F("  DEMO CAL TIMING REAL    - Production 10 min stabilize + 5 min collect, min 60"));
  Serial.println(F("Virtual SD, offline queue, Device Health & Logs:"));
  Serial.println(F("  DEMO SD OK | ERROR | VERIFY_ERR | ABSENT"));
  Serial.println(F("  DEMO OFFLINE <sec> | ON | OFF  - Pause uploads locally to show Offline + queue drain"));
  Serial.println(F("  DEMO HEALTH WEAK_WIFI | LOW_MEM | BROWNOUT | PANIC | UPLOAD_FAIL | NORMAL"));
  Serial.println(F("  DEMO LOG INFO|WARN|ERROR <msg> - Emit a custom Firmware Log line to the Console"));
  Serial.println(F("Standard USB commands: HELP, SENSOR STATUS, MQ CHECK, I2C SCAN, CAL START/CANCEL/SHOW/EXPORT/IMPORT, SD STATUS/TAIL/FLUSH/EJECT/MOUNT, NET STATUS/RECONNECT, CONFIG SHOW"));
  Serial.println(F("======================================================================"));
}

void formatDemoStatus(char *out, size_t size) {
  uint32_t remWarmup = 0, remOffline = 0;
  inWarmup(&remWarmup);
  const bool offline = cloud::demoIsOffline(&remOffline);
  const auto hc = cloud::demoOverrides();
  const auto sd = sdbackup::status();
  const float shownTemp = demo.tempRhActive ? demo.targetTempC : (lastRealReading.ahtValid ? lastRealReading.ahtTemperatureC : NAN);
  const float shownRh = demo.tempRhActive ? demo.targetRhPct : (lastRealReading.ahtValid ? lastRealReading.humidityPercent : NAN);
  const float shownPress = demo.pressureActive ? demo.targetPressureHpa : (lastRealReading.bmpValid ? lastRealReading.pressureHpa : NAN);
  const uint16_t shownGas = demo.gasActive ? demo.gasTargetMv : (demo.mqSim ? static_cast<uint16_t>(lroundf(calibration.valid ? calibration.baselineMv : 180.0f)) : lastRealReading.mqAdcMv);
  snprintf(out, size,
      "gas=%s(%u mV); mq_sim=%s; env=%s(%.1fC/%.1f%%); pressure=%s(%.1fhPa); faults=[aht=%d,bmp=%d,adc_high=%d,oled=%d]; warmup_rem_s=%lu; cal=%s(base=%.1f,thr=%.1f); cal_timing=%s; sd=%s; offline=%s(%lus); health=[weak_wifi=%d,low_mem=%d,reset=%s]",
      demo.gasActive ? "override" : (demo.mqSim ? "sim" : "real"), shownGas, demo.mqSim ? "on" : "off",
      demo.tempRhActive ? "override" : "real", shownTemp, shownRh,
      demo.pressureActive ? "override" : "real", shownPress,
      demo.faultAht ? 1 : 0, demo.faultBmp ? 1 : 0, demo.faultAdcHigh ? 1 : 0, demo.faultOled ? 1 : 0,
      static_cast<unsigned long>(remWarmup),
      calibration.valid ? "valid" : "missing",
      calibration.valid ? calibration.baselineMv : 0.0f,
      calibration.valid ? warningThreshold() : 0.0f,
      fastCalTiming ? "fast_10s_20s" : "real_10m_5m",
      sdbackup::stateName(sd.state),
      offline ? "on" : "off", static_cast<unsigned long>(remOffline),
      hc.weakWifi ? 1 : 0, hc.lowMemory ? 1 : 0,
      hc.resetReasonOverride ? hc.resetReasonOverride : "real");
}

void printDemoStatus() {
  uint32_t remWarmup = 0, remOffline = 0;
  inWarmup(&remWarmup);
  const bool offline = cloud::demoIsOffline(&remOffline);
  const auto hc = cloud::demoOverrides();
  const auto sd = sdbackup::status();
  const float shownTemp = demo.tempRhActive ? demo.targetTempC : (lastRealReading.ahtValid ? lastRealReading.ahtTemperatureC : NAN);
  const float shownRh = demo.tempRhActive ? demo.targetRhPct : (lastRealReading.ahtValid ? lastRealReading.humidityPercent : NAN);
  const float shownPress = demo.pressureActive ? demo.targetPressureHpa : (lastRealReading.bmpValid ? lastRealReading.pressureHpa : NAN);
  const uint16_t shownGas = demo.gasActive ? demo.gasTargetMv : (demo.mqSim ? static_cast<uint16_t>(lroundf(calibration.valid ? calibration.baselineMv : 180.0f)) : lastRealReading.mqAdcMv);
  Serial.printf("@DEMO,STATUS,gas=%s(%u mV),mq_sim=%s,env=%s(%.1fC/%.1f%%),pressure=%s(%.1fhPa),faults=[aht=%d,bmp=%d,adc_high=%d,oled=%d]\n",
      demo.gasActive ? "override" : (demo.mqSim ? "sim" : "real"), shownGas, demo.mqSim ? "on" : "off",
      demo.tempRhActive ? "override" : "real", shownTemp, shownRh,
      demo.pressureActive ? "override" : "real", shownPress,
      demo.faultAht ? 1 : 0, demo.faultBmp ? 1 : 0, demo.faultAdcHigh ? 1 : 0, demo.faultOled ? 1 : 0);
  Serial.printf("@DEMO,STATE,warmup_rem_s=%lu,cal=%s(base=%.1f,thr=%.1f),cal_timing=%s,sd=%s,offline=%s(%lus),health=[weak_wifi=%d,low_mem=%d,reset=%s]\n",
      static_cast<unsigned long>(remWarmup),
      calibration.valid ? "valid" : "missing",
      calibration.valid ? calibration.baselineMv : 0.0f,
      calibration.valid ? warningThreshold() : 0.0f,
      fastCalTiming ? "fast_10s_20s" : "real_10m_5m",
      sdbackup::stateName(sd.state),
      offline ? "on" : "off", static_cast<unsigned long>(remOffline),
      hc.weakWifi ? 1 : 0, hc.lowMemory ? 1 : 0,
      hc.resetReasonOverride ? hc.resetReasonOverride : "real");
}

void clearAllDemoOverrides() {
  const bool hadAhtFault = demo.faultAht;
  const bool hadBmpFault = demo.faultBmp;
  demo.gasActive = false;
  demo.tempRhActive = false;
  demo.pressureActive = false;
  demo.faultAht = false;
  demo.faultBmp = false;
  demo.faultAdcHigh = false;
  demo.faultOled = false;
  if (hadAhtFault) ++demo.simAhtRecovered;
  if (hadBmpFault) ++demo.simBmpRecovered;
  warningStreak = 0;
  cloud::demoClearOverrides();
  sdbackup::demoRecover();
}

void setGasWarnTarget() {
  float thr = warningThreshold();
  float base = calibration.valid ? calibration.baselineMv : 180.0f;
  if (!isfinite(thr)) thr = base * 1.15f;
  float target = max(thr + 65.0f, base * 1.35f);
  if (target >= ADC_WARNING_MV - 10) target = ADC_WARNING_MV - 15;
  demo.faultAdcHigh = false;
  demo.gasActive = true;
  demo.gasTargetMv = static_cast<uint16_t>(lroundf(target));
  demo.gasJitter = true;
  Serial.printf("@DEMO,GAS,WARN,target_mv=%u,active_threshold_mv=%.1f,calibrated=%s\n",
                demo.gasTargetMv, isfinite(warningThreshold()) ? warningThreshold() : 0.0f,
                calibration.valid ? "yes" : "no");
  if (!calibration.valid) {
    Serial.println("@DEMO,NOTE,Calibration is missing so warning guard is active. Send DEMO CAL SEED (instant) or CAL START, or use DEMO SCENE WARNING.");
  } else if (inWarmup()) {
    Serial.println("@DEMO,NOTE,Warmup is active so warning guard suppresses GAS_WARNING. Send DEMO WARMUP 0 to finish warmup now.");
  }
}

bool handleDemoCommand(const char *cmd, char *reply = nullptr, size_t replySize = 0, bool fromRemote = false) {
  auto say = [&](const char *text) {
    if (reply && replySize) snprintf(reply, replySize, "%s", text);
  };
  if (strcmp(cmd, "DEMO") == 0 || strcmp(cmd, "DEMO HELP") == 0) {
    printDemoHelp();
    say("Demo command list printed to USB Serial");
    return true;
  }
  if (strncmp(cmd, "DEMO ", 5) != 0) return false;
  const char *arg = cmd + 5;

  if (!strcmp(arg, "STATUS")) {
    printDemoStatus();
    if (reply && replySize) formatDemoStatus(reply, replySize);
    return true;
  }
  if (!strcmp(arg, "RESET")) {
    clearAllDemoOverrides();
    cloud::log("info", "Demo reset: returned to live real hardware readings");
    Serial.println("@DEMO,RESET,all_overrides_cleared");
    printDemoStatus();
    say("All demo overrides cleared; returned to normal operation");
    return true;
  }

  // ---- High-level one-command showcase scenes ----
  if (!strcmp(arg, "SCENE NORMAL")) {
    clearAllDemoOverrides();
    warmupEndUptimeMs = cloud::uptimeMs();
    if (!calibration.valid) seedDemoCalibration();
    if (!demo.mqSim && (lastRealReading.mqAdcMv < 10 || lastRealReading.mqAdcMv >= ADC_WARNING_MV)) {
      demo.gasActive = true;
      demo.gasTargetMv = static_cast<uint16_t>(lroundf(calibration.valid ? calibration.baselineMv : 180.0f));
      demo.gasJitter = true;
      Serial.println("@DEMO,NOTE,Real MQ ADC is missing or clipped; holding clean simulated MQ while real AHT20/BMP280 stay live (send DEMO MQ SIM ON to persist across reboots).");
    }
    cloud::log("info", "Demo scene: normal monitoring");
    Serial.println("@DEMO,SCENE,NORMAL");
    printDemoStatus();
    say("Demo scene NORMAL active (warm-up cleared, calibrated, overrides reset)");
    return true;
  }
  if (!strcmp(arg, "SCENE WARNING")) {
    clearAllDemoOverrides();
    warmupEndUptimeMs = cloud::uptimeMs();
    if (!calibration.valid) seedDemoCalibration();
    setGasWarnTarget();
    cloud::log("warn", "Demo scene: sustained gas rise above threshold");
    Serial.println("@DEMO,SCENE,WARNING");
    if (reply && replySize) snprintf(reply, replySize, "Demo scene WARNING active: MQ pinned to %u mV (threshold %.1f mV)", demo.gasTargetMv, warningThreshold());
    return true;
  }
  if (!strcmp(arg, "SCENE HEAT")) {
    clearAllDemoOverrides();
    warmupEndUptimeMs = cloud::uptimeMs();
    if (!calibration.valid) seedDemoCalibration();
    demo.tempRhActive = true;
    demo.targetTempC = 31.5f;
    demo.targetRhPct = 78.0f;
    cloud::log("warn", "Demo scene: high coop heat stress (THI Emergency ~85.0)");
    Serial.println("@DEMO,SCENE,HEAT,temp_c=31.5,rh_pct=78.0,thi_est=85.0");
    say("Demo scene HEAT active: 31.5 C, 78 %RH (THI ~85.0, Emergency)");
    return true;
  }
  if (!strcmp(arg, "SCENE FAULT")) {
    warmupEndUptimeMs = cloud::uptimeMs();
    demo.faultAht = true;
    sdbackup::demoInjectError(false);
    cloud::demoSetWeakWifi(true);
    cloud::log("error", "Demo scene: AHT20 fault, SD error, weak Wi-Fi (warning guard active)");
    Serial.println("@DEMO,SCENE,FAULT");
    say("Demo scene FAULT active: AHT_ERROR, SD error, weak Wi-Fi (-82 dBm)");
    return true;
  }
  if (!strcmp(arg, "SCENE WARMUP")) {
    warmupEndUptimeMs = cloud::uptimeMs() + 30000ULL;
    warningStreak = 0;
    cloud::log("info", "Demo scene: 30 s sensor warm-up guard active");
    Serial.println("@DEMO,SCENE,WARMUP,seconds=30");
    say("Demo scene WARMUP active for 30 seconds (gas warnings paused)");
    return true;
  }
  if (!strcmp(arg, "SCENE UNCALIBRATED")) {
    clearAllDemoOverrides();
    warmupEndUptimeMs = cloud::uptimeMs();
    clearCalibration();
    cloud::log("warn", "Demo scene: calibration cleared (CAL_MISSING guard)");
    Serial.println("@DEMO,SCENE,UNCALIBRATED");
    say("Demo scene UNCALIBRATED active: calibration cleared (CAL_MISSING)");
    return true;
  }

  // ---- Gas triggers ----
  if (!strcmp(arg, "GAS WARN")) {
    setGasWarnTarget();
    if (reply && replySize) snprintf(reply, replySize, "MQ pinned to %u mV (active threshold %.1f mV; calibrated=%s)",
                                     demo.gasTargetMv, isfinite(warningThreshold()) ? warningThreshold() : 0.0f,
                                     calibration.valid ? "yes" : "no");
    return true;
  }
  if (!strcmp(arg, "GAS APPROACH")) {
    float thr = warningThreshold();
    if (!isfinite(thr)) thr = 207.0f;
    demo.faultAdcHigh = false;
    demo.gasActive = true;
    demo.gasTargetMv = static_cast<uint16_t>(lroundf(thr * 0.94f));
    demo.gasJitter = true;
    Serial.printf("@DEMO,GAS,APPROACH,target_mv=%u,threshold_mv=%.1f\n", demo.gasTargetMv, thr);
    if (reply && replySize) snprintf(reply, replySize, "MQ set to %u mV (94%% of %.1f mV threshold)", demo.gasTargetMv, thr);
    return true;
  }
  if (!strcmp(arg, "GAS CLEAN")) {
    demo.faultAdcHigh = false;
    demo.gasActive = true;
    demo.gasTargetMv = static_cast<uint16_t>(lroundf(calibration.valid ? calibration.baselineMv : 180.0f));
    demo.gasJitter = true;
    Serial.printf("@DEMO,GAS,CLEAN,target_mv=%u\n", demo.gasTargetMv);
    if (reply && replySize) snprintf(reply, replySize, "MQ set to clean baseline %u mV", demo.gasTargetMv);
    return true;
  }
  if (!strcmp(arg, "GAS REAL") || !strcmp(arg, "GAS OFF")) {
    demo.gasActive = false; demo.faultAdcHigh = false;
    Serial.printf("@DEMO,GAS,%s\n", demo.mqSim ? "SIM_BASELINE" : "REAL");
    say(demo.mqSim ? "Gas override cleared (using persisted MQ SIM baseline)" : "Gas override cleared (using physical GPIO34 ADC)");
    return true;
  }
  if (!strcmp(arg, "MQ SIM ON")) {
    saveMqSimPref(true);
    demo.gasActive = false; demo.faultAdcHigh = false;
    cloud::log("info", "Demo mode: simulated clean-air MQ baseline enabled (persisted)");
    Serial.println("@DEMO,MQ_SIM,ON,saved_to_nvs");
    say("Simulated clean-air MQ baseline enabled and saved to NVS");
    return true;
  }
  if (!strcmp(arg, "MQ SIM OFF")) {
    saveMqSimPref(false);
    demo.gasActive = false; demo.faultAdcHigh = false;
    cloud::log("info", "Demo mode: real hardware MQ-135 ADC enabled (persisted)");
    Serial.println("@DEMO,MQ_SIM,OFF,saved_to_nvs");
    say("Physical GPIO34 MQ-135 ADC enabled and saved to NVS");
    return true;
  }
  if (!strncmp(arg, "GAS MV ", 7)) {
    uint32_t mv = 0;
    if (!parseUnsigned(arg + 7, mv) || mv > 3250) { Serial.println("@DEMO,ERROR,USE_0_TO_3250_MV"); return false; }
    demo.faultAdcHigh = false;
    demo.gasActive = true;
    demo.gasTargetMv = static_cast<uint16_t>(mv);
    demo.gasJitter = false;
    Serial.printf("@DEMO,GAS,MV,%u\n", demo.gasTargetMv);
    if (reply && replySize) snprintf(reply, replySize, "MQ ADC pinned to %u mV", demo.gasTargetMv);
    return true;
  }

  // ---- THI / Temperature / Humidity / Pressure ----
  if (!strcmp(arg, "THI COMFORT")) {
    demo.faultAht = false; demo.tempRhActive = true; demo.targetTempC = 21.5f; demo.targetRhPct = 55.0f;
    Serial.println("@DEMO,THI,COMFORT,temp_c=21.5,rh_pct=55.0,thi_est=67.6");
    say("THI set to Comfort (21.5 C, 55 %RH, THI ~67.6)");
    return true;
  }
  if (!strcmp(arg, "THI ALERT")) {
    demo.faultAht = false; demo.tempRhActive = true; demo.targetTempC = 24.8f; demo.targetRhPct = 68.0f;
    Serial.println("@DEMO,THI,ALERT,temp_c=24.8,rh_pct=68.0,thi_est=73.4");
    say("THI set to Alert (24.8 C, 68 %RH, THI ~73.4)");
    return true;
  }
  if (!strcmp(arg, "THI DANGER")) {
    demo.faultAht = false; demo.tempRhActive = true; demo.targetTempC = 28.0f; demo.targetRhPct = 72.0f;
    Serial.println("@DEMO,THI,DANGER,temp_c=28.0,rh_pct=72.0,thi_est=78.6");
    say("THI set to Danger (28.0 C, 72 %RH, THI ~78.6)");
    return true;
  }
  if (!strcmp(arg, "THI EMERGENCY")) {
    demo.faultAht = false; demo.tempRhActive = true; demo.targetTempC = 31.5f; demo.targetRhPct = 78.0f;
    Serial.println("@DEMO,THI,EMERGENCY,temp_c=31.5,rh_pct=78.0,thi_est=85.0");
    say("THI set to Emergency (31.5 C, 78 %RH, THI ~85.0)");
    return true;
  }
  if (!strncmp(arg, "TEMP ", 5)) {
    float t = NAN, rh = NAN;
    if (sscanf(arg + 5, "%f %f", &t, &rh) != 2 || !isfinite(t) || !isfinite(rh) ||
        t < -40.0f || t > 85.0f || rh < 0.0f || rh > 100.0f) {
      Serial.println("@DEMO,ERROR,USE_DEMO_TEMP_<C>_<RH>");
      return false;
    }
    demo.faultAht = false; demo.tempRhActive = true; demo.targetTempC = t; demo.targetRhPct = rh;
    const float tf = 1.8f * t + 32.0f;
    const float thiVal = tf - (0.55f - 0.0055f * rh) * (tf - 58.0f);
    Serial.printf("@DEMO,TEMP,temp_c=%.2f,rh_pct=%.2f,thi_est=%.1f\n", t, rh, thiVal);
    if (reply && replySize) snprintf(reply, replySize, "Environment set to %.1f C, %.1f %%RH (THI ~%.1f)", t, rh, thiVal);
    return true;
  }
  if (!strncmp(arg, "PRESSURE ", 9)) {
    float p = NAN;
    if (!parseNumber(arg + 9, p) || p < 300.0f || p > 1200.0f) {
      Serial.println("@DEMO,ERROR,USE_DEMO_PRESSURE_300_TO_1200");
      return false;
    }
    demo.faultBmp = false; demo.pressureActive = true; demo.targetPressureHpa = p;
    Serial.printf("@DEMO,PRESSURE,hpa=%.2f\n", p);
    if (reply && replySize) snprintf(reply, replySize, "BMP280 pressure set to %.1f hPa", p);
    return true;
  }
  if (!strcmp(arg, "ENV REAL") || !strcmp(arg, "ENV OFF")) {
    demo.tempRhActive = false; demo.pressureActive = false;
    Serial.println("@DEMO,ENV,REAL");
    say("Environment overrides cleared; using physical AHT20 and BMP280");
    return true;
  }

  // ---- Fault injection & recovery ----
  if (!strcmp(arg, "FAULT AHT")) { demo.faultAht = true; Serial.println("@DEMO,FAULT,AHT_ON"); say("AHT20 fault injected (AHT_ERROR; gas warnings paused)"); return true; }
  if (!strcmp(arg, "FAULT BMP")) { demo.faultBmp = true; Serial.println("@DEMO,FAULT,BMP_ON"); say("BMP280 fault injected (BMP_ERROR; gas warnings paused)"); return true; }
  if (!strcmp(arg, "FAULT ADC_HIGH")) { demo.faultAdcHigh = true; Serial.println("@DEMO,FAULT,ADC_HIGH_ON"); say("MQ ADC high fault injected (2480 mV; gas warnings paused)"); return true; }
  if (!strcmp(arg, "FAULT OLED")) { demo.faultOled = true; Serial.println("@DEMO,FAULT,OLED_ON"); say("OLED_ERROR status flag injected"); return true; }
  if (!strcmp(arg, "FAULT RECOVER") || !strcmp(arg, "FAULT NONE") || !strcmp(arg, "FAULT OFF")) {
    if (demo.faultAht) ++demo.simAhtRecovered;
    if (demo.faultBmp) ++demo.simBmpRecovered;
    demo.faultAht = false; demo.faultBmp = false; demo.faultAdcHigh = false; demo.faultOled = false;
    cloud::log("info", "Demo trigger: simulated sensor faults cleared (recovered)");
    Serial.println("@DEMO,FAULT,RECOVERED");
    say("Simulated sensor faults cleared and recovery counters incremented");
    return true;
  }

  // ---- Warm-up & Calibration ----
  if (!strncmp(arg, "WARMUP ", 7)) {
    uint32_t sec = 0;
    if (!parseUnsigned(arg + 7, sec) || sec > 3600) { Serial.println("@DEMO,ERROR,USE_0_TO_3600_SEC"); return false; }
    warmupEndUptimeMs = cloud::uptimeMs() + static_cast<uint64_t>(sec) * 1000ULL;
    if (sec > 0) warningStreak = 0;
    Serial.printf("@DEMO,WARMUP,remaining_s=%lu\n", static_cast<unsigned long>(sec));
    if (reply && replySize) snprintf(reply, replySize, sec ? "Warm-up guard active for %lu seconds" : "Warm-up completed immediately", static_cast<unsigned long>(sec));
    return true;
  }
  if (!strcmp(arg, "CAL SEED")) {
    if (seedDemoCalibration()) {
      cloud::log("info", "Demo trigger: clean-air calibration seeded");
      Serial.println("@DEMO,CAL,SEEDED");
      exportCalibration();
      if (reply && replySize) snprintf(reply, replySize, "Calibration seeded: baseline %.1f mV, automatic threshold %.1f mV", calibration.baselineMv, calibration.thresholdMv);
      return true;
    }
    Serial.println("@DEMO,ERROR,CAL_SEED_FAILED");
    say("Calibration seed failed");
    return false;
  }
  if (!strcmp(arg, "CAL CLEAR")) {
    clearCalibration();
    cloud::log("warn", "Demo trigger: calibration cleared (CAL_MISSING)");
    Serial.println("@DEMO,CAL,CLEARED");
    say("Stored calibration cleared (CAL_MISSING)");
    return true;
  }
  if (!strcmp(arg, "CAL TIMING FAST")) {
    fastCalTiming = true;
    Serial.println("@DEMO,CAL,TIMING,FAST,stabilize_s=10,collect_s=20,min_samples=5");
    say("Calibration timing set to FAST (10 s settle + 20 s collect, min 5 samples)");
    return true;
  }
  if (!strcmp(arg, "CAL TIMING REAL")) {
    fastCalTiming = false;
    Serial.println("@DEMO,CAL,TIMING,REAL,stabilize_s=600,collect_s=300,min_samples=60");
    say("Calibration timing set to REAL (10 min settle + 5 min collect, min 60 samples)");
    return true;
  }

  // ---- Virtual SD ----
  if (!strcmp(arg, "SD OK")) { sdbackup::demoRecover(); Serial.println("@DEMO,SD,OK"); say("Simulated SD card recovered (state=ok)"); return true; }
  if (!strcmp(arg, "SD ERROR")) { sdbackup::demoInjectError(false); Serial.println("@DEMO,SD,ERROR"); say("Simulated SD write error injected (state=error)"); return true; }
  if (!strcmp(arg, "SD VERIFY_ERR")) { sdbackup::demoInjectError(true); Serial.println("@DEMO,SD,VERIFY_ERR"); say("Simulated SD verify error injected (state=error)"); return true; }
  if (!strcmp(arg, "SD ABSENT")) { sdbackup::demoInjectAbsent(); Serial.println("@DEMO,SD,ABSENT"); say("Simulated SD absent injected (state=absent)"); return true; }

  // ---- Offline / Queue Drain ----
  if (!strcmp(arg, "OFFLINE ON")) {
    cloud::demoSetOffline(true, 0, fromRemote ? 3000 : 0);
    Serial.println("@DEMO,OFFLINE,ON");
    say(fromRemote ? "Going offline in 3 s (indefinite until USB DEMO OFFLINE OFF)" : "Offline simulation ON");
    return true;
  }
  if (!strcmp(arg, "OFFLINE OFF")) {
    cloud::demoSetOffline(false, 0);
    Serial.println("@DEMO,OFFLINE,OFF");
    say("Offline simulation ended; draining queued readings");
    return true;
  }
  if (!strncmp(arg, "OFFLINE ", 8)) {
    uint32_t sec = 0;
    if (!parseUnsigned(arg + 8, sec) || sec < 5 || sec > 1800) { Serial.println("@DEMO,ERROR,USE_5_TO_1800_SEC_OR_ON_OFF"); return false; }
    cloud::demoSetOffline(true, sec, fromRemote ? 3000 : 0);
    Serial.printf("@DEMO,OFFLINE,ON,auto_restore_s=%lu\n", static_cast<unsigned long>(sec));
    if (reply && replySize) snprintf(reply, replySize, fromRemote
        ? "Going offline in 3 s for %lu s; queued readings will drain automatically on reconnect"
        : "Offline simulation active for %lu s", static_cast<unsigned long>(sec));
    return true;
  }

  // ---- Device Health & Custom Console Logs ----
  if (!strcmp(arg, "HEALTH WEAK_WIFI")) { cloud::demoSetWeakWifi(true); Serial.println("@DEMO,HEALTH,WEAK_WIFI,-82dBm"); say("Device health override: weak Wi-Fi (-82 dBm)"); return true; }
  if (!strcmp(arg, "HEALTH LOW_MEM")) { cloud::demoSetLowMemory(true); Serial.println("@DEMO,HEALTH,LOW_MEM"); say("Device health override: low free memory & fragmented heap"); return true; }
  if (!strcmp(arg, "HEALTH BROWNOUT")) { cloud::demoSetResetReasonOverride("brownout"); Serial.println("@DEMO,HEALTH,RESET_BROWNOUT"); say("Device health override: resetReason=brownout"); return true; }
  if (!strcmp(arg, "HEALTH PANIC")) { cloud::demoSetResetReasonOverride("panic"); Serial.println("@DEMO,HEALTH,RESET_PANIC"); say("Device health override: resetReason=panic"); return true; }
  if (!strcmp(arg, "HEALTH UPLOAD_FAIL")) { cloud::demoAddUploadFailure(); Serial.println("@DEMO,HEALTH,UPLOAD_FAIL_INCREMENTED"); say("Upload failure counter incremented"); return true; }
  if (!strcmp(arg, "HEALTH NORMAL")) { cloud::demoClearOverrides(); Serial.println("@DEMO,HEALTH,NORMAL"); say("Device health overrides cleared"); return true; }

  if (!strncmp(arg, "LOG INFO ", 9)) { cloud::log("info", arg + 9); Serial.println("@DEMO,LOG,INFO_QUEUED"); say("INFO log line queued"); return true; }
  if (!strncmp(arg, "LOG WARN ", 9)) { cloud::log("warn", arg + 9); Serial.println("@DEMO,LOG,WARN_QUEUED"); say("WARN log line queued"); return true; }
  if (!strncmp(arg, "LOG ERROR ", 10)) { cloud::log("error", arg + 10); Serial.println("@DEMO,LOG,ERROR_QUEUED"); say("ERROR log line queued"); return true; }

  Serial.println("@DEMO,ERROR,UNKNOWN_DEMO_COMMAND_TYPE_DEMO_HELP");
  say("Unknown or invalid demo command");
  return false;
}

void processRemoteCommands() {
  dashboard::Command command;
  if (!cloud::nextCommand(command)) return;
  char result[384]{};
  using dashboard::CommandType;
  using dashboard::Phase;
  switch (command.type) {
    case CommandType::CAL_SHOW:
    case CommandType::CAL_EXPORT:
      exportCalibration();
      if (calibration.valid) {
        snprintf(result, sizeof(result),
                 "sensor=%s; revision=%lu; baseline_mv=%.3f; automatic_threshold_mv=%.3f; active_threshold_mv=%.3f; sd_mv=%.3f; samples=%lu; temperature_c=%.2f; humidity_pct=%.2f",
                 SENSOR_ID, static_cast<unsigned long>(calibrationRevision()), calibration.baselineMv,
                 calibration.thresholdMv, warningThreshold(), calibration.sdMv,
                 static_cast<unsigned long>(calibration.samples), calibration.temperatureC, calibration.humidityPercent);
      } else snprintf(result, sizeof(result), "Calibration missing for %s", SENSOR_ID);
      cloud::commandResult(command.id, Phase::COMPLETED, result);
      break;
    case CommandType::CAL_START:
      if (startCalibration()) {
        snprintf(result, sizeof(result),
                 fastCalTiming ? "Demo calibration: stabilizing for 10 seconds, then collecting for 20 seconds"
                               : "Calibration stabilizing for 10 minutes, then collecting for 5 minutes");
        cloud::commandResult(command.id, Phase::RUNNING, result);
      } else {
        cloud::commandResult(command.id, Phase::FAILED, "Calibration could not start: already running or AHT sensor unavailable");
      }
      break;
    case CommandType::CAL_CANCEL:
      cancelCalibration("Calibration cancelled through the owner dashboard");
      cloud::commandResult(command.id, Phase::COMPLETED, "Calibration cancelled; previous saved profile retained");
      break;
    case CommandType::NET_STATUS:
      cloud::statusText(result, sizeof(result));
      cloud::commandResult(command.id, Phase::COMPLETED, result);
      break;
    case CommandType::NET_RECONNECT:
      cloud::setReconnect(command.id);
      break;
    case CommandType::CONFIG_SHOW: {
      const auto c = cloud::config();
      snprintf(result, sizeof(result),
               "applied_revision=%lu; threshold_mode=%s; manual_mv=%u; consecutive=%u; sampling_interval_s=%u",
               static_cast<unsigned long>(c.revision), c.manual ? "manual" : "automatic",
               c.manualThresholdMv, c.consecutive, c.intervalSec);
      cloud::commandResult(command.id, Phase::COMPLETED, result);
      break;
    }
    case CommandType::RESTART:
      cloud::requestRestart(command.id);
      break;
    case CommandType::HELP:
      cloud::commandResult(command.id, Phase::COMPLETED,
                           "Supported: CAL_SHOW CAL_EXPORT CAL_START CAL_CANCEL NET_STATUS NET_RECONNECT CONFIG_SHOW RESTART SD_STATUS SD_TAIL SD_FLUSH SD_EJECT SD_MOUNT DEMO_TRIGGER HELP. Wi-Fi credentials, cloud token and calibration import are USB-only.");
      break;
    case CommandType::DEMO_TRIGGER:
      if (handleDemoCommand(command.arg, result, sizeof(result), true)) {
        cloud::commandResult(command.id, Phase::COMPLETED, result[0] ? result : "Demo trigger applied");
      } else {
        cloud::commandResult(command.id, Phase::FAILED, result[0] ? result : "Invalid demo trigger command");
      }
      break;
    case CommandType::SD_STATUS:
      sdbackup::statusText(result, sizeof(result), "; ");
      cloud::commandResult(command.id, Phase::COMPLETED, result);
      break;
    case CommandType::SD_TAIL: {
      static char lines[300];
      char path[24];
      if (!sdbackup::tailLines(lines, sizeof(lines), path, sizeof(path))) {
        cloud::commandResult(command.id, Phase::COMPLETED, "Nothing written to the card yet this boot (wait for a scheduled write or send SD_FLUSH), or no card is mounted");
      } else {
        snprintf(result, sizeof(result), "%s, newest complete lines on the card:\n%s", path, lines[0] ? lines : "(no complete line yet)\n");
        cloud::commandResult(command.id, Phase::COMPLETED, result);
      }
      break;
    }
    case CommandType::SD_FLUSH:
      if (sdbackup::flushSectors()) {
        const auto s = sdbackup::status();
        snprintf(result, sizeof(result),
                 "Whole 512-byte sectors written and verified (simulated SD); file_bytes=%lu; still_in_ram=%lu (partial sector, written later)",
                 static_cast<unsigned long>(s.fileBytes), static_cast<unsigned long>(s.bufferedBytes));
        cloud::commandResult(command.id, Phase::COMPLETED, result);
      } else {
        cloud::commandResult(command.id, Phase::FAILED, "Card not mounted or the write failed; readings stay in RAM");
      }
      break;
    case CommandType::SD_EJECT:
      if (sdbackup::eject("dashboard")) {
        cloud::commandResult(command.id, Phase::COMPLETED, "Final write done and simulated card unmounted: safe to remove. SD backup is paused until SD_MOUNT.");
      } else {
        cloud::commandResult(command.id, Phase::COMPLETED, "Card unmounted without a final write (it was not mounted or the write failed). SD backup is paused until SD_MOUNT.");
      }
      break;
    case CommandType::SD_MOUNT: {
      const auto m = sdbackup::remount();
      if (m == sdbackup::MountResult::Failed) {
        cloud::commandResult(command.id, Phase::FAILED, "Mount failed: check the card and wiring");
      } else {
        const auto s = sdbackup::status();
        snprintf(result, sizeof(result), "%s (simulated SD); writing %s",
                 m == sdbackup::MountResult::AlreadyMounted ? "Already mounted" : "Mounted", s.path);
        cloud::commandResult(command.id, Phase::COMPLETED, result);
      }
      break;
    }
    default:
      cloud::commandResult(command.id, Phase::FAILED, "Unsupported command");
  }
}

void handleCommand(char *command) {
  if (strcmp(command, "DEMO") == 0 || strncmp(command, "DEMO ", 5) == 0) handleDemoCommand(command);
  else if (strcmp(command, "MQ CHECK") == 0) checkMqAdc();
  else if (strcmp(command, "SENSOR STATUS") == 0) sensorStatus();
  else if (strncmp(command, "I2C RATE ", 9) == 0) setDiagnosticI2cRate(command + 9);
  else if (strcmp(command, "I2C SCAN") == 0) scanI2cBus();
  else if (strcmp(command, "CAL START") == 0) startCalibration();
  else if (strcmp(command, "CAL CANCEL") == 0) cancelCalibration("Calibration cancelled through USB");
  else if (strcmp(command, "CAL SHOW") == 0 || strcmp(command, "CAL EXPORT") == 0) exportCalibration();
  else if (strncmp(command, "CAL IMPORT,", 11) == 0) importCalibration(command + 11);
  else if (sdbackup::command(command)) {}
  else if (cloud::command(command)) {}
  else if (strcmp(command, "HELP") == 0) {
    printDemoHelp();
  } else if (command[0]) Serial.println("@CAL,ERROR,UNKNOWN_COMMAND");
}

void readSerialCommands() {
  while (Serial.available()) {
    const char ch = Serial.read();
    if (ch == '\r') continue;
    if (ch == '\n') {
      if (commandOverflow) Serial.println("@CAL,ERROR,COMMAND_TOO_LONG");
      else {
        commandBuffer[commandLength] = '\0';
        handleCommand(commandBuffer);
      }
      memset(commandBuffer, 0, sizeof(commandBuffer));
      commandLength = 0;
      commandOverflow = false;
    } else if (!commandOverflow && commandLength < sizeof(commandBuffer) - 1) {
      commandBuffer[commandLength++] = ch;
    } else commandOverflow = true;
  }
}

SET_LOOP_TASK_STACK_SIZE(10 * 1024);

void setup() {
  Serial.setTxBufferSize(2048);
  Serial.begin(115200);
  delay(800);
  Serial.println("====================================================================");
  Serial.println("Coop Monitor DEMO Firmware (Classic ESP32 DevKit + Real Sensors)");
  Serial.printf("Wire firmware %s | Cloud protocol %lu | Device default: %s\n",
                dashboard::FIRMWARE_VERSION, static_cast<unsigned long>(dashboard::PROTOCOL_VERSION),
                dashboard::DEFAULT_DEVICE_ID);
  Serial.println("MQ-135 output is relative gas response, NOT calibrated ammonia ppm.");
  Serial.printf("Pins: MQ AO(divider)->GPIO%d | I2C SDA->GPIO%d SCL->GPIO%d | SD=simulated\n",
                MQ_ANALOG_PIN, I2C_SDA_PIN, I2C_SCL_PIN);
  Serial.println("Demo defaults: real sensors, 15 s boot warmup, fast 10s+20s calibration.");
  Serial.println("Type DEMO HELP (Newline enabled) for all showcase triggers.");
  Serial.println("====================================================================");

  analogReadResolution(12);
  analogSetPinAttenuation(MQ_ANALOG_PIN, ADC_11db);
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);
  Wire.setClock(I2C_CLOCK_HZ);
  Wire.setTimeOut(50);

  ahtReady = aht20.begin(Wire, AHT20_ADDRESS);
  Serial.printf("AHT20 at 0x%02X: %s\n", AHT20_ADDRESS, ahtReady ? "connected" : "not detected");
  bmpReady = beginBmp280();
  if (bmpReady) Serial.printf("BMP280: connected at 0x%02X\n", bmpAddress);
  else Serial.println("BMP280: not detected (0x76/0x77)");

  sdbackup::begin();
  cloud::begin();
  sdbackup::setEventSink(cloud::log);
  loadDemoPrefs();
  loadCalibration();
  exportCalibration();
  startedMs = millis();
  startedUptimeMs = cloud::uptimeMs();
  warmupEndUptimeMs = startedUptimeMs + DEMO_DEFAULT_WARMUP_MS;
  takeReading();
  lastSampleMs = millis();
}

void loop() {
  readSerialCommands();
  sdbackup::service();
  retryMissingI2cDevices();
  cloud::announce();
  const uint32_t now = millis();
  if (cloud::applyPendingConfig()) {
    warningStreak = 0;
    if (cloud::config().manual && calibration.valid && cloud::config().manualThresholdMv < calibration.baselineMv) {
      Serial.println("@CONFIG,WARNING,MANUAL_THRESHOLD_BELOW_BASELINE");
      cloud::log("warn", "Manual threshold is below the calibrated baseline");
    }
  }
  processRemoteCommands();
  if (cloud::memoryRestartRequested()) {
    Serial.println("@NET,RESTARTING_AFTER_TLS_MEMORY_EXHAUSTION");
    sdbackup::flushAll();
    cloud::markMemoryRestart();
    Serial.flush();
    ESP.restart();
  }
  if (cloud::restartReady()) {
    Serial.println("@NET,RESTARTING_AFTER_SERVER_RECEIPT");
    sdbackup::flushAll();
    Serial.flush();
    ESP.restart();
  }
  const uint32_t interval = calState == CalState::IDLE ? cloud::config().intervalSec * 1000UL : SAMPLE_INTERVAL_MS;
  if (now - lastSampleMs >= interval) {
    lastSampleMs = now;
    takeReading();
  }
  delay(5);
}
