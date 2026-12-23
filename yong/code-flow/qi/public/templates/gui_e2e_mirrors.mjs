#!/usr/bin/env node
/**
 * GUI 3-Mirror E2E Template (Web / Electron via Playwright, ESM)
 * Canonical rule: yong/code-flow/shu/public/shu-code-e2e-penetration.md
 *
 * Usage:
 *   1. Copy or import this module into your project's e2e/ directory.
 *   2. Set APP_URL (default http://127.0.0.1:3000) or ELECTRON_APP_ENTRY.
 *   3. Run zero-dependency logic self-test:
 *        node yong/code-flow/qi/public/templates/gui_e2e_mirrors.mjs --self-test
 */

import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

export function createMirrorMetrics() {
  return {
    dead_buttons: 0,
    console_rpc_errors: 0,
    reload_roundtrip_done: 0,
    reload_roundtrip_total: 0,
    errors: [],
    checks: [],
  };
}

function matchesAllowRule(entry, allowRules) {
  for (const rule of allowRules) {
    if (typeof rule === 'function' && rule(entry)) return true;
    if (rule instanceof RegExp && rule.test(entry.message)) return true;
    if (typeof rule === 'string' && entry.message.includes(rule)) return true;
  }
  return false;
}

/**
 * Mirror 2: Zero Swallowed Errors (console.error, pageerror, HTTP >= 400, RPC ok:false).
 * Guards against 204/304/empty body before JSON parsing.
 */
export function attachErrorMirror(page, options = {}) {
  const { allowRules = [], metrics = createMirrorMetrics() } = options;
  const errors = metrics.errors;

  const recordError = (kind, message, meta = {}) => {
    const entry = { kind, message: String(message), ...meta };
    if (matchesAllowRule(entry, allowRules)) return;
    errors.push(entry);
    metrics.console_rpc_errors = errors.length;
  };

  const onConsole = (msg) => {
    if (msg && typeof msg.type === 'function' && msg.type() === 'error') {
      const text = typeof msg.text === 'function' ? msg.text() : String(msg);
      recordError('console.error', text);
    }
  };

  const onPageError = (err) => {
    recordError('pageerror', err?.stack || err?.message || String(err));
  };

  const onResponse = async (response) => {
    if (!response || typeof response.status !== 'function') return;
    const status = response.status();
    const url = typeof response.url === 'function' ? response.url() : '';
    if (status >= 400) {
      recordError('http_error', `HTTP ${status} ${url}`, { status, url });
      return;
    }
    if (status === 204 || status === 304) return;

    const headers = typeof response.headers === 'function' ? response.headers() : {};
    const contentType = String(headers['content-type'] || headers['Content-Type'] || '').toLowerCase();
    if (!contentType.includes('json')) return;

    try {
      let body = null;
      if (typeof response.text === 'function') {
        const raw = await response.text();
        if (!raw || !raw.trim()) return;
        body = JSON.parse(raw);
      } else if (typeof response.json === 'function') {
        body = await response.json();
      }
      if (body && typeof body === 'object' && body.ok === false) {
        const detail = body.error || body.message || 'ok:false';
        recordError('rpc_ok_false', `RPC ok:false ${url}: ${detail}`, { status, url });
      }
    } catch {
      // Ignore empty/non-JSON payloads on non-error responses (e.g. aborted/empty 200).
    }
  };

  page.on('console', onConsole);
  page.on('pageerror', onPageError);
  page.on('response', onResponse);

  return {
    metrics,
    errors,
    detach() {
      if (typeof page.off === 'function') {
        page.off('console', onConsole);
        page.off('pageerror', onPageError);
        page.off('response', onResponse);
      }
    },
  };
}

async function captureObservableState(page) {
  const url = typeof page.url === 'function' ? page.url() : '';
  let domDigest = '';
  if (typeof page.evaluate === 'function') {
    domDigest = await page.evaluate(() => {
      const root = document.body;
      if (!root) return '';
      const text = (root.innerText || root.textContent || '').trim();
      const count = root.querySelectorAll('*').length;
      return `${count}:${text.slice(0, 2000)}`;
    });
  }
  return { url, domDigest };
}

/**
 * Mirror 1: Zero Silent Dead Buttons.
 * Requires accessibility-tree locator (getByTestId / getByRole); rejects bare coordinates.
 */
