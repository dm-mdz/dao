import crypto from 'node:crypto';
import fs from 'node:fs';
import http from 'node:http';
import https from 'node:https';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import readline from 'node:readline';
import { execFileSync, spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const THIS_DIR = path.dirname(fileURLToPath(import.meta.url));
const ROOT_DIR = path.resolve(THIS_DIR, '..');
const PUBLIC_DIR = path.join(ROOT_DIR, 'public');
const MAX_PROXY_HTML_BYTES = 5 * 1024 * 1024;
const LAUNCH_COOLDOWN_MS = 5000;

process.stderr.on('error', () => {});

function parseArg(flag, fallback) {
  const idx = process.argv.indexOf(flag);
  if (idx >= 0 && idx + 1 < process.argv.length) return process.argv[idx + 1];
  return fallback;
}

const PORT = Number.parseInt(parseArg('--port', process.env.PORT || '8765'), 10) || 8765;
const PLUGIN_ID = process.env.BF_PLUGIN_ID || 'dao-bot';
let pluginNonce = process.env.BF_PLUGIN_NONCE || '';
const DAO_EXE = process.env.DAO_EXE || '';
const DAO_ROOT = process.env.DAO_ROOT || '';

const MIME_BY_EXT = {
  '.html': 'text/html; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.svg': 'image/svg+xml',
};

const EMBED_THEME_SCRIPT =
  `<script>(function(){window.addEventListener('message',function(ev){if(ev.source!==window.parent)return;var m=ev.data;if(m&&m.type==='bf:context:update'&&(m.theme==='dark'||m.theme==='light')){document.documentElement.dataset.theme=m.theme;}});if(window.parent&&window.parent!==window){window.parent.postMessage({type:'bf:plugin:ready',protocolVersion:1},'*');}})();</script>`;

function buildEmbedBootScript(proxyToken) {
  return `<script>(function(){try{sessionStorage.setItem('dao-token',${JSON.stringify(proxyToken)});}catch(_){}})();</script>`;
}

function killProcessTree(pid) {
  if (!pid || pid <= 0) return;
  try {
    if (process.platform === 'win32') {
      execFileSync('taskkill', ['/PID', String(pid), '/T', '/F'], {
        stdio: 'ignore',
        timeout: 2000,
        windowsHide: true,
      });
    } else {
      process.kill(pid, 'SIGTERM');
    }
  } catch {
    try {
      process.kill(pid);
    } catch {
      // ignore
    }
  }
}

function closeServerFast(server) {
  return new Promise((resolve) => {
    let settled = false;
    const done = () => {
      if (settled) return;
      settled = true;
      resolve();
    };
    const timer = setTimeout(done, 1500);
    timer.unref?.();
    try {
      server.close(() => {
        clearTimeout(timer);
        done();
      });
      server.closeAllConnections?.();
    } catch {
      clearTimeout(timer);
      done();
    }
  });
}

const VAR_RE = /\$\{([A-Za-z_][A-Za-z0-9_]*)\}/g;

function buildPathVars(daoRoot, host, localVars) {
  const raw = {};
  const varsFile =
    process.env.DAO_VARS_FILE ||
    (daoRoot ? path.join(daoRoot, 'ti', 'qi', 'private', 'config', `${host}.vars.json`) : '');
  if (varsFile && fs.existsSync(varsFile)) {
    try {
      const parsed = JSON.parse(fs.readFileSync(varsFile, 'utf8').replace(/^\uFEFF/, ''));
      const src = parsed && typeof parsed.vars === 'object' ? parsed.vars : parsed;
      if (src && typeof src === 'object') {
        for (const [k, v] of Object.entries(src)) {
          if (!k.startsWith('_')) raw[k] = String(v);
        }
      }
    } catch {
      // ignore invalid vars file
    }
  }
  if (localVars && typeof localVars === 'object') {
    for (const [k, v] of Object.entries(localVars)) {
      if (!k.startsWith('_')) raw[k] = String(v);
    }
  }
  for (const [k, v] of Object.entries(process.env)) {
    if (k.startsWith('DAO_VAR_') && k.length > 8 && v !== undefined) {
      raw[k.slice(8)] = String(v);
    }
  }
  const resolved = {};
  const resolveOne = (name, stack) => {
    if (Object.prototype.hasOwnProperty.call(resolved, name)) return resolved[name];
    if (!Object.prototype.hasOwnProperty.call(raw, name)) {
      throw new Error(`未定义的路径根变量: \${${name}}`);
    }
    if (stack.includes(name) || stack.length >= 8) {
      throw new Error(`路径变量循环引用或超过最大深度: ${[...stack, name].join(' -> ')}`);
    }
    const val = String(raw[name]).replace(VAR_RE, (_, ref) => resolveOne(ref, [...stack, name]));
    resolved[name] = val;
    return val;
  };
  for (const k of Object.keys(raw)) resolveOne(k, []);
  return resolved;
}

function expandConfigVars(obj, varsMap) {
  const expandStr = (text) => {
    let cur = text;
    for (let depth = 0; depth < 8; depth += 1) {
      if (!cur.includes('${')) return cur;
      let changed = false;
      cur = cur.replace(VAR_RE, (_, name) => {
        if (!Object.prototype.hasOwnProperty.call(varsMap, name)) {
          throw new Error(`未定义的路径根变量: \${${name}}`);
        }
        changed = true;
        return varsMap[name];
      });
      if (!changed) return cur;
    }
    return cur;
  };
  if (typeof obj === 'string') return expandStr(obj);
  if (Array.isArray(obj)) return obj.map((item) => expandConfigVars(item, varsMap));
  if (obj && typeof obj === 'object') {
    const out = {};
    for (const [k, v] of Object.entries(obj)) {
      if (k.startsWith('_') || k === '说明' || k === 'note') {
        out[k] = v;
        continue;
      }
      const nk = k.includes('${') ? expandStr(k) : k;
      out[nk] = expandConfigVars(v, varsMap);
    }
    return out;
  }
  return obj;
}

function loadMachineConfig(daoRoot = DAO_ROOT) {
  if (!daoRoot) return {};
  const host = (process.env.COMPUTERNAME || os.hostname()).trim().toUpperCase();
  const candidates = [
    process.env.DAO_PATHS || '',
    path.join(daoRoot, 'yong', 'video-flow', 'qi', 'private', 'config', `${host}.json`),
    path.join(daoRoot, 'src', 'yong', 'qi', 'private', 'config', `${host}.json`),
  ].filter(Boolean);
  for (const cfgPath of candidates) {
    try {
      if (fs.existsSync(cfgPath)) {
        const raw = JSON.parse(fs.readFileSync(cfgPath, 'utf8').replace(/^\uFEFF/, ''));
        const effectiveHost =
          typeof raw?.machine === 'string' && raw.machine.trim() && !raw.machine.trim().startsWith('<')
            ? raw.machine.trim().toUpperCase()
            : host;
        const varsMap = buildPathVars(daoRoot, effectiveHost, raw?.vars);
        return expandConfigVars(raw, varsMap);
      }
    } catch {
      // try next candidate
    }
  }
  return {};
}

function resolveVideoTools(cfg) {
  const svcs = cfg?.services || {};
  const paths = cfg?.paths || {};
  const brollUrl = svcs.broll_api?.['本机'] || svcs.broll_api?.['地址'] || 'http://127.0.0.1:43209';
  const cutbuddyUrl = svcs.cutbuddy_review?.['本机'] || svcs.cutbuddy_review?.['地址'] || 'http://127.0.0.1:43190';
  const ttsUrl = svcs.tts?.['本机'] || svcs.tts?.['地址'] || 'http://127.0.0.1:7860';
  const gpuPython = paths.gpu_python?.['值'] || process.env.DAO_GPU_PYTHON || '';
  const engineRoot =
    paths.engine_root?.['值'] ||
    process.env.DAO_ENGINE_ROOT ||
    (DAO_ROOT ? path.join(DAO_ROOT, 'yong', 'video-flow', 'qi', 'public', 'engine') : '');
  const cutbuddyCfg = paths.cutbuddy_review_config?.['值'] || process.env.DAO_CUTBUDDY_CONFIG || '';
  const ttsMgr = paths.tts_manager?.['值'] || process.env.DAO_TTS_MANAGER || '';
  const shijingDesktopExe = paths.shijing_desktop_exe?.['值'] || process.env.DAO_SHIJING_EXE || '';

  return {
    shijing: {
      id: 'shijing',
      name: '拾镜',
      desc: 'B-roll 语义检索与镜头库服务（broll-core，按需启动以节省显存）',
      url: brollUrl,
      launchCmd: gpuPython,
      launchArgs: ['-X', 'utf8', '-m', 'core.server', '--local-port', String(new URL(brollUrl).port || 43209)],
      launchCwd: engineRoot ? path.join(engineRoot, 'tools', 'broll') : '',
      desktopExe: shijingDesktopExe,
    },
    cutbuddy: {
      id: 'cutbuddy',
      name: 'CutBuddy',
      desc: '视频粗剪与交付审片台（cutbuddy_review 43190）',
      url: cutbuddyUrl,
      launchCmd: process.env.LOCALAPPDATA ? path.join(process.env.LOCALAPPDATA, 'Programs', 'CutBuddy', 'cutbuddy.exe') : '',
      launchArgs: cutbuddyCfg ? ['--config', cutbuddyCfg] : [],
      launchCwd: process.env.LOCALAPPDATA ? path.join(process.env.LOCALAPPDATA, 'Programs', 'CutBuddy') : '',
      desktopExe: process.env.LOCALAPPDATA ? path.join(process.env.LOCALAPPDATA, 'Programs', 'CutBuddy', 'cutbuddy.exe') : '',
    },
    tts: {
      id: 'tts',
      name: '配音',
      desc: 'IndexTTS2 本地语音合成服务（按需启动，用完及时释放显存）',
      url: ttsUrl,
      launchCmd: gpuPython,
      launchArgs: ttsMgr ? [path.join(ttsMgr, 'indextts_remote.py'), 'start'] : [],
      launchCwd: ttsMgr,
      desktopExe: '',
    },
  };
}

function buildWebCsp(videoTools) {
  const frameOrigins = new Set(['http://127.0.0.1:*', 'http://localhost:*']);
  for (const spec of Object.values(videoTools)) {
    try {
      frameOrigins.add(new URL(spec.url).origin);
    } catch {
      // ignore invalid URL
    }
  }
  return [
    "default-src 'self'",
    "script-src 'self'",
    "style-src 'self'",
    "img-src 'self' data: blob:",
    "connect-src 'self'",
    `frame-src 'self' ${[...frameOrigins].join(' ')}`,
    "object-src 'none'",
    "frame-ancestors botflow://app http://127.0.0.1:* http://localhost:*",
  ].join('; ');
}

function computeProof(challenge) {
  return crypto
    .createHmac('sha256', Buffer.from(pluginNonce, 'utf8'))
    .update(`${challenge}|${PLUGIN_ID}`, 'utf8')
    .digest('hex');
}

function isSameOriginRequest(req, expectedPort) {
  const secFetch = String(req?.headers?.['sec-fetch-site'] || '').toLowerCase();
  if (secFetch && secFetch !== 'same-origin' && secFetch !== 'none') return false;
  const origin = String(req?.headers?.origin || '');
  if (!origin) return true;
  return (
    origin === `http://127.0.0.1:${expectedPort}` ||
    origin === `http://localhost:${expectedPort}`
  );
}

function sendJson(res, statusCode, payload) {
  if (res.headersSent) return;
  res.writeHead(statusCode, {
    'Content-Type': 'application/json; charset=utf-8',
    'Cache-Control': 'no-store',
    'X-Content-Type-Options': 'nosniff',
  });
  res.end(JSON.stringify(payload));
}

function serveFileSafe(res, relPath, webCsp) {
  const normalized = path.normalize(relPath).replace(/^(\.\.(\/|\\|$))+/, '');
  const resolvedBase = path.resolve(PUBLIC_DIR);
  const fullPath = path.resolve(resolvedBase, normalized);
  const rel = path.relative(resolvedBase, fullPath);
  if (rel.startsWith('..') || path.isAbsolute(rel)) {
    sendJson(res, 403, { ok: false, error: 'FORBIDDEN' });
    return;
  }
  if (!fs.existsSync(fullPath) || !fs.statSync(fullPath).isFile()) {
    sendJson(res, 404, { ok: false, error: 'NOT_FOUND' });
    return;
  }
  const ext = path.extname(fullPath).toLowerCase();
  const headers = {
    'Content-Type': MIME_BY_EXT[ext] || 'application/octet-stream',
    'X-Content-Type-Options': 'nosniff',
    'Cache-Control': 'no-cache',
  };
  if (ext === '.html') headers['Content-Security-Policy'] = webCsp;
  res.writeHead(200, headers);
  fs.createReadStream(fullPath).pipe(res);
}

function findFreePort() {
  return new Promise((resolve, reject) => {
    const srv = net.createServer();
    srv.once('error', reject);
    srv.listen(0, '127.0.0.1', () => {
      const addr = srv.address();
      const p = addr && typeof addr === 'object' ? addr.port : 0;
      srv.close(() => resolve(p));
    });
  });
}

function listenOnEphemeral(server) {
  return new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', () => {
      const addr = server.address();
      resolve(addr && typeof addr === 'object' ? addr.port : 0);
    });
  });
}

