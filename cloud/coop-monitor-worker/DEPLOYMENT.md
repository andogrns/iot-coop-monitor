# Cloudflare deployment record

**20 December 2026 rollout (user-authorized):** version `76a5b85c-bf39-49dd-9c46-75a535267a5f` replaces `fab8976d`. Adds IEEE Paper Draft v7 **MQ + THI** features across the dashboard and Discord bot: `GAS_WATCH` Tier 1 badges/banners/amber trend shading/History highlight, 2-D Dual-Hazard & THI Emergency (`≥ 81`) banners, Magnus–Tetens water vapor pressure (`VP hPa`) in trend tooltips/scrubber/Discord messages, 12 one-click `DEMO V7 ...` Console triggers (`public/demo-commands.js`), enriched Discord gas templates (`{thi}`, `{thi_band}`, `{vapor_pressure}`, `{coop_state}`), and independent laying-hen **THI heat-stress Discord alerts** (`src/thi-alerts.js` on the existing 5-min cron, D1 `system_state` key `thi_alert:<deviceId>`, configurable Emergency `≥ 81` / Danger `≥ 75` & wait time + `Heat (THI)` preview and test send in Settings).
- **Backend:** `src/thi-alerts.js` (new), `src/app.js`, `src/notify.js`.
- **Assets:** 13 modified assets uploaded (`thi.js`, `format.js`, `demo-commands.js`, `alert-settings.js`, `alerts.js`, `trends.js`, `console.js`, `app.js`, `style.css`, `index.html`, plus version-bumped `ui.js`, `archive-library.js`, `manual-archive.js`), 9 already present (22 total).
- **Unchanged:** `wrangler.jsonc`, D1 migrations, secrets, bindings, vars, crons, production `COMMAND_TYPES` (14 commands), and `coop-monitor-01` behavior (backward-compatible `alert_settings`).
- **Before deploy:** 160/160 Worker tests passed (including new `scripts/thi-alerts.test.mjs`); `version-assets.mjs` updated hashes across 9 files; 182 HTML IDs verified with 0 missing JS refs.
- **After deploy:** `/health` 200 ok; anonymous `/api/snapshot` & `/api/alerts` return 401; **22/22 live assets match local SHA-256**; physical `COM7` ESP32 (`cloudflare-1.3.0-demo`) verified exchanging cleanly (`CLOUD CONNECTED`, `http=200`, `clock=ready`, `dropped=0`).

**14 December 2026 second rollout (user-requested):** version `fab8976d-f6e2-4bca-a86f-1ef7b2289f7f` replaces `d8026127`. Adds the **Demo showcase triggers** card on the Console tab (visible exclusively for devices running `cloudflare-*-demo` firmware; hidden on production `coop-monitor-01`) and strict backend `DEMO_TRIGGER` allowlist handling (`src/protocol.js`, `src/storage.js`, shared `public/demo-commands.js`, `public/console.js`, `public/console.css`, `public/index.html`, plus `300/hr` console log cap for `-demo` firmware while keeping production at `60/hr`).
- **Assets:** `demo-commands.js` (new), `console.js`, `console.css`, `app.js`, `index.html` (22 total assets).
- **Unchanged:** `wrangler.jsonc`, migrations, secrets, bindings, vars, crons, production `COMMAND_TYPES` (14 commands), and `coop-monitor-01` behavior/UI.
- **Before deploy:** 156/156 Worker tests passed (4 new tests in `scripts/demo-commands.test.mjs`, including firmware parity and non-demo rejection); `version-assets.mjs` updated hashes cleanly.
- **After deploy:** `/health` ok; 22/22 live assets match local SHA-256; anonymous `/api/snapshot` returns 401; `POST /api/devices/coop-monitor-01/commands` with `DEMO_TRIGGER` rejected with HTTP `400 demo_command_unsupported`; signed-in Chrome E2E against live `COM7` ESP32 (`cloudflare-1.2.0-demo`) passed 16/16 checks (card hidden on `coop-monitor-01`, 40 buttons + 6 inline forms + all 5 SD commands enabled on `coop-monitor-demo`, live button clicks for `DEMO STATUS`/`DEMO SCENE WARNING`/`DEMO THI EMERGENCY`/`DEMO RESET`, inline forms for `Custom log` → live `#logs`, `Gas mV`, and `Offline (s)` receipt + reconnect, desktop light & 390 px dark mobile visual inspection with 0 console/page/HTTP errors and 0 horizontal overflow).

