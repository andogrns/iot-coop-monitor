#pragma once
// IEEE Paper Draft v7 Operational Policy Engine for Coop Monitor Demo
// ----------------------------------------------------------------------------
// Implements the closed six-week (207,918-row) study findings:
//   1. Two-tier provisional MQ-135 relative gas thresholds (NEVER ammonia ppm):
//      - Replaces static 1.15*mu (93.5% field exceedance, 90% mild-odor FA).
//      - Tier 1 Watch : passive indicator (k=3 upper; ~1.25x cal / ~1.02x med)
//      - Tier 2 Alert : actionable GAS_WARNING (k=5 top / ~P90; ~1.29x cal / ~1.04x med)
//                       with sustained persistence and brief-dip bridging
//                       (30 min / 15 min bridge in REAL mode; consecutive-sample
//                       persistence with 1-sample dip bridge in demo FAST mode).
//   2. Independent laying-hen THI (NRC 1971 / Kim et al. 2024):
//      Comfort < 70 | Alert 70-75 | Danger 75-81 | Emergency >= 81.
//   3. Water vapor pressure e (hPa, Magnus-Tetens) and analytical MQ_vp
//      (strictly analytical -- never subtracted from live alarm cutoffs)
//      paired with THI in the 2-D dual-hazard coop state [MQ_vp, THI]:
//      NORMAL | HEAT_ONLY | GAS_HIGH | DUAL_HAZARD.
//   4. Non-suppressing rapid RH-rise moisture advisory (>= +8 %RH within 15 min).
//   5. Rolling settled-regime P90 / Stage-1 drift detection (+25% baseline step)
//      and on-demand Stage-1 re-anchoring.
//   6. BMP280 elevation band QA (<900 hPa coop vs >=900 hPa bench) and
//      AHT20/BMP280 thermal cross-check (|dT| > 3.0 C warning).
// ----------------------------------------------------------------------------
#include <Arduino.h>
#include <math.h>
#include <stdint.h>
#include <stddef.h>

