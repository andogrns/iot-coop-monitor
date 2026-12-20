// Independent laying-hen THI heat-stress Discord alerts (IEEE Draft v7 MQ + THI policy).
// Local SQLite fixture only; Discord API is stubbed.
import assert from 'node:assert/strict';
import { test } from 'node:test';
import { fixture, deviceId } from './backend-fixture.mjs';
import { blockKey } from '../src/storage.js';
import { evaluateThi, thiAlerts } from '../src/thi-alerts.js';
import { saveAlertSettings, sendTestAlert } from '../src/notify.js';
import { defaultAlertSettings, SCOPE_FOOTER } from '../public/alert-settings.js';

const MIN = 60000, NOW = Date.UTC(2026, 11, 20, 14, 0, 0);
// Tuple: [seq, uptimeMs, sampledAt, mqRaw, mqMv, mqRatio, mqThresholdMv, ahtC, rhPct, bmpC, pressHpa, status, cfgRev, calRev]
const tuple = (seq, uptimeMs, tempC, rhPct, status = 'OK') =>
  [seq, uptimeMs, null, 900, 244, 1.79, 270.1, tempC, rhPct, tempC + 0.5, 888.0, status, 1, 1];

function seed(db, fromMin, toMin, envFor) {
  const anchor = NOW - 6 * 3600000;
  for (let m = fromMin, seq = 1; m >= toMin; m--, seq++) {
    const uptime = NOW - m * MIN - anchor;
    const { t, rh, status = 'OK' } = envFor(m);
    db.prepare('INSERT INTO reading_windows(device_id,block_id,boot_id,anchor_ms,data_json,received_at,revision) VALUES (?,?,?,?,?,?,1)')
      .run(deviceId, blockKey(anchor, uptime, 'boot'), 'boot', anchor, JSON.stringify([tuple(seq, uptime, t, rh, status)]), new Date(NOW).toISOString());
  }
}

function discordStub({ status = 200 } = {}) {
  const calls = [];
  const fetchImpl = async (url, init = {}) => {
    calls.push({ url, method: init.method ?? 'GET', body: init.body ? JSON.parse(init.body) : null });
    if (status !== 200) return new Response('{}', { status });
    if (url.endsWith('/users/@me/guilds')) return Response.json([{ id: '42' }]);
    if (url.endsWith('/guilds/42')) return Response.json({ id: '42', system_channel_id: '555' });
    return Response.json({ id: 'msg' });
  };
  return { calls, fetchImpl, posts: () => calls.filter(c => c.method === 'POST') };
}

const withToken = env => ({ ...env, DISCORD_BOT_TOKEN: 'test-token' });
const run = (env, stub, now = NOW) => thiAlerts(withToken(env), { fetchImpl: stub.fetchImpl, now });
const save = (env, changes, rev = 0) => saveAlertSettings(env, { expectedRevision: rev, settings: { ...defaultAlertSettings(), ...changes } }, NOW);

const EMERG = { t: 31.5, rh: 78 };   // THI ~85.0 (Emergency >= 81)
const DANGER = { t: 28.0, rh: 72 };  // THI ~78.6 (Danger 75-81)
const COMFORT = { t: 21.5, rh: 55 }; // THI ~67.6 (Comfort < 70)

test('THI alerts: no message under 30 min, notifies once >= 30 min of Emergency (>= 81), includes vapor pressure & scope footer', async t => {
  const { env, db } = await fixture(t);
  seed(db, 40, 0, m => m <= 20 ? EMERG : COMFORT);
  const stub = discordStub();
  assert.equal((await run(env, stub)).results[0].reason, 'heat_under_threshold');
  assert.equal(stub.posts().length, 0);

  // Extend to 35 continuous minutes of Emergency + GAS_WARNING -> Dual hazard in message!
  const { env: env2, db: db2 } = await fixture(t);
  seed(db2, 40, 0, m => m <= 35 ? { ...EMERG, status: 'GAS_WARNING' } : COMFORT);
  const stub2 = discordStub();
  assert.equal((await run(env2, stub2)).results[0].action, 'notify');
  assert.equal(stub2.posts().length, 1);
  const content = stub2.posts()[0].body.content;
  assert.match(content, /Heat stress \(Emergency\) ongoing for 35 min/);
  assert.match(content, /\(Dual hazard\)/);
  assert.match(content, /Vapor pressure \d+\.\d hPa/);
  assert.ok(content.endsWith(SCOPE_FOOTER));
  // Does not duplicate on the next 5-minute check.
  assert.equal((await run(env2, stub2, NOW + 5 * MIN)).results[0].reason, 'already_notified');
  assert.equal(stub2.posts().length, 1);
});

test('THI alerts respect Danger (>= 75) threshold, reminders, end-message and independent thiEnabled toggle', async t => {
  const { env, db } = await fixture(t);
  seed(db, 45, 0, m => m <= 35 ? DANGER : COMFORT);
  const stub = discordStub();
  // Default threshold is Emergency (81), so Danger (~78.6) does not alert yet.
  assert.equal((await run(env, stub)).results[0].reason, 'no_heat_stress');

  // Switch threshold to Danger (>= 75), disable gas alerts (independent!), enable 30-min reminders.
  await save(env, { enabled: false, thiEnabled: true, thiThreshold: 'danger', thiAfterMinutes: 30, remindEveryMinutes: 30 });
  assert.equal((await run(env, stub)).results[0].action, 'notify');
  assert.match(stub.posts()[0].body.content, /Heat stress \(Danger\) ongoing for 35 min/);

  // Reminder after 30 min
  seed(db, -1, -30, () => DANGER);
  assert.equal((await run(env, stub, NOW + 30 * MIN)).results[0].action, 'remind');
  assert.equal(stub.posts().length, 2);

  // Drop back to Comfort -> sends ended message and deletes state
  seed(db, -31, -35, () => COMFORT);
  assert.equal((await run(env, stub, NOW + 35 * MIN)).results[0].action, 'clear');
  assert.match(stub.posts()[2].body.content, /Heat stress below threshold/);
  assert.equal(db.prepare("SELECT COUNT(*) AS n FROM system_state WHERE key LIKE 'thi_alert:%'").get().n, 0);

  // Switch thiEnabled off -> does nothing
  await save(env, { thiEnabled: false }, 1);
  assert.equal((await run(env, stub, NOW + 40 * MIN)).status, 'disabled');
});

test('THI alerts ignore offline/stale readings and test send works for kind=thi', async t => {
  const { env, db } = await fixture(t);
  seed(db, 60, 20, () => EMERG);
  const stub = discordStub();
  assert.equal((await run(env, stub)).results[0].reason, 'no_recent_readings');
  assert.equal(evaluateThi([], null, NOW, 30 * MIN).reason, 'no_recent_readings');

  const res = await sendTestAlert(withToken(env), { kind: 'thi', deviceId, settings: defaultAlertSettings() }, { fetchImpl: stub.fetchImpl, now: NOW });
  assert.equal(res.sent, true);
  assert.match(stub.posts()[0].body.content, /Test message from the dashboard.*Heat stress \(Emergency\)/s);
  assert.deepEqual(stub.posts()[0].body.allowed_mentions, { parse: [] });
});