**14 December 2026 rollout (user-authorized):** version `d8026127-e2e8-47e1-940a-abdbe2db98a3` replaces `5100ef57`. Adds `/favicon.svg` and links it in `index.html`, eliminating the browser `/favicon.ico` 404 console error; also accompanies registration of second demo device `coop-monitor-demo` ("Coop Monitor Demo") in production D1 via `POST /api/devices` (`coop-monitor-01` untouched).
- **Assets:** `favicon.svg` (new) and `index.html`.
- **Unchanged:** backend `src/`, `wrangler.jsonc`, migrations; no secret, binding, var or cron change.
- **Before deploy:** 152/152 Worker tests passed; `version-assets.mjs` 0 changes.
- **Wrangler:** 2 assets uploaded, 19 already present (21 total).
- **After deploy:** `/health` ok; 21/21 live assets match local SHA-256; anonymous `/api/snapshot` returns 401; authenticated headless Chrome verified all 5 tabs on live `coop-monitor-demo` (0 page errors, 0 console errors, 0 HTTP ≥ 400 requests, 0 mobile overflow at 390 px, live `GAS_WARNING` banner + recovery, all 5 SD Console commands enabled, `coop-monitor-01` untouched).

**1 December 2026 second rollout (user-requested):** version `5100ef57-206e-4b0a-ace8-e2c626ece048` replaces `1d1bfd0b`. The Overview trend shows the last available data when no new readings arrive (device offline, uploads paused) instead of an empty window.
- **Assets:** `trends.js`, plus the `?v=` hash updates in `app.js` and `index.html`.
- **Unchanged:** backend `src/`, `wrangler.jsonc`, migrations; no secret, binding, var or cron change.
- **Before deploy:** `1d1bfd0b` was current; 17/20 live assets matched local and the other 3 differed only by this change; 152/152 tests passed; `version-assets.mjs` 0 changes; dry run showed the same bindings and vars.
- **Wrangler:** 3 assets uploaded, 17 already present.
- **After deploy:** `/health` ok; 20/20 live assets match local; the live `index.html` and `app.js` reference the new hashes; anonymous `/api/snapshot`, `/api/history` and `/api/alerts` return 401.
- **Not done:** no D1/R2 write or device action; the authenticated dashboard was not opened by the agent.

**1 December 2026 rollout (user-requested after reviewing the offline previews):** version `1d1bfd0b-612e-48d0-95a6-16d7ddf2ae64`. The dashboard takes the "Paper" look (variant B in `outputs/dashboard_refresh_2026-12-01/`), with the same layout, tiles and behaviour.
- **Assets:** `style.css`, `history.css`, `console.css`, `archives.css`, `index.html` (logo tile removed), `app.js` and `trends.js` (UI text separators only).
- **Unchanged:** backend `src/`, CSV export; no migration, secret, binding, var or cron change.
- **Before deploy:** all 20 live assets matched local; 150/150 tests passed; `version-assets.mjs` updated 2 files, then 0; dry run showed the same bindings and vars.
- **Wrangler:** 7 assets uploaded, 13 already present.
- **After deploy:** `/health` ok; all 20 live assets and the 5 versioned asset URLs match local; anonymous `/api/snapshot`, `/api/history` and `/api/alerts` return 401; the public sign-in page shows the new styling.
- **Not done:** no D1/R2 write, device action or Git commit; the authenticated dashboard was not opened by the agent.

**21 November 2026 rollout (user-requested after reviewing the local preview):** version `1bc3efed-c3d5-4b6c-b07e-cbe2d7f644bf` replaces `c10a2a0f`. The dashboard shows THI (temperature-humidity index), worked out in the browser from temperature and humidity: an Overview tile, a trend with heat-stress bands and the time spent in each band, THI in Side by side and All in one, and a History column.
- **Assets:** `index.html`, `app.js`, `trends.js`, `style.css` and the new `thi.js`.
- **Unchanged:** backend `src/` (as committed in `01fb53a`), CSV export; no migration, secret, binding, var or cron change.
- **Before deploy:** `c10a2a0f` was current. Every other live asset matched local, and the four changed ones differed only by the THI change. 150/150 tests passed and `version-assets.mjs` reported 0 changes.
- **Wrangler:** 5 assets uploaded, 15 already present.
- **After deploy:** `/health` ok; all 20 live assets and the 16 versioned asset URLs match local; anonymous `/api/snapshot`, `/api/history` and `/api/alerts` return 401.
- **Not done:** no D1/R2 write and no device action; the authenticated dashboard was not opened by the agent.