namespace v7 {

constexpr float TIER1_WATCH_CAL_MULT = 1.25f;   // Matches Oct k=3 upper (1.25x) / Nov Ph A (1.28x)
constexpr float TIER2_ALERT_CAL_MULT = 1.29f;   // Midpoint of Oct k=5 (1.27x) and Nov Ph A (1.31x)
constexpr float TIER1_WATCH_SIGMA    = 3.0f;
constexpr float TIER2_ALERT_SIGMA    = 4.0f;
constexpr float MANUAL_WATCH_RATIO   = 0.975f;  // Matches v7 Watch/Alert ratios (0.978-0.983)

constexpr float BETA_VP_DEFAULT      = 2.40f;   // Mean of Oct (+2.31) and Nov (+2.50) mV/hPa
constexpr float VP_REF_DEFAULT_HPA   = 21.0f;   // Fallback when calibration ref T/RH unavailable

constexpr uint32_t REAL_PERSIST_MS   = 30UL * 60UL * 1000UL;  // v7 Tier 2 sustained >= 30 min
constexpr uint32_t REAL_BRIDGE_MS    = 15UL * 60UL * 1000UL;  // v7 dip bridging <= 15 min
constexpr uint32_t RAPID_RH_WINDOW_MS = 15UL * 60UL * 1000UL; // v7 rapid RH test: 15 min
constexpr float RAPID_RH_RISE_PCT    = 8.0f;                  // v7 rapid RH test: >= +8 %RH
constexpr float HIGHLAND_COOP_HPA    = 900.0f;                // v7 BMP280 elevation split
constexpr float THERMAL_MISMATCH_C   = 3.0f;                  // Normal offset ~0.65-0.80 C
constexpr float DRIFT_MEDIAN_RATIO   = 1.25f;                 // Sustained +25% step trigger
constexpr float DRIFT_Q25_RATIO      = 1.20f;                 // Whole distribution shifted up

enum class PolicyMode : uint8_t {
  CalibratedAuto,
  Reanchored,
  PresetOct,   // mq135-01 Oct settled  (med 745.0, Watch 753.7, Alert 767.5, P90 768.0)
  PresetNovA,  // mq135-02 Nov Phase A  (med 171.0, Watch 174.5, Alert 178.5, P90 180.0)
  PresetNovB   // mq135-02 Nov Phase B  (med 244.0, Watch 265.4, Alert 270.1, P90 256.2)
};

enum class ThiBand : uint8_t { Unknown, Comfort, Alert, Danger, Emergency };
enum class DualHazardState : uint8_t { Unknown, Normal, HeatOnly, GasHigh, DualHazard };
enum class ElevationBand : uint8_t { Unknown, HighlandCoop, LowlandBench };

inline const char *modeName(PolicyMode m) {
  switch (m) {
    case PolicyMode::CalibratedAuto: return "v7_auto";
    case PolicyMode::Reanchored:     return "v7_reanchored";
    case PolicyMode::PresetOct:      return "v7_oct_settled";
    case PolicyMode::PresetNovA:     return "v7_nov_phaseA";
    case PolicyMode::PresetNovB:     return "v7_nov_phaseB";
    default:                         return "unknown";
  }
}

inline const char *thiBandName(ThiBand b) {
  switch (b) {
    case ThiBand::Comfort:   return "Comfort";
    case ThiBand::Alert:     return "Alert";
    case ThiBand::Danger:    return "Danger";
    case ThiBand::Emergency: return "Emergency";
    default:                 return "Unknown";
  }
}

inline const char *dualHazardName(DualHazardState s) {
  switch (s) {
    case DualHazardState::Normal:     return "NORMAL";
    case DualHazardState::HeatOnly:   return "HEAT_ONLY";
    case DualHazardState::GasHigh:    return "GAS_HIGH";
    case DualHazardState::DualHazard: return "DUAL_HAZARD";
    default:                          return "UNKNOWN";
  }
}

inline const char *elevationName(ElevationBand e) {
  switch (e) {
    case ElevationBand::HighlandCoop: return "highland_coop(<900hPa)";
    case ElevationBand::LowlandBench: return "lowland_bench(>=900hPa)";
    default:                          return "unknown";
  }
}

// NRC (1971) THI formula on AHT20 temperature (C) and RH (%). Matches public/thi.js exactly.
inline float computeThi(float tempC, float rhPct) {
  if (!isfinite(tempC) || !isfinite(rhPct)) return NAN;
  const float tf = 1.8f * tempC + 32.0f;
  return tf - (0.55f - 0.0055f * rhPct) * (tf - 58.0f);
}

// Laying-hen THI bands (Kim et al., 2024): <70, 70-75, 75-81, >=81.
inline ThiBand classifyThi(float thiVal) {
  if (!isfinite(thiVal)) return ThiBand::Unknown;
  if (thiVal < 70.0f) return ThiBand::Comfort;
  if (thiVal < 75.0f) return ThiBand::Alert;
  if (thiVal < 81.0f) return ThiBand::Danger;
  return ThiBand::Emergency;
}

// Magnus-Tetens water vapor pressure e (hPa), v7 Eq. (2).
inline float vaporPressureHpa(float tempC, float rhPct) {
  if (!isfinite(tempC) || !isfinite(rhPct)) return NAN;
  return (rhPct / 100.0f) * 6.112f * expf((17.67f * tempC) / (tempC + 243.5f));
}

// Moisture-adjusted analytical gas signal MQ_vp, v7 Eq. (4).
// Strictly analytical -- never subtracted from live Tier 1 / Tier 2 alarm cutoffs.
inline float computeMqVp(float mqMv, float vpHpa, float vpRefHpa, float betaVp) {
  if (!isfinite(mqMv)) return NAN;
  if (!isfinite(vpHpa) || !isfinite(vpRefHpa) || !isfinite(betaVp)) return mqMv;
  return mqMv - betaVp * (vpHpa - vpRefHpa);
}

inline float tier1WatchFromCal(float baselineMv, float sdMv, uint16_t adcLimitMv) {
  if (!isfinite(baselineMv) || baselineMv < 10.0f) return NAN;
  const float sd = isfinite(sdMv) && sdMv >= 0.0f ? sdMv : 0.0f;
  float w = max(baselineMv * TIER1_WATCH_CAL_MULT, baselineMv + TIER1_WATCH_SIGMA * sd);
  const float cap = static_cast<float>(adcLimitMv) - 20.0f;
  if (w > cap) w = cap;
  return w;
}

inline float tier2AlertFromCal(float baselineMv, float sdMv, uint16_t adcLimitMv) {
  if (!isfinite(baselineMv) || baselineMv < 10.0f) return NAN;
  const float sd = isfinite(sdMv) && sdMv >= 0.0f ? sdMv : 0.0f;
  const float w = tier1WatchFromCal(baselineMv, sd, adcLimitMv);
  float a = max(baselineMv * TIER2_ALERT_CAL_MULT, max(baselineMv + TIER2_ALERT_SIGMA * sd, w + 4.0f));
  const float cap = static_cast<float>(adcLimitMv) - 5.0f;
  if (a > cap) a = cap;
  return a;
}

struct Thresholds {
  float refBaselineMv = NAN;
  float watchMv = NAN;
  float alertMv = NAN;
  float p90BenchmarkMv = NAN;
  float betaVp = BETA_VP_DEFAULT;
  float vpRefHpa = VP_REF_DEFAULT_HPA;
  bool valid = false;
  bool manualOverride = false;
};

struct Evaluation {
  Thresholds thr;
  bool guarded = false;
  bool tier1Watch = false;
  bool tier2Alert = false;
  bool aboveAlertNow = false;
  uint32_t persistElapsedSec = 0;
  uint32_t persistRequiredSec = 0;
  uint8_t aboveSamples = 0;
  uint8_t dipSamples = 0;

