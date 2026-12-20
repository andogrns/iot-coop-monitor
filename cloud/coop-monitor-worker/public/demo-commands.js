// Shared allowlist, validation, and UI metadata for remote DEMO_TRIGGER commands.
// Imported by BOTH the Cloudflare Worker (src/protocol.js) and the dashboard Console (public/console.js).
// Zero free-form shell: only the exact demo triggers implemented by firmware/coop_monitor_demo are accepted.

const EXACT_COMMANDS = new Set([
  // Scenes
  'DEMO SCENE NORMAL',
  'DEMO SCENE WARNING',
  'DEMO SCENE HEAT',
  'DEMO SCENE FAULT',
  'DEMO SCENE WARMUP',
  'DEMO SCENE UNCALIBRATED',
  'DEMO RESET',
  'DEMO STATUS',
  // IEEE Paper Draft v7 MQ+THI policy
  'DEMO V7 STATUS',
  'DEMO V7 AUTO',
  'DEMO V7 OCT',
  'DEMO V7 NOVA',
  'DEMO V7 NOVB',
  'DEMO V7 WATCH',
  'DEMO V7 DUAL',
  'DEMO V7 RAIN',
  'DEMO V7 DRIFT',
  'DEMO V7 REANCHOR',
  'DEMO V7 PERSIST FAST',
  'DEMO V7 PERSIST REAL',
  // Gas (MQ-135)
  'DEMO GAS WARN',
  'DEMO GAS APPROACH',
  'DEMO GAS CLEAN',
  'DEMO GAS REAL',
  'DEMO MQ SIM ON',
  'DEMO MQ SIM OFF',
  // THI / Environment
  'DEMO THI COMFORT',
  'DEMO THI ALERT',
  'DEMO THI DANGER',
  'DEMO THI EMERGENCY',
  'DEMO ENV REAL',
  // Faults & Calibration
  'DEMO FAULT AHT',
  'DEMO FAULT BMP',
  'DEMO FAULT ADC_HIGH',
  'DEMO FAULT OLED',
  'DEMO FAULT RECOVER',
  'DEMO CAL SEED',
  'DEMO CAL CLEAR',
  'DEMO CAL TIMING FAST',
  'DEMO CAL TIMING REAL',
  // Virtual SD, Offline & Device Health
  'DEMO SD OK',
  'DEMO SD ERROR',
  'DEMO SD VERIFY_ERR',
  'DEMO SD ABSENT',
  'DEMO OFFLINE ON',
  'DEMO OFFLINE OFF',
  'DEMO HEALTH WEAK_WIFI',
  'DEMO HEALTH LOW_MEM',
  'DEMO HEALTH BROWNOUT',
  'DEMO HEALTH PANIC',
  'DEMO HEALTH UPLOAD_FAIL',
  'DEMO HEALTH NORMAL',
]);

export function supportsDemoCommands(version) {
  return /^cloudflare-\d+\.\d+\.\d+-demo$/.test(String(version ?? ''));
}

// Returns normalized command string if valid, or null if rejected.
export function validateDemoCommand(raw) {
  if (typeof raw !== 'string') return null;
  const cmd = raw.trim();
  if (!cmd || cmd.length > 140 || /[\x00-\x1f\x7f]/.test(cmd)) return null;
  if (EXACT_COMMANDS.has(cmd)) return cmd;

  let m;
  if ((m = /^DEMO GAS MV (\d+)$/.exec(cmd))) {
    const mv = Number(m[1]);
    return Number.isSafeInteger(mv) && mv >= 0 && mv <= 3250 ? `DEMO GAS MV ${mv}` : null;
  }
  if ((m = /^DEMO TEMP (-?\d+(?:\.\d{1,2})?) (\d+(?:\.\d{1,2})?)$/.exec(cmd))) {
    const t = Number(m[1]), rh = Number(m[2]);
    return Number.isFinite(t) && t >= -40 && t <= 85 && Number.isFinite(rh) && rh >= 0 && rh <= 100
      ? `DEMO TEMP ${m[1]} ${m[2]}` : null;
  }
  if ((m = /^DEMO PRESSURE (\d+(?:\.\d{1,2})?)$/.exec(cmd))) {
    const p = Number(m[1]);
    return Number.isFinite(p) && p >= 300 && p <= 1200 ? `DEMO PRESSURE ${m[1]}` : null;
  }
  if ((m = /^DEMO WARMUP (\d+)$/.exec(cmd))) {
    const sec = Number(m[1]);
    return Number.isSafeInteger(sec) && sec >= 0 && sec <= 3600 ? `DEMO WARMUP ${sec}` : null;
  }
  if ((m = /^DEMO OFFLINE (\d+)$/.exec(cmd))) {
    const sec = Number(m[1]);
    return Number.isSafeInteger(sec) && sec >= 5 && sec <= 1800 ? `DEMO OFFLINE ${sec}` : null;
  }
  if ((m = /^DEMO LOG (INFO|WARN|ERROR) (.+)$/.exec(cmd))) {
    const text = m[2].trim();
    return text.length >= 1 && text.length <= 120 ? `DEMO LOG ${m[1]} ${text}` : null;
  }
  return null;
}