**20 November 2026 rollout (user-requested in the same task):** version `c10a2a0f-425a-426c-ae9c-c73b071259f9` replaces `84bbab7f`. The History tab now shows numbered pages instead of "Load more", with Rows per page as the page size.
- **Backend:** `src/history-pages.js` accepts an optional `offset` on entry-paged `/api/history`.
- **Assets:** `app.js`, `index.html`, `history.css` and the new `history-pager.js`.
- **Unchanged:** no migration, secret, binding, var or cron change.
- **Before deploy:** `84bbab7f` was current. The live `index.html`, `app.js` and `history.css` matched Git HEAD; the other live assets matched local. 144/144 tests passed and `version-assets.mjs` reported 0 changes. The new SQL ran read-only on production D1 and gave five offset pages equal to a plain sort.
- **Wrangler:** 4 assets uploaded, 15 already present.
- **After deploy:** `/health` ok; 12 live asset SHA-256 values match local; anonymous `/api/history`, `/api/snapshot` and `/api/archives/selection` return 401.
- **Not done:** no D1/R2 write and no device action; the authenticated dashboard was not opened by the agent.

**18 November 2026, second rollout (user-authorized):** version `84bbab7f-8749-4e3e-9472-c33f847a48e4` replaces `3af342f6`. Adds dashboard-configurable gas-warning alerts (Settings > Gas warning alerts): new `src/notify.js`, shared `public/alert-settings.js`, `public/alerts.js`, changes to `src/gas-alerts.js`, `src/device-alerts.js`, `src/app.js` (routes `GET/PUT /api/alerts`, `POST /api/alerts/test`), `app.js`, `index.html`, `console.css`. No migration, secret, binding, var or cron change; settings live in `system_state` keys `alert_settings`/`alert_delivery`, created only when saved or sent. Before deploy: `3af342f6` was live; every untouched live asset matched local; `src/` changes vs HEAD were only this feature; 139/139 tests; `version-assets.mjs` 0 changes. Wrangler: 5 assets uploaded, 13 already present. After deploy: `/health` ok; live `index.html`, `app.js`, `alerts.js`, `alert-settings.js`, `console.css`, `trends.js`, `style.css`, `format.js`, `ui.js`, `console.js` SHA-256 match local; anonymous `GET/PUT /api/alerts`, `POST /api/alerts/test` and `/api/snapshot` return 401. No D1/R2 write by the agent, no device action, no Git commit. The authenticated dashboard and a real Discord delivery were not checked by the agent.

**18 November 2026, rollout (user-authorized after reviewing the local preview):** version `3af342f6-0121-4106-a93d-63fbe3ab9a96` replaces `84598cb1`. Adds two Overview trend views, **Side by side** (four small-multiple charts on a shared time axis) and **All in one** (every reading indexed to its own range on one axis), next to the unchanged Single view. Assets only: `index.html`, `app.js`, `trends.js`, `style.css` (Wrangler uploaded 4, 12 already present). No backend, migration, secret, binding or cron change. Before deploy: 129/129 Node tests; `version-assets.mjs` 0 changes; `84598cb1` still current; all other live assets matched local. After deploy: `/health` ok; seven live asset SHA-256 values match local; anonymous snapshot, history and command list 401. The authenticated dashboard was not opened by the agent; no D1/R2 write or device action.

