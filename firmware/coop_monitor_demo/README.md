# Coop Monitor Demo Firmware (`coop-monitor-demo`)

Separate demo/showcase firmware for a **second classic ESP32 DevKit (`ESP32-WROOM-32`)** with real MQ-135 + AHT20/BMP280 sensors wired and **no physical microSD card**. Production field firmware (`firmware/coop_monitor/`) and `coop-monitor-01` data remain completely untouched.

> **Measurement scope:** MQ-135 measures **relative gas response (mV / baseline ratio)**, not calibrated or selective ammonia ppm.

## How it works

- **Real sensors by default:** reads live MQ-135 (GPIO34 via 10 kΩ/10 kΩ divider), AHT20 (0x38 on GPIO25/26), and BMP280 (0x76/0x77 on GPIO25/26) using the same CRC/trim-checked readers as production.
- **IEEE Paper Draft v7 MQ+THI Policy (`v7_policy.h`, `cloudflare-1.3.0-demo`):** replaces the broken static `1.15 μ` cutoff with the provisional two-tier **relative gas-response** policy — **Tier 1 Watch** (`1.25×` cal / `k = 3` upper → `GAS_WATCH`) and **Tier 2 Alert** (`1.29×` cal / `k = 5` / `~P90` → `GAS_WARNING` with sustained persistence and brief-dip bridging, toggling between fast demo `consecutive`-sample persistence and exact v7 `30 min / 15 min` bridge) — paired with independent laying-hen **THI** bands (`< 70 / 70–75 / 75–81 / ≥ 81`), water vapor pressure (`e`, hPa), analytical `MQ_vp` (never subtracted from live alarm cutoffs), 2-D dual-hazard coop state `[MQ_vp, THI]`, non-suppressing rapid `ΔRH` moisture advisories, rolling Stage-1 drift detection + re-anchoring, and BMP280 elevation/thermal QA.
- **Full Cloudflare Dashboard compatibility:** connects over verified TLS (`cloudflare_roots.h`) to the live Cloudflare Worker (`cloudflare-1.3.0-demo` stays 100% compatible with deployed Worker `fab8976d`) as a separate registered device (`coop-monitor-demo`, label **Coop Monitor Demo**). The dashboard header automatically shows a **Device selector dropdown** to switch between **Coop monitor 01** and **Coop Monitor Demo**.
- **Simulated microSD backup (`demo_sd_backup.h`):** since no physical SD reader is wired, readings and events buffer in RAM and commit in 512-byte sectors to an in-RAM virtual `/coop/bNNNNN.csv` file (flushing every 60 s or on demand). All 5 Console SD commands (`SD_STATUS`, `SD_TAIL`, `SD_FLUSH`, `SD_EJECT`, `SD_MOUNT`) and `Overview → Device health → SD backup` work live.
- **Fast demo timings (overridable):**
  - Boot warm-up: **15 seconds** (instead of 10 min), adjustable via `DEMO WARMUP <sec>`.
  - Clean-air calibration: **10 s stabilization + 20 s collection** (min 5 samples, 30 s total — instead of 15 min), toggleable to production timing via `DEMO CAL TIMING REAL`.
- **On-demand dashboard & USB Serial triggers:** stays in normal live-sensor mode until you click a trigger in **Dashboard → Console → Demo showcase triggers** (shown exclusively when **Coop Monitor Demo** is selected) or send `DEMO ...` commands over USB Serial Monitor (`115200 baud`, **Newline**).
- **Board safety guard:** `#if !CONFIG_IDF_TARGET_ESP32` and `esptool --chip esp32` prevent accidentally flashing this sketch onto the field ESP32-C3 SuperMini.

---

## Setup & flashing (run from repository root)

1. **Wire the classic ESP32 DevKit** per [WIRING.md](WIRING.md).
2. **Compile only (optional check):**
   ```powershell
   powershell.exe -NoProfile -ExecutionPolicy Bypass -File ".\firmware\coop_monitor_demo\build_demo.ps1"
   ```
