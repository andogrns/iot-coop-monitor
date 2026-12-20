import test from 'node:test';
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import app from '../src/app.js';
import { DEMO_COMMAND_TYPE, COMMAND_TYPES, validateCommand } from '../src/protocol.js';
import { DEMO_GROUPS, supportsDemoCommands, validateDemoCommand } from '../public/demo-commands.js';
import { supportsSdCommands } from '../public/console.js';
import { fixture, request, deviceToken, deviceId, payload } from './backend-fixture.mjs';

test('firmware version checks distinguish demo firmware from production while preserving SD command support', () => {
  for (const v of ['cloudflare-1.2.0-demo', 'cloudflare-1.3.5-demo', 'cloudflare-2.0.0-demo']) {
    assert.equal(supportsDemoCommands(v), true, v);
    assert.equal(supportsSdCommands(v), true, v);
  }
  for (const v of ['cloudflare-1.2.0', 'cloudflare-1.0.4', 'cloudflare-1.2.0-dev', 'demo', '', null, undefined]) {
    assert.equal(supportsDemoCommands(v), false, String(v));
  }
  assert.equal(supportsSdCommands('cloudflare-1.1.0-demo'), false);
});

test('every Console demo trigger button and parameterized command passes strict allowlist validation', () => {
  assert.ok(DEMO_GROUPS.length >= 6);
  assert.ok(DEMO_GROUPS.some(g => g.id === 'v7' && g.buttons.length >= 10), 'v7 MQ+THI group present');
  let buttonCount = 0;
  for (const g of DEMO_GROUPS) {
    assert.ok(g.buttons.length > 0, g.id);
    for (const b of g.buttons) {
      buttonCount++;
      assert.equal(validateDemoCommand(b.command), b.command, b.command);
      assert.notEqual(b.command, 'DEMO OFFLINE ON', 'UI must not expose indefinite remote offline lockout');
    }
  }
  assert.ok(buttonCount >= 47);

  // Parameterized commands
  for (const valid of [
    'DEMO GAS MV 0',
    'DEMO GAS MV 3250',
    'DEMO TEMP 29.5 74',
    'DEMO TEMP -10.25 100',
    'DEMO PRESSURE 1013.25',
    'DEMO WARMUP 0',
    'DEMO WARMUP 3600',
    'DEMO OFFLINE 5',
    'DEMO OFFLINE 1800',
    'DEMO LOG INFO Hello showcase',
    'DEMO LOG WARN High reading check',
    'DEMO LOG ERROR Simulated fault note',
  ]) {
    assert.equal(validateDemoCommand(valid), valid, valid);
  }
  assert.equal(validateDemoCommand('  DEMO RESET  '), 'DEMO RESET');

  // Rejected commands (no free-form shell, out-of-range, or control characters)
  for (const bad of [
    '',
    'RESET',
    'WIFI SET foo bar',
    'DEMO SHELL rm -rf /',
    'DEMO GAS MV 3251',
    'DEMO GAS MV -1',
    'DEMO TEMP 90 50',
    'DEMO TEMP 25 101',
    'DEMO PRESSURE 250',
    'DEMO PRESSURE 1250',
    'DEMO WARMUP 3601',
    'DEMO OFFLINE 4',
    'DEMO OFFLINE 1801',
    'DEMO LOG DEBUG secret',
    'DEMO LOG INFO ',
    `DEMO LOG INFO ${'x'.repeat(121)}`,
    'DEMO RESET\nWIFI STATUS',
    null,
    42,
  ]) {
    assert.equal(validateDemoCommand(bad), null, String(bad));
  }
});

test('DEMO_TRIGGER stays outside production COMMAND_TYPES and matches demo firmware protocol header', async () => {
  assert.equal(COMMAND_TYPES.includes(DEMO_COMMAND_TYPE), false);
  const prodHeader = await readFile(new URL('../../../firmware/coop_monitor/dashboard_protocol.h', import.meta.url), 'utf8');
  assert.equal(prodHeader.includes('DEMO_TRIGGER'), false);

  const demoHeader = await readFile(new URL('../../../firmware/coop_monitor_demo/dashboard_protocol.h', import.meta.url), 'utf8');
  const fwMatch = /FIRMWARE_VERSION\[\]\s*=\s*"([^"]+)"/.exec(demoHeader);
  assert.ok(fwMatch, 'demo firmware must define FIRMWARE_VERSION');
  assert.equal(supportsDemoCommands(fwMatch[1]), true, fwMatch[1]);
  assert.ok(demoHeader.includes('"DEMO_TRIGGER"'));

  const validated = validateCommand({ type: 'DEMO_TRIGGER', args: { command: '  DEMO SCENE HEAT  ' } });
  assert.deepEqual(validated, { type: 'DEMO_TRIGGER', args: { command: 'DEMO SCENE HEAT' }, ttlSec: 60 });
  assert.throws(() => validateCommand({ type: 'DEMO_TRIGGER', args: { command: 'DEMO RESET', extra: true } }));
  assert.throws(() => validateCommand({ type: 'DEMO_TRIGGER', args: { command: 'NET_STATUS' } }));
});