**15 November 2026, fourth rollout (user-authorized):** version `84598cb1-d3b2-475c-a787-7324df88e491`. Ships the dashboard UX redesign (previously local only) plus the Console "SD card backup" command group, and adds `SD_STATUS`, `SD_TAIL`, `SD_FLUSH`, `SD_EJECT`, `SD_MOUNT` to the command allowlist (`src/protocol.js`). No migration, secret, binding or cron change. Before deploy: 126/126 Node tests passed, `version-assets.mjs` reported 0 changes, `da2869c5` was still live. After deploy: `/health` 200; anonymous snapshot, command list and command POST 401; live `index.html`, `app.js`, `console.js`, `console.css`, `style.css`, `ui.js`, `format.js`, `history.css`, `archives.css` SHA-256 match local. Read-only D1: `coop-monitor-01` on `cloudflare-1.2.0` stored 46 readings in the 10 minutes to 12:17:33Z, after the deploy. The authenticated dashboard was not opened by the agent and no dashboard command was sent.

**15 November 2026, third rollout (user-authorized):** version `da2869c5-b6aa-454a-ae16-c9e2ca4bdc4d` groups automatic archive folders by UTC day instead of by hour (`src/archive-folders.js` only). No asset, migration, secret, binding or cron change; Wrangler reported no updated asset files. Before deploy: 113/113 tests passed, `61f099b3` was still live, all other local edits predated it, and four live dashboard asset hashes matched local. After deploy: `/health` 200; anonymous archive-folder and archive-file reads 401. Read-only D1 count: 71 automatic files in 24 hourly groups, now 6 daily folders (10–16 October 2026). The authenticated Archives tab was not opened by the agent.

**15 November 2026, second rollout:** version `61f099b3-8c8c-4e43-9b09-7a99d56da794` adds `health.largestFreeBlock` (sanitized) and dashboard rows for it and for `cause=tls_memory` restarts. 113/113 tests passed; live asset hashes matched. Firmware `cloudflare-1.1.0` health reports were read back from D1.

**15 November 2026 rollout (user-authorized after local tests):** version `a32e1471-5276-438d-a0dd-0fac41693723`. Adds optional `state.health` storage, `recentBoots` in the snapshot, a Device health card on Overview, and Discord offline/back-online alerts on the existing `*/5` cron. No schema migration, secret or binding change. Before deploy: 113/113 local Node tests passed (7 new in `scripts/device-health.test.mjs`) and a dry run built. After deploy: `/health` returned `ok`, and live `app.js`, `index.html` and `style.css` SHA-256 matched local files. Not yet observed: a real health report from firmware 1.1.0, or a real Discord offline/online delivery (the bot invitation was still open on 13 November).

**Record scope:** latest recorded rollout is **21 November 2026**, Worker `1bc3efed-c3d5-4b6c-b07e-cbe2d7f644bf` (THI on the dashboard); see the first entry below. Infrastructure values retain their original verification dates and are not today's account status.

Updated 13 October 2026, Asia/Jakarta. Archives now shows one expandable entry per session with label/range/archive date, individual files and all/selected ZIP downloads. All nine deployed asset hashes matched; live Home Testing Session metadata, original-file preservation and independently decoded ZIPs passed (19 files / 2,206 entries; selected two / 1,245). Earlier History range counts, DD/MM/YYYY dates, ordering and page sizes remain. No migration was needed. This rollout checked public assets/health and the named archive only; device/infrastructure values not explicitly rechecked retain their earlier verification date. Authenticated production browser UI and fresh physical acceptance were not tested.

| Item | Last recorded value (verification dates above) |
|---|---|
| Cloudflare account | `7865a0c25fe350bb4395009c91eb83d1` |
| Worker | `coop-monitor-worker` |
| Dashboard origin | `https://coop-monitor-worker.coop-monitor-worker.workers.dev` |
| Device exchange | `https://coop-monitor-worker.coop-monitor-worker.workers.dev/api/device/exchange` |
| Protocol | Version 1 |
| Last recorded version | `1bc3efed-c3d5-4b6c-b07e-cbe2d7f644bf` (21 November THI on the dashboard; no migration) |
| D1 database | `coop-monitor-db` |
| D1 ID | `ea267d2d-f237-4374-9c72-d4fd6efb632c` |
| D1 location | APAC; queries served by primary in HKG during checks |
| Schema | Migrations 0001–0004; remote readback confirms no pending migration |
| Device | `coop-monitor-01`; desired/applied revision 3; 30-second sampling; stored settings preserved |
| R2 bucket | `coop-monitor-archives` |
| R2 location/class | APAC / Standard |
| R2 public access | `r2.dev` disabled; custom public domains list empty |
| R2 binding | `ARCHIVES`; no external S3/API keys required |
| R2 lifecycle | No automatic archive deletion configured |
| Schedule | `*/15 * * * *` maintenance; `*/5 * * * *` Discord gas-warning check (UTC) |
| Secrets installed | `ADMIN_TOKEN`, `SESSION_SECRET`, `DISCORD_BOT_TOKEN` (13 November) |