export async function clickWithEffectMirror(page, locator, options = {}) {
  const {
    label = 'unnamed-control',
    effectTimeoutMs = 500,
    pollIntervalMs = 25,
    checkEffect = null,
    metrics = createMirrorMetrics(),
  } = options;

  if (!Number.isFinite(effectTimeoutMs) || effectTimeoutMs <= 0) {
    throw new Error(`[Mirror1:InvalidConfig] effectTimeoutMs must be > 0 for "${label}"`);
  }
  if (!locator || typeof locator.click !== 'function') {
    throw new Error(`[Mirror1:InvalidLocator] "${label}" must use an accessibility-tree locator, not coordinates`);
  }
  if (typeof locator.waitFor === 'function') {
    await locator.waitFor({ state: 'visible', timeout: Math.max(effectTimeoutMs, 2000) });
  }

  let sideEventCount = 0;
  const bump = () => {
    sideEventCount += 1;
  };
  page.on('request', bump);
  page.on('dialog', bump);
  page.on('download', bump);

  try {
    const before = await captureObservableState(page);
    await locator.click();

    const deadline = Date.now() + effectTimeoutMs;
    let observed = false;
    while (Date.now() <= deadline) {
      if (typeof checkEffect === 'function' && (await checkEffect())) {
        observed = true;
        break;
      }
      if (sideEventCount > 0) {
        observed = true;
        break;
      }
      const after = await captureObservableState(page);
      if (after.url !== before.url || after.domDigest !== before.domDigest) {
        observed = true;
        break;
      }
      await new Promise((resolve) => setTimeout(resolve, pollIntervalMs));
    }

    if (!observed) {
      metrics.dead_buttons += 1;
      metrics.checks.push({ mirror: 'dead_buttons', label, passed: false });
      throw new Error(`[Mirror1:DeadButton] No observable side-effect within ${effectTimeoutMs}ms for "${label}"`);
    }
    metrics.checks.push({ mirror: 'dead_buttons', label, passed: true });
    return { label, passed: true };
  } finally {
    if (typeof page.off === 'function') {
      page.off('request', bump);
      page.off('dialog', bump);
      page.off('download', bump);
    }
  }
}

/**
 * Mirror 3: Reload Persistence Round-Trip.
 * Mutates state, asserts non-empty server ID, forces page.reload(), and verifies persistence.
 */
export async function verifyReloadPersistence(page, options = {}) {
  const {
    label = 'unnamed-mutation',
    mutate,
    readServerId,
    verifyAfterReload,
    waitUntil = 'networkidle',
    metrics = createMirrorMetrics(),
  } = options;

  if (typeof mutate !== 'function' || typeof readServerId !== 'function' || typeof verifyAfterReload !== 'function') {
    throw new Error(`[Mirror3:InvalidConfig] "${label}" requires mutate, readServerId, and verifyAfterReload`);
  }

  metrics.reload_roundtrip_total += 1;
  await mutate();

  const serverId = await readServerId();
  if (serverId === null || serverId === undefined || String(serverId).trim().length === 0) {
    metrics.checks.push({ mirror: 'reload_roundtrip', label, passed: false, reason: 'missing_server_id' });
    throw new Error(`[Mirror3:MissingServerId] Mutation "${label}" returned empty server ID`);
  }

  await page.reload({ waitUntil });
  const persisted = await verifyAfterReload(String(serverId));
  if (persisted === false) {
    metrics.checks.push({ mirror: 'reload_roundtrip', label, passed: false, reason: 'lost_after_reload' });
    throw new Error(`[Mirror3:ReloadLost] State for "${label}" (id=${serverId}) did not survive reload`);
  }

  metrics.reload_roundtrip_done += 1;
  metrics.checks.push({ mirror: 'reload_roundtrip', label, serverId: String(serverId), passed: true });
  return { label, serverId: String(serverId), passed: true };
}

// LINT.IfChange(gui_3mirror_receipt)
export function formatGuiReceipt(metrics, options = {}) {
  const { runner = 'playwright', artifact = 'none' } = options;
  return (
    `gui_3mirror_receipt: ` +
    `dead_buttons=${metrics.dead_buttons} | ` +
    `console_rpc_errors=${metrics.console_rpc_errors} | ` +
    `reload_roundtrip=${metrics.reload_roundtrip_done}/${metrics.reload_roundtrip_total} | ` +
    `runner=${runner} | ` +
    `artifact=${artifact}`
  );
}