  float thi = NAN;
  ThiBand thiBand = ThiBand::Unknown;
  float vpHpa = NAN;
  float mqVpMv = NAN;
  DualHazardState dualHazard = DualHazardState::Unknown;

  ElevationBand elevation = ElevationBand::Unknown;
  float thermalDeltaC = NAN;
  bool thermalMismatch = false;

  bool rapidRhRise = false;
  float rhJumpPct = 0.0f;

  bool driftDetected = false;
  float rollingMedianMv = NAN;
  float rollingP90Mv = NAN;
  float rollingQ25Mv = NAN;
  uint16_t rollingCount = 0;
};

class PolicyEngine {
 public:
  static constexpr size_t MQ_RING_SIZE = 60;
  static constexpr size_t RH_RING_SIZE = 64;
  static constexpr uint16_t MIN_ROLLING_SAMPLES = 12;

  PolicyMode mode() const { return mode_; }
  bool persistReal() const { return persistReal_; }
  void setPersistReal(bool real) {
    if (persistReal_ != real) {
      persistReal_ = real;
      resetPersistence();
    }
  }

  void setMode(PolicyMode m) {
    mode_ = m;
    driftDetected_ = false;
    resetPersistence();
  }

  void resetPersistence() {
    aboveSamples_ = 0;
    dipSamples_ = 0;
    alertActive_ = false;
    episodeActive_ = false;
    episodeStartMs_ = 0;
    lastAboveMs_ = 0;
  }

  void clearRolling() {
    mqHead_ = 0;
    mqCount_ = 0;
    driftDetected_ = false;
  }

  void clearRhHistory() {
    rhHead_ = 0;
    rhCount_ = 0;
    lastRhSampleMs_ = 0;
    lastRhValue_ = NAN;
  }