function tokenFilePath(port) {
  const base =
    process.env.DAO_LOCAL_DIR ||
    (process.env.LOCALAPPDATA
      ? path.join(process.env.LOCALAPPDATA, 'dao')
      : path.join(os.homedir(), '.dao-local'));
  return path.join(base, `serve-${port}.json`);
}

function readUserToken(port) {
  try {
    const obj = JSON.parse(fs.readFileSync(tokenFilePath(port), 'utf8'));
    return typeof obj['用户'] === 'string' ? obj['用户'] : '';
  } catch {
    return '';
  }
}

function probeHttpUrl(targetUrl, timeoutMs = 1000) {
  return new Promise((resolve) => {
    try {
      const u = new URL(targetUrl);
      const client = u.protocol === 'https:' ? https : http;
      const req = client.request(
        {
          host: u.hostname,
          port: Number(u.port) || (u.protocol === 'https:' ? 443 : 80),
          path: u.pathname || '/',
          method: 'GET',
          timeout: timeoutMs,
          rejectUnauthorized: false,
        },
        (res) => {
          res.resume();
          resolve(res.statusCode >= 200 && res.statusCode < 400);
        },
      );
      req.on('error', () => resolve(false));
      req.on('timeout', () => {
        req.destroy();
        resolve(false);
      });
      req.end();
    } catch {
      resolve(false);
    }
  });
}