3. **Upload to the classic ESP32 DevKit** (replace `COM7` with its actual port; close Serial Monitor first):
   ```powershell
   powershell.exe -NoProfile -ExecutionPolicy Bypass -File ".\firmware\coop_monitor_demo\upload_demo.ps1" -Port COM7
   ```
   *(Pass `-EraseFlash` on first use if you want a clean NVS partition.)*
4. **Provision Wi-Fi and `coop-monitor-demo` token** (reads gitignored `dashboard.demo.local.json`, never prints secrets):
   ```powershell
   powershell.exe -NoProfile -ExecutionPolicy Bypass -File ".\firmware\coop_monitor_demo\configure_demo_network.ps1" -Port COM7
   ```
5. **Open Serial Monitor** at **115200 baud, Newline**. Wait for `@NET,CLOUD CONNECTED,...`, then sign in to the dashboard and select **Coop Monitor Demo** in the top-right device dropdown.

---

## Demo triggers (Dashboard Console & USB Serial `115200 baud`, Newline)

Every trigger below can be clicked directly from the **Demo showcase triggers** card on the **Console** tab when **Coop Monitor Demo** is selected (running `cloudflare-*-demo` firmware), or typed over USB Serial Monitor at `115200 baud` (**Newline**). The Demo triggers card is automatically hidden on production devices (`Coop monitor 01`), and the Cloudflare Worker rejects `DEMO_TRIGGER` commands for non-demo firmware.

### Quick one-command showcase scenes
| Command | Effect |
|---|---|
| `DEMO SCENE NORMAL` | Clears all overrides/faults, finishes warm-up, ensures calibrated (seeds if missing), runs live real sensors |
| `DEMO SCENE WARNING` | Ensures calibrated, clears faults/warm-up, drives MQ above active threshold so `GAS_WARNING` triggers after `consecutive` samples |
| `DEMO SCENE HEAT` | Sets AHT20 to `31.5 °C`, `78 %RH` (**THI ≈ 85.0, Emergency ≥ 81**) while keeping gas normal |
| `DEMO SCENE FAULT` | Injects AHT20 fault (`AHT_ERROR`, warning suppression) + SD error + weak Wi-Fi (`-82 dBm`) → Overview Health **Needs attention** |
| `DEMO SCENE WARMUP` | Starts a 30-second `WARMUP` countdown (gas warnings paused even if MQ is high) |
| `DEMO SCENE UNCALIBRATED` | Clears stored calibration (`CAL_MISSING` guard, gas warnings disabled) |
| `DEMO RESET` | Clears every demo override and returns to 100% real hardware sensors (preserves Wi-Fi/cloud/calibration/settings) |
| `DEMO STATUS` | Prints current overrides, calibration, warm-up, SD state, and cloud status |
| `DEMO HELP` | Prints the full command cheat sheet |

### Granular triggers
- **MQ-135 gas response:**
  - `DEMO GAS WARN` — locks MQ at `active threshold + 65 mV` (captured when run, so raising a Manual threshold in dashboard Settings genuinely clears the warning!)
  - `DEMO GAS APPROACH` — locks MQ at `94%` of active threshold (yellow gauge bar on Overview without triggering warning)
  - `DEMO GAS CLEAN` — locks MQ at calibrated baseline
  - `DEMO GAS MV <0..3250>` — exact divided ADC input (e.g., `DEMO GAS MV 2450` triggers `MQ_ADC_HIGH`)
  - `DEMO GAS REAL` — clear gas override (uses real MQ-135 ADC, or simulated clean baseline if `DEMO MQ SIM ON` is saved)
  - `DEMO MQ SIM ON` / `DEMO MQ SIM OFF` — persisted in NVS across reboots; use `ON` while the MQ-135 is unplugged so real AHT20/BMP280 run cleanly with a steady ~180 mV baseline, then `OFF` once your replacement MQ-135 is wired
- **Temperature, humidity, THI bands, and pressure:**
  - `DEMO THI COMFORT` (`21.5 °C`, `55 %RH` → THI ≈ `67.6`)
  - `DEMO THI ALERT` (`24.8 °C`, `68 %RH` → THI ≈ `73.4`)
  - `DEMO THI DANGER` (`28.0 °C`, `72 %RH` → THI ≈ `78.6`)
  - `DEMO THI EMERGENCY` (`31.5 °C`, `78 %RH` → THI ≈ `85.0`)
  - `DEMO TEMP <C> <RH>` — custom temperature & humidity
  - `DEMO PRESSURE <hPa>` — custom BMP280 pressure
  - `DEMO ENV REAL` — back to real AHT20 & BMP280