  void seedRhPoint(uint64_t uptimeMs, float rhPct) {
    if (!isfinite(rhPct)) return;
    rhRing_[rhHead_] = {uptimeMs, rhPct};
    rhHead_ = (rhHead_ + 1) % RH_RING_SIZE;
    if (rhCount_ < RH_RING_SIZE) ++rhCount_;
    lastRhSampleMs_ = uptimeMs;
    lastRhValue_ = rhPct;
  }

  void pushRollingMq(float mv) {
    if (!isfinite(mv) || mv < 10.0f) return;
    mqRing_[mqHead_] = mv;
    mqHead_ = (mqHead_ + 1) % MQ_RING_SIZE;
    if (mqCount_ < MQ_RING_SIZE) ++mqCount_;
  }

  bool rollingStats(float &medianOut, float &p90Out, float &q25Out) const {
    if (mqCount_ < MIN_ROLLING_SAMPLES) return false;
    float sorted[MQ_RING_SIZE];
    for (size_t i = 0; i < mqCount_; ++i) sorted[i] = mqRing_[i];
    // Insertion sort on <= 60 floats (fast, zero heap)
    for (size_t i = 1; i < mqCount_; ++i) {
      const float key = sorted[i];
      size_t j = i;
      while (j > 0 && sorted[j - 1] > key) {
        sorted[j] = sorted[j - 1];
        --j;
      }
      sorted[j] = key;
    }
    medianOut = percentileSorted(sorted, mqCount_, 50.0f);
    p90Out = percentileSorted(sorted, mqCount_, 90.0f);
    q25Out = percentileSorted(sorted, mqCount_, 25.0f);
    return true;
  }

  bool reanchorFromRolling(uint16_t adcLimitMv, float fallbackMv = NAN) {
    float med = NAN, p90 = NAN, q25 = NAN;
    if (!rollingStats(med, p90, q25)) {
      if (!isfinite(fallbackMv) || fallbackMv < 10.0f) return false;
      med = fallbackMv;
      p90 = fallbackMv * 1.045f;
    }
    reanchorMedianMv_ = med;
    reanchorWatchMv_ = min(static_cast<float>(adcLimitMv) - 20.0f, max(med * 1.02f, med + 1.5f));
    reanchorAlertMv_ = min(static_cast<float>(adcLimitMv) - 5.0f,
                           max(p90, max(med * 1.04f, reanchorWatchMv_ + 2.0f)));
    reanchorP90Mv_ = p90;
    mode_ = PolicyMode::Reanchored;
    driftDetected_ = false;
    resetPersistence();
    return true;
  }