// Structured groups for the Console tab's Demo showcase controls card.
export const DEMO_GROUPS = Object.freeze([
  {
    id: 'scenes',
    title: 'Quick scenes',
    hint: 'One-click showcase presets',
    buttons: [
      { label: 'Normal', command: 'DEMO SCENE NORMAL', tone: 'primary', tip: 'Clear overrides, finish warm-up, ensure calibrated' },
      { label: 'Gas warning', command: 'DEMO SCENE WARNING', tone: 'danger', tip: 'Ensure calibrated and drive MQ above threshold' },
      { label: 'Heat emergency', command: 'DEMO SCENE HEAT', tone: 'warn', tip: '31.5 °C, 78 %RH (THI ~85.0, Emergency)' },
      { label: 'Sensor & SD fault', command: 'DEMO SCENE FAULT', tone: 'warn', tip: 'AHT20 error + SD error + weak Wi-Fi' },
      { label: '30 s warm-up', command: 'DEMO SCENE WARMUP', tip: 'Start 30 s warm-up warning guard' },
      { label: 'Uncalibrated', command: 'DEMO SCENE UNCALIBRATED', tip: 'Clear calibration (CAL_MISSING guard)' },
      { label: 'Reset all', command: 'DEMO RESET', tip: 'Clear all temporary overrides back to normal' },
      { label: 'Demo status', command: 'DEMO STATUS', tip: 'Report active demo overrides and states' },
    ],
  },
  {
    id: 'v7',
    title: 'IEEE v7 MQ + THI policy',
    hint: 'Two-tier relative gas thresholds, closed-dataset regimes, rain suppression & drift recovery',
    buttons: [
      { label: 'v7 Status', command: 'DEMO V7 STATUS', tip: 'Print v7 two-tier thresholds, THI, vapor pressure, MQ_vp, 2-D state and drift status' },
      { label: 'Auto (1.25× / 1.29×)', command: 'DEMO V7 AUTO', tone: 'primary', tip: 'Use live calibrated v7 Watch (1.25×) and Alert (1.29×) cutoffs' },
      { label: 'Oct (754 / 768 mV)', command: 'DEMO V7 OCT', tip: 'Load mq135-01 Oct settled regime (Watch 753.7, Alert 767.5, P90 768.0 mV)' },
      { label: 'Nov A (175 / 179 mV)', command: 'DEMO V7 NOVA', tip: 'Load mq135-02 Nov Phase A regime (Watch 174.5, Alert 178.5, P90 180.0 mV)' },
      { label: 'Nov B latest (265 / 270 mV)', command: 'DEMO V7 NOVB', tip: 'Load mq135-02 Nov Phase B latest regime (Watch 265.4, Alert 270.1, P90 256.2 mV)' },
      { label: 'Tier 1 Watch', command: 'DEMO V7 WATCH', tone: 'warn', tip: 'Pin MQ between Tier 1 Watch and Tier 2 Alert (GAS_WATCH without GAS_WARNING)' },
      { label: '2-D Dual hazard', command: 'DEMO V7 DUAL', tone: 'danger', tip: 'Trigger Tier 2 Gas Alert + laying-hen THI Emergency (>= 81) together' },
      { label: '23 Oct rain test', command: 'DEMO V7 RAIN', tone: 'warn', tip: '+26 %RH rapid rise + brief 2-sample MQ spike (moisture advisory fires, Tier 2 suppressed)' },
      { label: 'Simulate +41% drift', command: 'DEMO V7 DRIFT', tone: 'warn', tip: 'Inject a +41% Stage-1 baseline shift into the rolling window' },
      { label: 'Re-anchor baseline', command: 'DEMO V7 REANCHOR', tone: 'primary', tip: 'Re-anchor Watch/Alert from the rolling settled window (1.02× med / P90)' },
      { label: 'Persist: Fast demo', command: 'DEMO V7 PERSIST FAST', tip: 'Use Settings consecutive-sample persistence with 1-sample dip bridge (default)' },
      { label: 'Persist: Real 30m / 15m', command: 'DEMO V7 PERSIST REAL', tip: 'Use exact IEEE v7 persistence: 30 min sustained, bridging dips <= 15 min' },
    ],
  },
  {
    id: 'gas',
    title: 'Gas (MQ-135)',
    hint: 'Relative mV response and baseline simulation',
    buttons: [
      { label: 'Warn (+65 mV)', command: 'DEMO GAS WARN', tone: 'danger', tip: 'Lock MQ 65 mV above active Tier 2 Alert threshold' },
      { label: 'Watch / Approach', command: 'DEMO GAS APPROACH', tone: 'warn', tip: 'Place MQ in Tier 1 Watch band (amber gauge, GAS_WATCH, below Tier 2 Alert)' },
      { label: 'Clean baseline', command: 'DEMO GAS CLEAN', tip: 'Hold MQ at calibrated baseline' },
      { label: 'Real / default', command: 'DEMO GAS REAL', tip: 'Clear gas override' },
      { label: 'MQ sim ON', command: 'DEMO MQ SIM ON', tip: 'Persist ~180 mV clean baseline across reboots (while MQ is unplugged)' },
      { label: 'MQ sim OFF', command: 'DEMO MQ SIM OFF', tip: 'Use physical GPIO34 MQ-135 ADC across reboots' },
    ],
  },
  {
    id: 'thi',
    title: 'Temperature, Humidity, THI & Pressure',
    hint: 'Laying-hen heat-stress bands and environment overrides',
    buttons: [
      { label: 'Comfort (< 70)', command: 'DEMO THI COMFORT', tip: '21.5 °C, 55 %RH (THI ~67.6)' },
      { label: 'Alert (70–75)', command: 'DEMO THI ALERT', tip: '24.8 °C, 68 %RH (THI ~73.4)' },
      { label: 'Danger (75–81)', command: 'DEMO THI DANGER', tone: 'warn', tip: '28.0 °C, 72 %RH (THI ~78.6)' },
      { label: 'Emergency (≥ 81)', command: 'DEMO THI EMERGENCY', tone: 'danger', tip: '31.5 °C, 78 %RH (THI ~85.0)' },
      { label: 'Real sensors', command: 'DEMO ENV REAL', tip: 'Return AHT20 & BMP280 to physical I2C readings' },
    ],
  },
  {
    id: 'faults',
    title: 'Faults, Warning Guards & Calibration',
    hint: 'Test warning suppression and calibration timing',
    buttons: [
      { label: 'AHT20 error', command: 'DEMO FAULT AHT', tone: 'warn', tip: 'Inject AHT_ERROR (suppresses gas warnings)' },
      { label: 'BMP280 error', command: 'DEMO FAULT BMP', tone: 'warn', tip: 'Inject BMP_ERROR (suppresses gas warnings)' },
      { label: 'ADC high (2480 mV)', command: 'DEMO FAULT ADC_HIGH', tone: 'warn', tip: 'Inject MQ_ADC_HIGH (suppresses gas warnings)' },
      { label: 'OLED error', command: 'DEMO FAULT OLED', tip: 'Show OLED_ERROR status badge' },
      { label: 'Recover faults', command: 'DEMO FAULT RECOVER', tone: 'primary', tip: 'Clear faults and increment recovery counters' },
      { label: 'Seed calibration', command: 'DEMO CAL SEED', tip: 'Save instant valid calibration to NVS' },
      { label: 'Clear calibration', command: 'DEMO CAL CLEAR', tip: 'Delete saved calibration (CAL_MISSING)' },
      { label: 'Fast cal (30 s)', command: 'DEMO CAL TIMING FAST', tip: '10 s settle + 20 s collect (default)' },
      { label: 'Real cal (15 m)', command: 'DEMO CAL TIMING REAL', tip: 'Production 10 min settle + 5 min collect' },
    ],
  },
  {
    id: 'health',
    title: 'Virtual SD, Offline Queue & Device Health',
    hint: 'Trigger health alerts and offline backlog drain',
    buttons: [
      { label: 'SD OK', command: 'DEMO SD OK', tip: 'Recover virtual SD card' },
      { label: 'SD write error', command: 'DEMO SD ERROR', tone: 'warn', tip: 'Flag SD backup write failure in Device Health' },
      { label: 'SD verify error', command: 'DEMO SD VERIFY_ERR', tone: 'warn', tip: 'Flag SD read-back verification mismatch' },
      { label: 'SD absent', command: 'DEMO SD ABSENT', tip: 'Report missing SD card' },
      { label: 'Offline 35 s', command: 'DEMO OFFLINE 35', tone: 'warn', tip: 'Pause uploads 35 s, then auto-reconnect and drain queue' },
      { label: 'Offline OFF', command: 'DEMO OFFLINE OFF', tip: 'End offline simulation immediately' },
      { label: 'Weak Wi-Fi', command: 'DEMO HEALTH WEAK_WIFI', tone: 'warn', tip: 'Report -82 dBm RSSI' },
      { label: 'Low memory', command: 'DEMO HEALTH LOW_MEM', tone: 'warn', tip: 'Report low free heap and fragmented block' },
      { label: 'Brownout reset', command: 'DEMO HEALTH BROWNOUT', tip: 'Report brownout reset reason' },
      { label: 'Panic reset', command: 'DEMO HEALTH PANIC', tip: 'Report firmware crash reset reason' },
      { label: 'Upload fail +1', command: 'DEMO HEALTH UPLOAD_FAIL', tip: 'Increment upload failure counter' },
      { label: 'Health normal', command: 'DEMO HEALTH NORMAL', tone: 'primary', tip: 'Restore real ESP32 health telemetry' },
    ],
  },
]);