## Access and provisioning

Owner sign-in uses `ownerKey` from `.credentials.local.json`, then an 8-hour signed HttpOnly/Secure cookie. Every owner data route checks authentication. This deployment uses its own owner sign-in; Cloudflare Access policies were not created. Public static login assets and health response do not contain device data or credentials.

The independent device token is registered as a SHA-256 hash in D1. `../../firmware/coop_monitor/dashboard.local.json` contains the exact device connection, ID and original token for local firmware provisioning. `.credentials.local.json`, `.secrets.production.json`, `.dev.vars`, `.local/*`, and the firmware provisioning file are confirmed Git-ignored. Secret values are omitted from this record.

## Completed

- 13 October archive folders: published `d19d670b-57b4-4108-be5f-ed7ca5b35c32` after fresh user authorization, 82 Node tests, 50 isolated Worker checks and synthetic browser checks. Nine live assets matched. Home Testing Session appeared once with correct label/range/archive date, 19 files and 2,206 entries; target job/manifests were unchanged. Full and selected-two-file ZIPs passed independent CRC, compressed/original SHA-256, gzip/JSON, count and duplicate checks; private/device/cursor access checks passed. No migration, cloud data/device writes, firmware or Git publication. Production verification read only public assets/health and the named archive; broader device-state preservation and authenticated production browser UI were not rechecked.

- 13 October History range count: published `7bbc4775-3566-4c61-b5e8-130062fe35f8` after explicit user authorization and 74 Node tests plus synthetic browser checks. The picker total uses the existing private read-only selection route and stays separate from loaded rows. Seven live asset hashes, eleven API/preservation checks and live count-to-complete-History comparison in both orders passed. No migration, backend/firmware change or cloud data/device writes; readings/settings/calibration were preserved.

- 13 October History date consistency: published `bc8c9f1d-bcab-4279-b527-e94dc2ce89f5` after explicit user approval. History dates display DD/MM/YYYY to match the picker; browser-local times and estimated labels remain. Local syntax/formatter/browser checks, six live asset hashes and eleven read-only API/preservation checks passed. No migration or cloud data/device writes; readings/settings/calibration were preserved.

- 13 October newest/oldest History order: both directions for recent retention and ranges, all page sizes, order-aware continuation/cursors and row numbering. Published `aee21cc5-7810-44d5-a934-f960a20b1364` after 67 Node tests, 44 isolated Worker checks and synthetic browser checks. Six asset hashes, 44 read-only production ordering checks and eleven API/preservation checks passed. No migration, cloud data writes, device operations or Git publication; existing readings/settings/calibration were preserved. See [verification](VERIFICATION.md).

- 13 October History page size: options 50/100/250/500/1,000, exact-entry pagination in latest/range views, automatic reload on size change and older-batch continuation. Published `2a12ba13-95e3-40e2-8456-ba54232471ad` after 65 Node tests, 36 isolated Worker checks and synthetic browser checks. Six asset hashes, 22 read-only live pagination checks and eleven API/preservation checks passed. Existing readings/settings/calibration were unchanged. No migration, cloud data writes, device operations or Git publication; see [verification](VERIFICATION.md).

- 13 October approved manual archives: private D1 backup, migration `0004_manual_archives.sql`, Worker `0ce40449-3102-4c19-b53d-22dfd179bbc0`, six asset hash matches, eleven owner/private API and preservation checks, 22 synthetic production checks and fixture cleanup. Latest 100 real readings/settings/calibration/firmware/pause state were unchanged. No real readings manually archived, device command/settings/flash or Git publication. Local browser checks passed previously; authenticated production browser UI and fresh ESP ingestion remain unverified. See [verification](VERIFICATION.md).