test('Worker rejects DEMO_TRIGGER on non-demo devices and delivers + records it for cloudflare-*-demo devices', async t => {
  const { env } = await fixture(t);

  // Before any exchange (unknown firmware), DEMO_TRIGGER is rejected.
  const before = await app.fetch(request(`/api/devices/${deviceId}/commands`, {
    method: 'POST', value: { type: 'DEMO_TRIGGER', args: { command: 'DEMO SCENE WARNING' } },
  }), env);
  assert.equal(before.status, 400);
  assert.equal((await before.json()).error, 'demo_command_unsupported');

  // After production firmware check-in (cloudflare-1.2.0), DEMO_TRIGGER is still rejected.
  const prodCheckin = payload({ state: { ...payload().state, firmwareVersion: 'cloudflare-1.2.0' } });
  assert.equal((await app.fetch(request('/api/device/exchange', { method: 'POST', token: deviceToken, value: prodCheckin }), env)).status, 200);
  const prodCmd = await app.fetch(request(`/api/devices/${deviceId}/commands`, {
    method: 'POST', value: { type: 'DEMO_TRIGGER', args: { command: 'DEMO SCENE WARNING' } },
  }), env);
  assert.equal(prodCmd.status, 400);
  assert.equal((await prodCmd.json()).error, 'demo_command_unsupported');

  // After demo firmware check-in (cloudflare-1.2.0-demo), DEMO_TRIGGER is accepted and delivered with args.command.
  const demoCheckin = payload({
    readings: [],
    state: { ...payload().state, uptimeMs: 12000, firmwareVersion: 'cloudflare-1.2.0-demo' },
  });
  assert.equal((await app.fetch(request('/api/device/exchange', { method: 'POST', token: deviceToken, value: demoCheckin }), env)).status, 200);

  const queued = await app.fetch(request(`/api/devices/${deviceId}/commands`, {
    method: 'POST', value: { type: 'DEMO_TRIGGER', args: { command: 'DEMO LOG WARN Showcase note' }, ttlSec: 60 },
  }), env);
  assert.equal(queued.status, 201);
  const created = await queued.json();
  assert.equal(created.type, 'DEMO_TRIGGER');
  assert.deepEqual(created.args, { command: 'DEMO LOG WARN Showcase note' });

  // Device picks up DEMO_TRIGGER with exact args.command.
  const poll = await (await app.fetch(request('/api/device/exchange', {
    method: 'POST', token: deviceToken, value: { ...demoCheckin, state: { ...demoCheckin.state, uptimeMs: 14000 } },
  }), env)).json();
  assert.equal(poll.commands.length, 1);
  assert.equal(poll.commands[0].id, created.id);
  assert.equal(poll.commands[0].type, 'DEMO_TRIGGER');
  assert.deepEqual(poll.commands[0].args, { command: 'DEMO LOG WARN Showcase note' });

  // Device completes DEMO_TRIGGER and command history exposes args.command + result.message.
  const ack = await (await app.fetch(request('/api/device/exchange', {
    method: 'POST', token: deviceToken,
    value: {
      ...demoCheckin,
      state: { ...demoCheckin.state, uptimeMs: 16000 },
      commandResults: [{ id: created.id, status: 'completed', message: 'WARN log line queued' }],
    },
  }), env)).json();
  assert.deepEqual(ack.acked.commandResults, [created.id]);

  const history = await (await app.fetch(request(`/api/devices/${deviceId}/commands`), env)).json();
  const entry = history.commands.find(c => c.id === created.id);
  assert.ok(entry);
  assert.equal(entry.status, 'completed');
  assert.deepEqual(entry.args, { command: 'DEMO LOG WARN Showcase note' });
  assert.equal(entry.result.message, 'WARN log line queued');
});
