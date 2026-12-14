// Registers a separate demo device (default: coop-monitor-demo) on the live Cloudflare Worker
// via POST /api/devices without printing any secrets or modifying coop-monitor-01.
// Writes gitignored firmware/coop_monitor_demo/dashboard.demo.local.json for USB provisioning.
import { randomBytes } from 'node:crypto';
import { readFile, writeFile, mkdir } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const workerDir = fileURLToPath(new URL('../', import.meta.url));
const repoRoot = path.resolve(workerDir, '../..');
const credentialsPath = path.join(workerDir, '.credentials.local.json');
const demoConfigPath = path.join(repoRoot, 'firmware/coop_monitor_demo/dashboard.demo.local.json');

const deviceId = process.argv[2] ?? 'coop-monitor-demo';
const label = process.argv[3] ?? 'Coop Monitor Demo';

if (deviceId === 'coop-monitor-01') {
  console.error('Refusing to register or overwrite production device coop-monitor-01.');
  process.exit(1);
}
if (!/^[A-Za-z0-9_-]{1,64}$/.test(deviceId)) {
  console.error('Invalid deviceId: use 1-64 letters, digits, underscores, or hyphens.');
  process.exit(1);
}

const creds = JSON.parse(await readFile(credentialsPath, 'utf8'));
const workerUrl = (creds.workerUrl ?? 'https://coop-monitor-worker.coop-monitor-worker.workers.dev').replace(/\/$/, '');
const ownerKey = creds.ownerKey;
if (!ownerKey || typeof ownerKey !== 'string') {
  console.error('Missing ownerKey in .credentials.local.json.');
  process.exit(1);
}

let existing = null;
try {
  existing = JSON.parse(await readFile(demoConfigPath, 'utf8'));
} catch (err) {
  if (err.code !== 'ENOENT') throw err;
}

const token = (existing?.deviceId === deviceId && /^[a-f0-9]{64}$/.test(existing?.token ?? ''))
  ? existing.token
  : randomBytes(32).toString('hex');

const registerRes = await fetch(`${workerUrl}/api/devices`, {
  method: 'POST',
  headers: {
    'content-type': 'application/json',
    'authorization': `Bearer ${ownerKey}`,
  },
  body: JSON.stringify({ deviceId, label, token }),
});

const registerBody = await registerRes.json().catch(() => ({}));
if (registerRes.status === 201) {
  await mkdir(path.dirname(demoConfigPath), { recursive: true });
  await writeFile(demoConfigPath, JSON.stringify({
    backend: 'cloudflare',
    protocolVersion: 1,
    deviceId,
    endpoint: `${workerUrl}/api/device/exchange`,
    token,
  }, null, 2) + '\n');
  console.log(`Registered device '${deviceId}' ('${label}') on ${workerUrl} (HTTP 201).`);
  console.log(`Provisioning file written to firmware/coop_monitor_demo/dashboard.demo.local.json (gitignored; secret not printed).`);
} else if (registerRes.status === 409 && registerBody?.error === 'device_exists') {
  console.log(`Device '${deviceId}' is already registered on ${workerUrl} (HTTP 409 device_exists).`);
  if (existing?.deviceId === deviceId && /^[a-f0-9]{64}$/.test(existing?.token ?? '')) {
    console.log('Existing local provisioning file firmware/coop_monitor_demo/dashboard.demo.local.json was preserved.');
  } else {
    console.log('Warning: no matching local token file was found; do not overwrite the remote token without checking.');
  }
} else {
  console.error(`Registration failed: HTTP ${registerRes.status} (${registerBody?.error ?? 'unknown'}): ${registerBody?.message ?? ''}`);
  process.exit(1);
}

// Read-only verification via /api/snapshot (non-secret summary only).
const snapRes = await fetch(`${workerUrl}/api/snapshot`, {
  headers: { 'authorization': `Bearer ${ownerKey}` },
});
if (!snapRes.ok) {
  console.error(`Snapshot verification failed: HTTP ${snapRes.status}`);
  process.exit(1);
}
const snap = await snapRes.json();
const summary = (snap.devices ?? []).map(d => ({
  deviceId: d.deviceId,
  label: d.label,
  desiredRevision: d.desiredConfig?.revision ?? null,
  hasState: Boolean(d.state),
  stale: Boolean(d.stale),
}));
console.log('Live Worker device list verified:', JSON.stringify(summary));