  Thresholds activeThresholds(bool calValid, float calBaselineMv, float calSdMv,
                              float calTempC, float calRhPct,
                              bool manualMode, uint16_t manualThresholdMv,
                              uint16_t adcLimitMv) const {
    Thresholds t;
    const float calVp = vaporPressureHpa(calTempC, calRhPct);
    t.vpRefHpa = isfinite(calVp) ? calVp : VP_REF_DEFAULT_HPA;
    t.betaVp = BETA_VP_DEFAULT;

    float rollMed = NAN, rollP90 = NAN, rollQ25 = NAN;
    const bool hasRoll = rollingStats(rollMed, rollP90, rollQ25);
    if (hasRoll) t.p90BenchmarkMv = rollP90;

    switch (mode_) {
      case PolicyMode::PresetOct:
        t.refBaselineMv = 745.0f;
        t.watchMv = 753.7f;
        t.alertMv = 767.5f;
        t.p90BenchmarkMv = 768.0f;
        t.betaVp = 2.314f;
        t.vpRefHpa = 19.88f;
        t.valid = true;
        break;
      case PolicyMode::PresetNovA:
        t.refBaselineMv = 171.0f;
        t.watchMv = 174.5f;
        t.alertMv = 178.5f;
        t.p90BenchmarkMv = 180.0f;
        t.betaVp = 2.111f;
        t.vpRefHpa = 23.10f;
        t.valid = true;
        break;
      case PolicyMode::PresetNovB:
        t.refBaselineMv = 244.0f;
        t.watchMv = 265.4f;
        t.alertMv = 270.1f;
        t.p90BenchmarkMv = 256.2f;
        t.betaVp = 3.523f;
        t.vpRefHpa = 22.88f;
        t.valid = true;
        break;
      case PolicyMode::Reanchored:
        if (isfinite(reanchorWatchMv_) && isfinite(reanchorAlertMv_)) {
          t.refBaselineMv = reanchorMedianMv_;
          t.watchMv = reanchorWatchMv_;
          t.alertMv = reanchorAlertMv_;
          t.p90BenchmarkMv = reanchorP90Mv_;
          t.valid = true;
        }
        break;
      case PolicyMode::CalibratedAuto:
      default:
        if (calValid && isfinite(calBaselineMv)) {
          t.refBaselineMv = calBaselineMv;
          t.watchMv = tier1WatchFromCal(calBaselineMv, calSdMv, adcLimitMv);
          t.alertMv = tier2AlertFromCal(calBaselineMv, calSdMv, adcLimitMv);
          t.valid = isfinite(t.watchMv) && isfinite(t.alertMv);
        }
        break;
    }

    // Preserve desired-vs-applied Dashboard Settings: Manual mode always overrides Alert cutoff.
    if (manualMode && manualThresholdMv >= 10 && manualThresholdMv < adcLimitMv) {
      t.alertMv = static_cast<float>(manualThresholdMv);
      t.watchMv = max(10.0f, roundf(t.alertMv * MANUAL_WATCH_RATIO));
      if (t.watchMv >= t.alertMv) t.watchMv = max(10.0f, t.alertMv - 1.0f);
      if (!isfinite(t.refBaselineMv) && calValid) t.refBaselineMv = calBaselineMv;
      t.manualOverride = true;
      t.valid = true;
    }
    return t;
  }