- 12 October approved Signal dashboard: top navigation, selectable metric tiles, responsive light/dark layout, calibration/capacity details, and **1h / 6h / 12h / 24h** trends via existing authenticated history pagination. Final version `8d50edc6-b376-44dd-bd48-dd06a29c9d40` preserves the earlier audit backend. All 46 Node tests, synthetic browser/CSP checks and packaging passed; five asset hashes and production owner-session navigation/range checks passed. Device revision/settings/calibration/firmware/pause state and latest 100 readings matched before/after. The real device remained offline and the four recent windows were empty. No device writes, schema migration, firmware flash or Git publication.

- 12 October authorized rollout: private D1 backup, additive archive index, compatible security/efficiency fixes and shared CSV helper. Version `c57d5a65-0e42-483c-a2dd-04433b0858c3`; previous version `8a7b1e95-5fa9-4151-9223-8e796188c70b`. Live synthetic retry/conflict/authentication/log-redaction checks passed with fixture removal; owner-session and asset readback checks passed. Real-device latest-100 history, calibration fingerprint and revision-2 five-second settings were unchanged. See [audit report](../../docs/BACKEND_AUDIT_2026-10-12.md). Deferred firmware-sensitive changes were not included.

- D1 created, two migrations applied, real device registered with default monitoring configuration.
- R2 activated by owner, bucket created and private access verified.
- Worker, dashboard assets, secrets, D1/R2 bindings and scheduled trigger deployed.
- Public TLS health, private API access, device protocol, configuration/commands, pause/resume, CSV, and R2 checksum/readback retention accepted using synthetic fixtures.
- Final synthetic fixture contained 900 readings across 30 minute blocks; compressed archive was 12,973 bytes. Fixture object/device/rows were removed afterward.
- Normal terminal wrapper `cf.ps1` prepared to resolve the earlier missing Node PATH issue.
- Physical `coop-monitor-01` firmware updated to `cloudflare-1.0.1` after verified flash/calibration backups; real HTTPS ingestion, applied revision 1 and continued uploads with Serial Monitor closed confirmed. See [root verification](../../VERIFICATION.md) for this separate device investigation.
- Overview spacing correction deployed: 16 px between the metrics and state/capacity rows, with a content-versioned stylesheet URL so cached clients load the new CSS on refresh. The live overview was visually reviewed; screenshot saved in ignored `outputs/cloudflare/overview-spacing-fixed.jpg`.
- Current-calibration panels deployed in Overview and Settings. Only the three dashboard assets changed; the Worker backend, firmware, credentials and database schema are unchanged. Public asset SHA-256 readback matched the local files. Browser review used synthetic sample data for normal, missing, offline and changed-calibration states; authenticated production telemetry was not fetched during this update.
- History now loads the newest 100 individual readings on entry and device change. The authenticated history route supports `mode=latest` with a reading count; custom ranges retain existing pagination/export behavior. Five in-memory SQLite tests and synthetic browser checks passed; no database migration or device change was required.
- Selected ranges now request descending history pages and share a newest-first, bottom-up-numbered table renderer with the default view. More pages preserve chronological ordering and renumber all loaded rows. The range button aligns with the date inputs on desktop and stacks at full width on mobile. Six SQLite tests and a two-page, 1,200-reading synthetic browser review passed. Public assets matched local SHA-256 after deployment.

No paid Workers upgrade, custom domain, extra storage product, S3 key, firmware erase/flash, or existing Apps Script/Sheets change was needed for this backend task. R2 remains metered outside included capacity; application guards and usage monitoring are described in `OPERATIONS.md`.

See `VERIFICATION.md` for backend evidence, [root verification](../../VERIFICATION.md) for the firmware compilation, and `FIRMWARE_HANDOFF.md` / the [firmware guide](../../firmware/coop_monitor/README.md) for USB cutover and device acceptance.

## 1 November 2026: multipart CSV export
User authorized publishing the tested change (95 local Node tests passed). Deployed version `ae9536c7-60fa-475e-8fe5-e07da01ecdb1` replaces `d19d670b-57b4-4108-be5f-ed7ca5b35c32`. CSV exports now request sequential pages and download numbered parts of at most 50,000 readings, with manual download links and partial-failure reporting. Four live asset hashes matched local files and anonymous History access returned 401. No migrations or device operations; authenticated browser downloads were not exercised.