export async function writeGuiReceipt(metrics, outPath, options = {}) {
  const { runner = 'playwright' } = options;
  const payload = {
    runner,
    dead_buttons: metrics.dead_buttons,
    console_rpc_errors: metrics.console_rpc_errors,
    reload_roundtrip: `${metrics.reload_roundtrip_done}/${metrics.reload_roundtrip_total}`,
    errors: metrics.errors,
    checks: metrics.checks,
  };
  const serialized = `${JSON.stringify(payload, null, 2)}\n`;
  await fs.mkdir(path.dirname(outPath), { recursive: true });
  await fs.writeFile(outPath, serialized, 'utf8');
  const sha12 = crypto.createHash('sha256').update(serialized, 'utf8').digest('hex').slice(0, 12);
  const artifact = `${path.basename(outPath)}:${sha12}`;
  return { receipt: formatGuiReceipt(metrics, { runner, artifact }), sha12, outPath };
}
// LINT.ThenChange(yong/code-flow/shu/public/shu-code-e2e-penetration.md:gui_3mirror_receipt, yong/code-flow/qi/public/templates/gui_e2e_mirrors_flutter.dart:gui_3mirror_receipt)

export function assertReceiptClean(metrics) {
  assert.equal(metrics.dead_buttons, 0, `Expected dead_buttons=0, got ${metrics.dead_buttons}`);
  assert.equal(metrics.console_rpc_errors, 0, `Expected console_rpc_errors=0, got ${metrics.console_rpc_errors}`);
  assert.equal(
    metrics.reload_roundtrip_done,
    metrics.reload_roundtrip_total,
    `Expected reload_roundtrip=${metrics.reload_roundtrip_total}/${metrics.reload_roundtrip_total}, got ${metrics.reload_roundtrip_done}/${metrics.reload_roundtrip_total}`
  );
}

/**
 * Optional real Playwright launcher (Web via APP_URL or Electron via ELECTRON_APP_ENTRY).
 * Dynamically imports 'playwright' so --self-test runs with zero external packages.
 */
export async function launchAppSession(options = {}) {
  const playwright = await import('playwright');
  const electronEntry = options.electronEntry || process.env.ELECTRON_APP_ENTRY || '';
  if (electronEntry) {
    const app = await playwright._electron.launch({ args: [electronEntry] });
    const page = await app.firstWindow();
    return { page, close: () => app.close() };
  }
  const appUrl = options.appUrl || process.env.APP_URL || 'http://127.0.0.1:3000';
  const browser = await playwright.chromium.launch({ headless: options.headless ?? true });
  const context = await browser.newContext();
  const page = await context.newPage();
  await page.goto(appUrl, { waitUntil: 'networkidle' });
  return { page, close: () => browser.close() };
}

function createFakePage(initial = {}) {
  const listeners = new Map();
  const state = {
    url: initial.url || 'http://127.0.0.1:3000/',
    domText: initial.domText || 'ready',
    persistedItems: new Map(),
    volatileItems: new Map(),
  };
  return {
    state,
    on(event, fn) {
      if (!listeners.has(event)) listeners.set(event, new Set());
      listeners.get(event).add(fn);
    },
    off(event, fn) {
      listeners.get(event)?.delete(fn);
    },
    async emit(event, payload) {
      for (const fn of [...(listeners.get(event) || [])]) {
        await fn(payload);
      }
    },
    url() {
      return state.url;
    },
    async evaluate() {
      return `1:${state.domText}`;
    },
    async reload() {
      state.volatileItems.clear();
      state.domText = `reloaded:${[...state.persistedItems.keys()].join(',')}`;
    },
  };
}