  Evaluation evaluate(uint64_t nowUptimeMs, float mqMv,
                      bool ahtValid, float ahtTempC, float rhPct,
                      bool bmpValid, float bmpTempC, float pressureHpa,
                      bool calValid, float calBaselineMv, float calSdMv,
                      float calTempC, float calRhPct,
                      bool manualMode, uint16_t manualThresholdMv,
                      uint8_t consecutiveSetting, uint8_t intervalSec,
                      uint16_t adcLimitMv, bool guarded, bool recordRollingMq) {
    Evaluation ev;
    ev.guarded = guarded;
    ev.thr = activeThresholds(calValid, calBaselineMv, calSdMv, calTempC, calRhPct,
                              manualMode, manualThresholdMv, adcLimitMv);

    // 1. Laying-hen THI & water vapor pressure (independent of gas warnings)
    if (ahtValid) {
      ev.thi = computeThi(ahtTempC, rhPct);
      ev.thiBand = classifyThi(ev.thi);
      ev.vpHpa = vaporPressureHpa(ahtTempC, rhPct);
      ev.mqVpMv = computeMqVp(mqMv, ev.vpHpa, ev.thr.vpRefHpa, ev.thr.betaVp);
      updateRhWindow(nowUptimeMs, rhPct, ev.rapidRhRise, ev.rhJumpPct);
    }

    // 2. BMP280 elevation band & AHT/BMP thermal cross-check QA
    if (bmpValid && isfinite(pressureHpa)) {
      ev.elevation = pressureHpa < HIGHLAND_COOP_HPA
          ? ElevationBand::HighlandCoop
          : ElevationBand::LowlandBench;
    }
    if (ahtValid && bmpValid && isfinite(ahtTempC) && isfinite(bmpTempC)) {
      ev.thermalDeltaC = bmpTempC - ahtTempC;
      ev.thermalMismatch = fabsf(ev.thermalDeltaC) > THERMAL_MISMATCH_C;
    }

    // 3. Rolling settled baseline, P90 benchmark & Stage-1 drift detection
    if (recordRollingMq && !guarded && mqMv < adcLimitMv) {
      pushRollingMq(mqMv);
    }
    ev.rollingCount = static_cast<uint16_t>(mqCount_);
    float rollMed = NAN, rollP90 = NAN, rollQ25 = NAN;
    if (rollingStats(rollMed, rollP90, rollQ25)) {
      ev.rollingMedianMv = rollMed;
      ev.rollingP90Mv = rollP90;
      ev.rollingQ25Mv = rollQ25;
      if (mode_ == PolicyMode::CalibratedAuto && isfinite(ev.thr.refBaselineMv) && ev.thr.refBaselineMv >= 10.0f) {
        driftDetected_ = (rollMed >= ev.thr.refBaselineMv * DRIFT_MEDIAN_RATIO) &&
                         (rollQ25 >= ev.thr.refBaselineMv * DRIFT_Q25_RATIO);
      } else if (mode_ == PolicyMode::Reanchored && isfinite(reanchorMedianMv_) && reanchorMedianMv_ >= 10.0f) {
        driftDetected_ = (rollMed >= reanchorMedianMv_ * DRIFT_MEDIAN_RATIO) &&
                         (rollQ25 >= reanchorMedianMv_ * DRIFT_Q25_RATIO);
      }
    }
    ev.driftDetected = driftDetected_;

    // 4. Two-tier gas evaluation (strictly gated by warning guards!)
    if (guarded || !ev.thr.valid) {
      resetPersistence();
      ev.tier1Watch = false;
      ev.tier2Alert = false;
      ev.aboveAlertNow = false;
    } else {
      ev.tier1Watch = mqMv >= ev.thr.watchMv;
      ev.aboveAlertNow = mqMv >= ev.thr.alertMv;

      if (persistReal_) {
        // Real IEEE v7 persistence: >= 30 min sustained, bridging dips <= 15 min
        ev.persistRequiredSec = REAL_PERSIST_MS / 1000UL;
        if (ev.aboveAlertNow) {
          if (!episodeActive_) {
            episodeActive_ = true;
            episodeStartMs_ = nowUptimeMs;
          }
          lastAboveMs_ = nowUptimeMs;
          const uint64_t spanMs = nowUptimeMs - episodeStartMs_;
          ev.persistElapsedSec = static_cast<uint32_t>(spanMs / 1000ULL);
          if (spanMs >= REAL_PERSIST_MS) alertActive_ = true;
        } else if (episodeActive_) {
          const uint64_t dipMs = nowUptimeMs - lastAboveMs_;
          if (dipMs > REAL_BRIDGE_MS) {
            resetPersistence();
          } else {
            ev.persistElapsedSec = static_cast<uint32_t>((lastAboveMs_ - episodeStartMs_) / 1000ULL);
          }
        }
        ev.tier2Alert = alertActive_;
      } else {
        // Demo FAST persistence: consecutive samples with 1-sample dip bridge
        const uint8_t need = consecutiveSetting >= 1 ? consecutiveSetting : 1;
        const uint8_t maxBridgeDips = need >= 2 ? 1 : 0;
        ev.persistRequiredSec = static_cast<uint32_t>(need) * intervalSec;
        if (ev.aboveAlertNow) {
          if (aboveSamples_ < 255) ++aboveSamples_;
          dipSamples_ = 0;
          if (aboveSamples_ >= need) alertActive_ = true;
        } else if (aboveSamples_ > 0 || alertActive_) {
          if (dipSamples_ < 255) ++dipSamples_;
          if (dipSamples_ > maxBridgeDips) {
            resetPersistence();
          }
        }
        ev.aboveSamples = aboveSamples_;
        ev.dipSamples = dipSamples_;
        ev.persistElapsedSec = static_cast<uint32_t>(aboveSamples_) * intervalSec;
        ev.tier2Alert = alertActive_;
      }
    }

    // 5. 2-D Dual-Hazard Coop State [MQ_vp, THI] (v7 Section V-F)
    if (ahtValid && ev.thr.valid && isfinite(ev.thi) && isfinite(ev.mqVpMv)) {
      const bool heatHazard = ev.thi >= 75.0f;
      const bool gasHazard = ev.mqVpMv >= ev.thr.watchMv;
      if (heatHazard && gasHazard) ev.dualHazard = DualHazardState::DualHazard;
      else if (heatHazard) ev.dualHazard = DualHazardState::HeatOnly;
      else if (gasHazard) ev.dualHazard = DualHazardState::GasHigh;
      else ev.dualHazard = DualHazardState::Normal;
    }

    lastEval_ = ev;
    return ev;
  }