async function waitForDaoReady(port, child, timeoutMs = 8000) {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    if (!child || child.exitCode !== null) return '';
    const tok = readUserToken(port);
    if (tok) {
      const ok = await probeHttpUrl(`http://127.0.0.1:${port}/`, 800);
      if (ok) return tok;
    }
    await new Promise((r) => setTimeout(r, 150));
  }
  return '';
}

async function main() {
  const machineCfg = loadMachineConfig();
  const videoTools = resolveVideoTools(machineCfg);
  const webCsp = buildWebCsp(videoTools);
  const launchCooldowns = new Map();

  let daoChild = null;
  let daoAlive = false;
  let userToken = '';
  let innerPort = 0;
  const proxyToken = crypto.randomBytes(24).toString('hex');
  const embedBootScript = buildEmbedBootScript(proxyToken);

  if (fs.existsSync(DAO_EXE) && fs.existsSync(DAO_ROOT)) {
    innerPort = await findFreePort();
    try {
      fs.rmSync(tokenFilePath(innerPort), { force: true });
    } catch {
      // ignore
    }
    const isV5VideoFlow =
      fs.existsSync(path.join(DAO_ROOT, 'ti')) &&
      fs.existsSync(path.join(DAO_ROOT, 'yong', 'video-flow'));
    const daoArgs = isV5VideoFlow
      ? ['--root', DAO_ROOT, '--flow', 'video-flow', 'serve', '--port', String(innerPort)]
      : ['--root', DAO_ROOT, 'serve', '--port', String(innerPort)];
    const daoEnv = isV5VideoFlow
      ? { ...process.env, DAO_ROOT, DAO_FLOW: 'video-flow' }
      : { ...process.env, DAO_ROOT };
    daoChild = spawn(DAO_EXE, daoArgs, {
      cwd: DAO_ROOT,
      env: daoEnv,
      stdio: ['ignore', 'pipe', 'pipe'],
      windowsHide: true,
    });
    daoAlive = true;
    daoChild.on('error', (err) => {
      daoAlive = false;
      process.stderr.write(`[dao-bot] dao.exe spawn error: ${err.message}\n`);
    });
    daoChild.on('exit', (code) => {
      daoAlive = false;
      process.stderr.write(`[dao-bot] dao serve exited (${code ?? 'signal'})\n`);
    });
    daoChild.stdout?.on('data', (d) => process.stderr.write(`[dao] ${d}`));
    daoChild.stderr?.on('data', (d) => process.stderr.write(`[dao] ${d}`));
    userToken = await waitForDaoReady(innerPort, daoChild);
    if (!userToken) daoAlive = false;
  }

  let daoProxyPort = 0;
  const daoProxyServer = http.createServer((req, res) => {
    const rawUrl = req.url || '/';
    const parsed = new URL(rawUrl, 'http://127.0.0.1');
    if (!userToken && daoAlive && innerPort) userToken = readUserToken(innerPort);

    if (req.method === 'GET' && parsed.pathname === '/') {
      const qs = new URLSearchParams(parsed.search);
      if (!qs.has('embed')) qs.set('embed', '1');
      if (!qs.has('theme')) qs.set('theme', 'dark');
      const targetPath = `/?${qs.toString()}`;
      const proxyReq = http.request(
        {
          host: '127.0.0.1',
          port: innerPort,
          path: targetPath,
          method: 'GET',
          headers: { Host: `127.0.0.1:${innerPort}`, 'Accept-Encoding': 'identity' },
        },
        (proxyRes) => {
          const chunks = [];
          let total = 0;
          proxyRes.on('data', (c) => {
            total += c.length;
            if (total > MAX_PROXY_HTML_BYTES) {
              proxyReq.destroy();
              if (!res.headersSent) {
                res.writeHead(502, { 'Content-Type': 'text/plain; charset=utf-8' });
                res.end('dao response exceeded size limit');
              }
              return;
            }
            chunks.push(c);
          });
          proxyRes.on('error', () => {
            if (!res.headersSent) {
              res.writeHead(502, { 'Content-Type': 'text/plain; charset=utf-8' });
              res.end('dao upstream read error');
            }
          });
          proxyRes.on('end', () => {
            if (res.headersSent) return;
            let html = Buffer.concat(chunks).toString('utf8');
            html = html.replace('<head>', `<head>${embedBootScript}`);
            html = html.replace('</body>', `${EMBED_THEME_SCRIPT}</body>`);
            res.writeHead(proxyRes.statusCode || 200, {
              'Content-Type': 'text/html; charset=utf-8',
              'Cache-Control': 'no-store',
              'Content-Security-Policy': "frame-ancestors 'self' botflow://app http://127.0.0.1:* http://localhost:*",
            });
            res.end(html);
          });
        },
      );
      res.on('close', () => proxyReq.destroy());
      proxyReq.on('error', (err) => {
        if (!res.headersSent) {
          res.writeHead(502, { 'Content-Type': 'text/plain; charset=utf-8' });
          res.end(`dao-bot bridge error: ${err.message}`);
        }
      });
      proxyReq.end();
      return;
    }

    if (parsed.pathname.startsWith('/api/')) {
      const clientTok = String(req.headers['x-dao-token'] || '');
      if (!isSameOriginRequest(req, daoProxyPort) || clientTok !== proxyToken) {
        sendJson(res, 403, { ok: false, error: 'FORBIDDEN_PROXY_ORIGIN' });
        return;
      }
    }

    const fwdHeaders = { ...req.headers, host: `127.0.0.1:${innerPort}` };
    if (parsed.pathname.startsWith('/api/') && userToken) {
      fwdHeaders['x-dao-token'] = userToken;
    } else {
      delete fwdHeaders['x-dao-token'];
    }
    const proxyReq = http.request(
      {
        host: '127.0.0.1',
        port: innerPort,
        path: rawUrl,
        method: req.method,
        headers: fwdHeaders,
      },
      (proxyRes) => {
        const cleanHeaders = { ...proxyRes.headers };
        delete cleanHeaders['access-control-allow-origin'];
        if (!res.headersSent) {
          res.writeHead(proxyRes.statusCode || 500, cleanHeaders);
        }
        proxyRes.pipe(res);
      },
    );
    res.on('close', () => proxyReq.destroy());
    proxyReq.on('error', (err) => {
      if (!res.headersSent) {
        sendJson(res, 502, { ok: false, error: err.message });
      }
    });
    req.pipe(proxyReq);
  });

  daoProxyPort = await listenOnEphemeral(daoProxyServer);

  const server = http.createServer(async (req, res) => {
    const rawUrl = req.url || '/';
    const parsed = new URL(rawUrl, `http://127.0.0.1:${PORT}`);
    const method = req.method || 'GET';
    const pathname = parsed.pathname;

    if (method === 'GET' && pathname === '/api/health') {
      const challenge = String(req.headers['x-bf-challenge'] || '');
      sendJson(res, 200, {
        ok: true,
        pluginId: PLUGIN_ID,
        ...(challenge && pluginNonce ? { proof: computeProof(challenge) } : {}),
      });
      return;
    }

    if (method === 'GET' && pathname === '/api/hub/config') {
      if (!isSameOriginRequest(req, PORT)) {
        sendJson(res, 403, { ok: false, error: 'FORBIDDEN_ORIGIN' });
        return;
      }
      const [shijingUp, cutbuddyUp, ttsUp] = await Promise.all([
        probeHttpUrl(videoTools.shijing.url, 600),
        probeHttpUrl(videoTools.cutbuddy.url, 600),
        probeHttpUrl(videoTools.tts.url, 600),
      ]);
      sendJson(res, 200, {
        ok: true,
        pluginId: PLUGIN_ID,
        services: {
          daoCards: {
            ready: Boolean(daoAlive && userToken),
            url: `http://127.0.0.1:${daoProxyPort}/?embed=1`,
            origin: `http://127.0.0.1:${daoProxyPort}`,
          },
          shijing: {
            ready: shijingUp,
            name: videoTools.shijing.name,
            desc: videoTools.shijing.desc,
            url: videoTools.shijing.url,
            origin: new URL(videoTools.shijing.url).origin,
            canLaunch: fs.existsSync(videoTools.shijing.launchCmd),
            hasDesktopApp: fs.existsSync(videoTools.shijing.desktopExe),
          },
          cutbuddy: {
            ready: cutbuddyUp,
            name: videoTools.cutbuddy.name,
            desc: videoTools.cutbuddy.desc,
            url: videoTools.cutbuddy.url,
            origin: new URL(videoTools.cutbuddy.url).origin,
            canLaunch: fs.existsSync(videoTools.cutbuddy.launchCmd),
            hasDesktopApp: fs.existsSync(videoTools.cutbuddy.desktopExe),
          },
          tts: {
            ready: ttsUp,
            name: videoTools.tts.name,
            desc: videoTools.tts.desc,
            url: videoTools.tts.url,
            origin: new URL(videoTools.tts.url).origin,
            canLaunch: fs.existsSync(videoTools.tts.launchCmd),
            hasDesktopApp: false,
          },
        },
      });
      return;
    }

    const launchMatch = pathname.match(/^\/api\/tools\/(shijing|cutbuddy|tts)\/(launch|desktop)$/);
    if (method === 'POST' && launchMatch) {
      const ct = String(req.headers['content-type'] || '').toLowerCase();
      if (!isSameOriginRequest(req, PORT) || !ct.includes('application/json')) {
        sendJson(res, 403, { ok: false, error: 'FORBIDDEN_ORIGIN' });
        return;
      }
      const toolKey = launchMatch[1];
      const mode = launchMatch[2];
      const spec = videoTools[toolKey];
      const now = Date.now();
      const lastLaunch = launchCooldowns.get(toolKey) || 0;
      if (now - lastLaunch < LAUNCH_COOLDOWN_MS) {
        sendJson(res, 429, { ok: false, error: 'LAUNCH_COOLDOWN', message: '正在启动中，请稍候再试' });
        return;
      }
      if (mode !== 'desktop' && (await probeHttpUrl(spec.url, 500))) {
        sendJson(res, 200, { ok: true, launched: false, alreadyRunning: true });
        return;
      }
      const exe = mode === 'desktop' && spec.desktopExe ? spec.desktopExe : spec.launchCmd;
      const args = mode === 'desktop' && toolKey === 'shijing' ? [] : spec.launchArgs;
      if (!exe || !fs.existsSync(exe)) {
        sendJson(res, 404, { ok: false, error: 'NOT_FOUND', message: `未找到启动程序：${exe}` });
        return;
      }
      launchCooldowns.set(toolKey, now);
      try {
        const proc = spawn(exe, args, {
          cwd: fs.existsSync(spec.launchCwd) ? spec.launchCwd : undefined,
          detached: true,
          stdio: 'ignore',
          windowsHide: mode !== 'desktop',
        });
        proc.on('error', (err) => {
          process.stderr.write(`[dao-bot] launch ${toolKey} error: ${err.message}\n`);
        });
        proc.unref();
        sendJson(res, 200, { ok: true, launched: true, pid: proc.pid });
      } catch (err) {
        sendJson(res, 500, { ok: false, error: 'LAUNCH_FAILED', message: err.message });
      }
      return;
    }

    if (method === 'GET' && (pathname === '/' || pathname === '/index.html')) {
      serveFileSafe(res, 'index.html', webCsp);
      return;
    }

    if (method === 'GET' && (pathname === '/styles.css' || pathname === '/app.js')) {
      serveFileSafe(res, pathname.slice(1), webCsp);
      return;
    }

    sendJson(res, 404, { ok: false, error: 'NOT_FOUND' });
  });

  let shuttingDown = false;
  const shutdown = () => {
    if (shuttingDown) return;
    shuttingDown = true;
    daoAlive = false;
    if (daoChild?.pid) killProcessTree(daoChild.pid);
    void Promise.allSettled([closeServerFast(server), closeServerFast(daoProxyServer)]).finally(() =>
      process.exit(0),
    );
  };
  process.on('SIGTERM', shutdown);
  process.on('SIGINT', shutdown);

  if (!process.stdin.isTTY) {
    const rl = readline.createInterface({ input: process.stdin });
    rl.on('line', (line) => {
      try {
        const msg = JSON.parse(line.trim());
        if (msg?.type === 'bf:host:init' && typeof msg.nonce === 'string' && msg.nonce) {
          pluginNonce = msg.nonce;
        }
      } catch {
        // ignore
      }
    });
    process.stdin.on('end', shutdown);
    process.stdin.on('close', shutdown);
  }

  server.listen(PORT, '127.0.0.1', () => {
    process.stderr.write(
      `[dao-bot] video-flow hub listening on http://127.0.0.1:${PORT} (dao:${innerPort} proxy:${daoProxyPort})\n`,
    );
  });
}

export { buildPathVars, expandConfigVars, loadMachineConfig, resolveVideoTools };

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  void main();
}
