// 新建 CutBuddy 审片工程，只放一条合成好的整片（画面+声音同一文件）。由 005 cb5v.mjs 改：服务地址、默认工程从参数/health 取
// 用法：node cbnew.mjs <服务 http://127.0.0.1:43190> <成片.mp4> <工程记录.json> <标题> <素材名> <帧数@30>
import fs from 'node:fs'; import crypto from 'node:crypto';
const [S, FILE, OUT, TITLE, ANAME0, DS] = process.argv.slice(2); const D = Number(DS);
// 素材名必须带扩展名，否则服务端按类型拒收（MEDIA_TYPE_UNSUPPORTED），且在上传途中断开连接，node 只报 ECONNRESET（007 踩过）
const ANAME = /\.[A-Za-z0-9]+$/.test(ANAME0) ? ANAME0 : ANAME0 + (FILE.match(/\.[A-Za-z0-9]+$/) || [''])[0];
const rid = p => `${p}-${crypto.randomUUID().slice(0, 8)}`;
const H = { 'Content-Type': 'application/json', 'X-CutBuddy-Client': 'cutbuddy-mcp' };
async function j(m, u, b) { const r = await fetch(S + u, { method: m, headers: H, body: b ? JSON.stringify(b) : undefined }); const t = await r.text(); if (!r.ok) throw new Error(`${r.status} ${u} ${t.slice(0, 600)}`); return JSON.parse(t); }
const HP = (await j('GET', '/api/health')).project; const DEF = HP.id;
let P;
if (fs.existsSync(OUT)) P = JSON.parse(fs.readFileSync(OUT, 'utf8')).projectId;
else { const nw = await j('POST', '/api/project/new', { projectId: DEF, baseRevision: HP.revision, requestId: rid('new'), title: TITLE }); P = nw.project?.id || nw.id || nw.projectId; }
const rev = async () => (await j('GET', `/api/project?projectId=${P}`)).revision;
const up = await fetch(`${S}/api/assets/upload?name=${encodeURIComponent(ANAME)}&projectId=${P}&baseRevision=${await rev()}&requestId=${rid('up')}`, { method: 'POST', headers: { 'X-CutBuddy-Client': 'cutbuddy-mcp' }, body: fs.readFileSync(FILE) });
const ut = await up.text(); if (!up.ok) throw new Error('upload ' + ut.slice(0, 400)); const a0 = JSON.parse(ut); const a = a0.asset || a0; console.log('asset', a.id, a.duration, a.kind);
const cmds = [{ type: 'asset.add', asset: a },
  { type: 'track.add', track: { id: 'trk-v1-0', name: '整片（画面+声音合成，看这条）', engine: 'native', kind: 'visual', order: 0, hidden: false, muted: false, locked: false } },
  { type: 'clip.add', clip: { id: 'clip-v1-0', trackId: 'trk-v1-0', assetId: a.id, start: 0, in: 0, duration: D, enabled: true, opacity: 1, volume: 1, x: 0, y: 0, scale: 1 } },
  { type: 'project.update', patch: { title: TITLE, duration: D } }];
const env = { projectId: P, baseRevision: await rev(), requestId: rid('build'), commands: cmds };
await j('POST', '/api/plan', env); const cm = await j('POST', '/api/commands', env); const nr = cm.project?.revision ?? cm.revision;
const lan = await j('GET', '/api/lan/access').catch(() => ({}));
fs.writeFileSync(OUT, JSON.stringify({ projectId: P, title: TITLE, server: S, url: `${S}/?projectId=${P}`, lan: lan, revision: nr }, null, 1));
console.log('URL', `${S}/?projectId=${P}`, 'rev', nr, 'lan', JSON.stringify(lan));
