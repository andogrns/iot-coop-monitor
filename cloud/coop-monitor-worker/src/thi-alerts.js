// Independent laying-hen THI heat-stress alert message (IEEE Draft v7 MQ + THI policy).
// Runs on the same 5-minute cron as gas-alerts.js. Reads recent readings from D1 and writes D1
// only when a message is sent (system_state key `thi_alert:<deviceId>`, zero schema migration).
// Shares channel, reminders, mention, and delivery tracking with Settings > Coop alerts.
import { unpackSample } from './protocol.js';
import { readingThi } from '../public/thi.js';
import {
  DEFAULT_THI_ENDED_TEMPLATE,
  DEFAULT_THI_WARNING_TEMPLATE,
  THI_THRESHOLDS,
  buildMessage,
  messageVariables,
} from '../public/alert-settings.js';
import { channelReady, deliver, loadAlertSettings } from './notify.js';

const MINUTE = 60000;
const MAX_GAP_MS = 10 * MINUTE;
const STALE_MS = 10 * MINUTE;
const REMIND_SLACK_MS = MINUTE;
const iso = ms => new Date(ms).toISOString();
const stmt = (db, sql, ...values) => db.prepare(sql).bind(...values);
const stateKey = deviceId => `thi_alert:${deviceId}`;

// Pure evaluation of readings (ascending by time) against the chosen laying-hen THI threshold (81 or 75).
export function evaluateThi(readings, stored, now, afterMs, remindMs = 0, minThi = THI_THRESHOLDS.emergency) {
  const latest = readings.at(-1);
  if (!latest || now - latest.time > STALE_MS) return { action: 'none', reason: 'no_recent_readings' };
  const windowStart = now - afterMs - MAX_GAP_MS;
  const isHigh = r => { const v = readingThi(r); return Number.isFinite(v) && v >= minThi; };
  let start = null, reachesBoundary = false;
  if (isHigh(latest)) {
    let i = readings.length - 1;
    while (i > 0 && isHigh(readings[i - 1]) && readings[i].time - readings[i - 1].time <= MAX_GAP_MS) i--;
    start = readings[i].time;
    reachesBoundary = i === 0 && readings[0].time - windowStart <= MAX_GAP_MS;
  }
  const sameEpisode = stored && start !== null && (reachesBoundary || start <= stored.latestAt);
  const ended = stored && !sameEpisode;
  if (start === null) return ended ? { action: 'clear', latest } : { action: 'none', reason: 'no_heat_stress' };
  if (sameEpisode) {
    const lastSent = stored.lastSentAt ?? stored.notifiedAt;
    if (remindMs > 0 && now - lastSent >= remindMs - REMIND_SLACK_MS) {
      return { action: 'remind', since: stored.since, sinceIsLowerBound: Boolean(stored.sinceIsLowerBound), latest };
    }
    return { action: 'none', reason: 'already_notified' };
  }
  if (latest.time - start >= afterMs) {
    return { action: 'notify', clearFirst: Boolean(ended), since: start, sinceIsLowerBound: reachesBoundary, latest };
  }
  return ended ? { action: 'clear', latest } : { action: 'none', reason: 'heat_under_threshold', heatMs: latest.time - start };
}

async function recentReadings(env, deviceId, from) {
  const rows = (await stmt(env.DB, "SELECT boot_id,anchor_ms,data_json FROM reading_windows WHERE device_id=? AND block_id>=? AND data_json<>'[]' ORDER BY block_id", deviceId, iso(from - MINUTE)).all()).results;
  return rows.flatMap(row => JSON.parse(row.data_json).map(t => unpackSample(t, deviceId, row.boot_id, row.anchor_ms)))
    .map(r => ({ ...r, time: Date.parse(r.estimatedAt) }))
    .filter(r => r.time >= from)
    .sort((a, b) => a.time - b.time || a.seq - b.seq);
}

export function thiWarningMessage(device, decision, settings, now) {
  const vars = messageVariables({ device, reading: decision.latest, since: decision.since, sinceIsLowerBound: decision.sinceIsLowerBound, afterMinutes: settings.thiAfterMinutes, now });
  return buildMessage(DEFAULT_THI_WARNING_TEMPLATE, vars, { mention: settings.mention });
}

export function thiEndedMessage(device, decision, stored, settings, now) {
  const vars = messageVariables({ device, reading: decision.latest, since: stored?.since ?? null, sinceIsLowerBound: Boolean(stored?.sinceIsLowerBound), afterMinutes: settings.thiAfterMinutes, now });
  return buildMessage(DEFAULT_THI_ENDED_TEMPLATE, vars);
}

const saveEpisode = (env, deviceId, value, now) => stmt(env.DB, 'INSERT INTO system_state(key,value_json,updated_at) VALUES (?,?,?) ON CONFLICT(key) DO UPDATE SET value_json=excluded.value_json,updated_at=excluded.updated_at', stateKey(deviceId), JSON.stringify(value), iso(now)).run();

export async function thiAlerts(env, { fetchImpl = fetch, now = Date.now() } = {}) {
  const { settings } = await loadAlertSettings(env);
  if (!settings.thiEnabled) return { status: 'disabled' };
  if (!channelReady(env, settings)) return { status: `${settings.channel}_not_configured` };
  const minThi = THI_THRESHOLDS[settings.thiThreshold] ?? THI_THRESHOLDS.emergency;
  const afterMs = settings.thiAfterMinutes * MINUTE, remindMs = settings.remindEveryMinutes * MINUTE, results = [];
  const devices = (await env.DB.prepare('SELECT device_id,label FROM devices ORDER BY device_id').all()).results;
  for (const device of devices) {
    try {
      const row = await stmt(env.DB, 'SELECT value_json FROM system_state WHERE key=?', stateKey(device.device_id)).first();
      const stored = row ? JSON.parse(row.value_json) : null;
      const decision = evaluateThi(await recentReadings(env, device.device_id, now - afterMs - 2 * MAX_GAP_MS), stored, now, afterMs, remindMs, minThi);
      if (decision.action === 'clear' || decision.clearFirst) {
        if (settings.sendEnded) await deliver(env, fetchImpl, thiEndedMessage(device, decision, stored, settings, now), settings, { kind: 'thi_ended', now });
        await stmt(env.DB, 'DELETE FROM system_state WHERE key=?', stateKey(device.device_id)).run();
      }
      if (decision.action === 'notify') {
        await deliver(env, fetchImpl, thiWarningMessage(device, decision, settings, now), settings, { kind: 'thi_warning', ping: true, now });
        await saveEpisode(env, device.device_id, { since: decision.since, sinceIsLowerBound: decision.sinceIsLowerBound, latestAt: decision.latest.time, notifiedAt: now, lastSentAt: now }, now);
      }
      if (decision.action === 'remind') {
        await deliver(env, fetchImpl, thiWarningMessage(device, decision, settings, now), settings, { kind: 'thi_reminder', ping: true, now });
        await saveEpisode(env, device.device_id, { ...stored, latestAt: decision.latest.time, lastSentAt: now }, now);
      }
      results.push({ deviceId: device.device_id, action: decision.action, reason: decision.reason });
    } catch (error) {
      console.error('thi_alert_failed', device.device_id, String(error?.message ?? error).slice(0, 80));
      results.push({ deviceId: device.device_id, action: 'failed' });
    }
  }
  return { status: 'checked', results };
}