- **Warning guards & faults:**
  - `DEMO FAULT AHT` | `DEMO FAULT BMP` | `DEMO FAULT ADC_HIGH` | `DEMO FAULT OLED`
  - `DEMO FAULT RECOVER` — clears faults and increments recovery counters
  - `DEMO WARMUP <sec>` — `0` skips warm-up; `30` starts a 30 s warm-up
- **Calibration:**
  - `DEMO CAL SEED` — instant valid calibration from current live sensor values
  - `DEMO CAL CLEAR` — clears NVS calibration (`CAL_MISSING`)
  - `DEMO CAL TIMING FAST` (`10 s + 20 s`, min 5 samples — default) / `DEMO CAL TIMING REAL` (`10 min + 5 min`, min 60 samples)
- **IEEE Draft v7 MQ+THI policy triggers (USB Serial `115200 baud`, Newline):**
  - `V7 STATUS` / `DEMO V7 STATUS` — print active v7 two-tier thresholds, persistence state, THI + band, vapor pressure, analytical `MQ_vp`, 2-D `[MQ_vp, THI]` state, elevation band, rapid-RH flag, and rolling drift stats
  - `DEMO V7 OCT` | `DEMO V7 NOVA` | `DEMO V7 NOVB` | `DEMO V7 AUTO` — load exact closed-dataset v7 regimes (`753.7/767.5`, `174.5/178.5`, `265.4/270.1 mV`) or return to calibrated `v7_auto` (`1.25× / 1.29×`)
  - `DEMO V7 WATCH` — pin MQ between Tier 1 Watch and Tier 2 Alert (`GAS_WATCH`, no red `GAS_WARNING`)
  - `DEMO V7 DUAL` — 2-D Dual-Hazard scene (`MQ ≥ Tier 2 Alert` + `THI Emergency ≥ 81`)
  - `DEMO V7 RAIN` — simulate 23 Oct rapid-RH rain spike (`+26 %RH`, 2-sample peak) -> triggers rapid-RH moisture advisory while persistence suppresses Tier 2 false alarm
  - `DEMO V7 DRIFT` / `DEMO V7 REANCHOR` — inject a `+41%` Stage-1 baseline shift into the rolling window, then re-anchor Watch/Alert (`1.02× med` / `max(P90, 1.04× med)`)
  - `DEMO V7 PERSIST FAST` | `DEMO V7 PERSIST REAL` — toggle demo persistence (`consecutive` samples, 1-sample dip bridge) vs. exact v7 paper persistence (`30 min` sustained, `15 min` dip bridge)
- **Virtual SD, offline queue, Device Health & Logs:**
  - `DEMO SD OK` | `DEMO SD ERROR` | `DEMO SD VERIFY_ERR` | `DEMO SD ABSENT`
  - `DEMO OFFLINE <sec>` | `DEMO OFFLINE ON` | `DEMO OFFLINE OFF` — pauses cloud exchanges locally while sensing queues in RAM + virtual SD; reconnects and drains backlog seamlessly on the same boot
  - `DEMO HEALTH WEAK_WIFI` | `DEMO HEALTH LOW_MEM` | `DEMO HEALTH BROWNOUT` | `DEMO HEALTH PANIC` | `DEMO HEALTH UPLOAD_FAIL` | `DEMO HEALTH NORMAL`
  - `DEMO LOG INFO <msg>` | `DEMO LOG WARN <msg>` | `DEMO LOG ERROR <msg>`

---

## Suggested 10-minute live showcase runbook