export async function runSelfTest() {
  // Case 1: Mirror 1 catches silent dead button (dead_buttons === 1).
  {
    const metrics = createMirrorMetrics();
    const page = createFakePage();
    const deadLocator = { waitFor: async () => {}, click: async () => {} };
    await assert.rejects(
      () => clickWithEffectMirror(page, deadLocator, { label: 'dead-save-btn', effectTimeoutMs: 60, pollIntervalMs: 15, metrics }),
      /Mirror1:DeadButton/
    );
    assert.equal(metrics.dead_buttons, 1);
  }

  // Case 2: Mirror 2 catches console.error + HTTP 500 + RPC ok:false (=== 3), and ignores 204/304/empty 200.
  {
    const metrics = createMirrorMetrics();
    const page = createFakePage();
    const mirror = attachErrorMirror(page, { metrics });
    await page.emit('console', { type: () => 'error', text: () => 'Uncaught TypeError: boom' });
    await page.emit('response', { status: () => 500, url: () => 'http://127.0.0.1:3000/api/items', headers: () => ({}) });
    await page.emit('response', {
      status: () => 200,
      url: () => 'http://127.0.0.1:3000/api/delete',
      headers: () => ({ 'content-type': 'application/json' }),
      text: async () => JSON.stringify({ ok: false, error: 'missing_id' }),
    });
    await page.emit('response', { status: () => 204, url: () => 'http://127.0.0.1:3000/api/ping', headers: () => ({ 'content-type': 'application/json' }), text: async () => '' });
    await page.emit('response', { status: () => 304, url: () => 'http://127.0.0.1:3000/api/cache', headers: () => ({ 'content-type': 'application/json' }), text: async () => '' });
    await page.emit('response', { status: () => 200, url: () => 'http://127.0.0.1:3000/api/empty', headers: () => ({ 'content-type': 'application/json' }), text: async () => '' });
    mirror.detach();
    assert.equal(metrics.console_rpc_errors, 3);
  }

  // Case 3: Mirror 3 catches missing server ID and lost state after reload (0/2).
  {
    const metrics = createMirrorMetrics();
    const page = createFakePage();
    await assert.rejects(
      () =>
        verifyReloadPersistence(page, {
          label: 'create-missing-id',
          mutate: async () => {},
          readServerId: async () => '',
          verifyAfterReload: async () => true,
          metrics,
        }),
      /Mirror3:MissingServerId/
    );
    await assert.rejects(
      () =>
        verifyReloadPersistence(page, {
          label: 'create-volatile-only',
          mutate: async () => {
            page.state.volatileItems.set('tmp-1', true);
          },
          readServerId: async () => 'tmp-1',
          verifyAfterReload: async (id) => page.state.volatileItems.has(id),
          metrics,
        }),
      /Mirror3:ReloadLost/
    );
    assert.equal(metrics.reload_roundtrip_done, 0);
    assert.equal(metrics.reload_roundtrip_total, 2);
  }

  // Case 4: Positive end-to-end flow produces clean 3-field receipt and sha12 artifact.
  {
    const metrics = createMirrorMetrics();
    const page = createFakePage();
    const mirror = attachErrorMirror(page, { metrics });
    let lastServerId = '';
    const liveButton = {
      waitFor: async () => {},
      click: async () => {
        lastServerId = 'srv-101';
        page.state.persistedItems.set(lastServerId, 'ok');
        page.state.domText = 'saved:srv-101';
      },
    };
    await clickWithEffectMirror(page, liveButton, { label: 'save-record', effectTimeoutMs: 120, pollIntervalMs: 15, metrics });
    await verifyReloadPersistence(page, {
      label: 'save-record-persist',
      mutate: async () => {},
      readServerId: async () => lastServerId,
      verifyAfterReload: async (id) => page.state.persistedItems.has(id),
      metrics,
    });
    mirror.detach();
    assertReceiptClean(metrics);

    const tmpFile = path.join(os.tmpdir(), `gui_3mirror_selftest_${process.pid}.json`);
    try {
      const { receipt, sha12 } = await writeGuiReceipt(metrics, tmpFile);
      assert.match(sha12, /^[0-9a-f]{12}$/);
      assert.ok(receipt.startsWith('gui_3mirror_receipt: dead_buttons=0 | console_rpc_errors=0 | reload_roundtrip=1/1 | runner=playwright | artifact='));
      console.log(`SELF_TEST_PASS ${receipt}`);
    } finally {
      await fs.rm(tmpFile, { force: true });
    }
  }
}

const isMain = process.argv[1] && pathToFileURL(path.resolve(process.argv[1])).href === import.meta.url;
if (isMain) {
  if (process.argv.includes('--self-test')) {
    runSelfTest().catch((err) => {
      console.error(err);
      process.exit(1);
    });
  } else {
    console.log('Run with --self-test to verify mirrors, or import into your Playwright E2E suite.');
  }
}