  const Evaluation &last() const { return lastEval_; }

 private:
  struct RhPoint { uint64_t uptimeMs = 0; float rhPct = NAN; };

  static float percentileSorted(const float *sorted, size_t n, float p) {
    if (!n) return NAN;
    const float pos = (p / 100.0f) * static_cast<float>(n - 1);
    const size_t lo = static_cast<size_t>(floorf(pos));
    const size_t hi = static_cast<size_t>(ceilf(pos));
    if (lo == hi) return sorted[lo];
    return sorted[lo] + (pos - static_cast<float>(lo)) * (sorted[hi] - sorted[lo]);
  }

  void updateRhWindow(uint64_t nowMs, float rhPct, bool &rapidRise, float &jumpPct) {
    rapidRise = false;
    jumpPct = 0.0f;
    // Record every 15 s (covering ~16 min in 64 slots) OR immediately when RH shifts >= 2 %RH.
    const bool largeStep = !isfinite(lastRhValue_) || fabsf(rhPct - lastRhValue_) >= 2.0f;
    if (rhCount_ == 0 || largeStep || nowMs - lastRhSampleMs_ >= 15000ULL) {
      rhRing_[rhHead_] = {nowMs, rhPct};
      rhHead_ = (rhHead_ + 1) % RH_RING_SIZE;
      if (rhCount_ < RH_RING_SIZE) ++rhCount_;
      lastRhSampleMs_ = nowMs;
      lastRhValue_ = rhPct;
    }
    float minRh = rhPct;
    for (size_t i = 0; i < rhCount_; ++i) {
      const auto &pt = rhRing_[i];
      if (isfinite(pt.rhPct) && nowMs >= pt.uptimeMs && (nowMs - pt.uptimeMs) <= RAPID_RH_WINDOW_MS) {
        if (pt.rhPct < minRh) minRh = pt.rhPct;
      }
    }
    jumpPct = rhPct - minRh;
    rapidRise = jumpPct >= RAPID_RH_RISE_PCT;
  }

  PolicyMode mode_ = PolicyMode::CalibratedAuto;
  bool persistReal_ = false;
  bool driftDetected_ = false;

  float reanchorMedianMv_ = NAN;
  float reanchorWatchMv_ = NAN;
  float reanchorAlertMv_ = NAN;
  float reanchorP90Mv_ = NAN;

  float mqRing_[MQ_RING_SIZE]{};
  size_t mqHead_ = 0;
  size_t mqCount_ = 0;

  RhPoint rhRing_[RH_RING_SIZE]{};
  size_t rhHead_ = 0;
  size_t rhCount_ = 0;
  uint64_t lastRhSampleMs_ = 0;
  float lastRhValue_ = NAN;

  uint8_t aboveSamples_ = 0;
  uint8_t dipSamples_ = 0;
  bool alertActive_ = false;
  bool episodeActive_ = false;
  uint64_t episodeStartMs_ = 0;
  uint64_t lastAboveMs_ = 0;

  Evaluation lastEval_{};
};

} // namespace v7