1. **Multi-device & Overview live telemetry:** Open the dashboard, switch the header dropdown from **Coop monitor 01** (real field history) to **Coop Monitor Demo**. Show the 5 live reading tiles (Gas response + gauge, Temperature, Humidity, Pressure, THI + band badge), real sensors responding to breath/warmth, and `Connected` + `Normal` badges.
2. **Chart views & THI heat-stress bands:** Run `DEMO THI COMFORT` → wait ~20 s → `DEMO THI ALERT` → ~20 s → `DEMO THI DANGER` → ~20 s → `DEMO THI EMERGENCY` → click **Refresh** on the trend card. Show **Single** (THI shaded bands + time-in-band breakdown), **Side by side** (synchronized hover cursor across all 5 charts), **All in one** (normalized toggleable series), and the **Step through readings** scrubber. Run `DEMO ENV REAL`.
3. **Live calibration from Dashboard Console (30 s):** Run `DEMO SCENE UNCALIBRATED` to show `Not calibrated` (`CAL_MISSING`). Open **Console**, select **Start calibration** (`CAL_START`), tick the reference-air checkbox, confirm. Watch status progress `Calibrating (settling)` → `Calibrating (measuring)` → `Normal`, command status `Queued → Accepted → Running → Completed`, and the read-only **Calibration** panel populate with baseline, SD, automatic threshold, reference temp/RH, and CRC32 revision.
4. **Gas warning, manual threshold & warning guards:**
   - Run `DEMO GAS APPROACH` (yellow gauge near threshold, still `Normal`).
   - Run `DEMO GAS WARN` → after 3 consecutive samples, show the red **Gas warning** banner, red Gas tile gauge, red trend shading, and tinted rows in **History**.
   - Open **Settings → Monitoring settings**, switch to **Manual** threshold above the current mV (and change sampling interval to e.g. `5 s`), click **Save settings**. Watch `Saved — waiting for the device to apply` → `Active on the device` and watch `GAS_WARNING` clear live! Switch back to **Automatic** (`2 s`).
   - Run `DEMO FAULT AHT` (or `DEMO WARMUP 20` or `DEMO FAULT ADC_HIGH`) while gas is high to prove **warning guards** suppress false gas warnings during sensor faults / warm-up / ADC saturation. Run `DEMO RESET`.
5. **Remote Console commands & virtual SD backup:** In **Console**, run `CONFIG_SHOW`, `CAL_SHOW`, `NET_STATUS`, `SD_FLUSH`, `SD_TAIL` (shows real CSV rows from `/coop/b00001.csv`), `SD_EJECT` (Overview Health shows SD `Disabled`), `SD_MOUNT` (opens `/coop/b00002.csv`), and `RESTART` (real software reboot → `Completed` on new boot + new entry in **Overview → Device health → Recent restarts**!).
6. **Device Health diagnostics & Firmware Logs filter:** Run `DEMO SCENE FAULT` + `DEMO LOG ERROR Demo fault check` to show **Device health** turning **Needs attention** with flagged items (`weak Wi-Fi`, `AHT20 sensor error`, `SD backup problem`) and **Firmware logs** switching between **All** and **Warnings and errors**. Run `DEMO RESET`.
7. **Offline resilience & queue drain + Pause uploads:**
   - Run `DEMO OFFLINE 35` → watch status turn `Offline` after 15 s, then automatically reconnect and drain all queued readings back into History/trends without losing a single sample!
   - Click **Pause uploads** on Overview → show yellow pause banner & paused state → click **Resume uploads**.
8. **History, numbered pages & CSV export:** Open **History**, toggle **Latest / Last hour / Custom range**, **Newest/Oldest first**, **Rows per page**, numbered pager, THI column tooltips, and **Export as CSV**.
9. **Discord Gas Warning Alerts:** Open **Settings → Gas warning alerts**, customize message using `{variable}` chips, toggle Warning/End **Preview** populated from `Coop Monitor Demo`'s latest reading, and click **Send test message** (instant Discord delivery check!). *(For a real cron-driven alert, set wait time to `5` min and hold `DEMO SCENE WARNING` for >5 min.)*
10. **Archives (Manual + Automatic + Verified ZIP):** On `Coop Monitor Demo`, open **Archives → Create an archive**, select a short recent window, label it (e.g., `Demo showcase run`), watch chunked R2 archival progress, expand the folder, inspect **Checksum** (SHA-256), and click **Download all as ZIP**. Switch back to `Coop monitor 01` to show **Automatic** daily archive folders too.
