// 原地换片：上传新成片 → asset.add → 原片段换素材、改时长 → 改标题。用法：node cbswap.mjs <服务> <projectId> <成片.mp4> <素材名.mp4> <帧数@30> <新标题> [clipId]
import fs from 'node:fs'; import crypto from 'node:crypto';
const [S, P, FILE, ANAME, DS, TITLE, CID = 'clip-v1-0'] = process.argv.slice(2); const D = Number(DS);
const rid = p => `${p}-${crypto.randomUUID().slice(0, 8)}`;
const H = { 'Content-Type': 'application/json', 'X-CutBuddy-Client': 'cutbuddy-mcp' };
async function j(m, u, b) { const r = await fetch(S + u, { method: m, headers: H, body: b ? JSON.stringify(b) : undefined }); const t = await r.text(); if (!r.ok) throw new Error(`${r.status} ${u} ${t.slice(0, 600)}`); return JSON.parse(t); }
const rev = async () => (await j('GET', `/api/project?projectId=${P}`)).revision;
const up = await fetch(`${S}/api/assets/upload?name=${encodeURIComponent(ANAME)}&projectId=${P}&baseRevision=${await rev()}&requestId=${rid('up')}`, { method: 'POST', headers: { 'X-CutBuddy-Client': 'cutbuddy-mcp' }, body: fs.readFileSync(FILE) });
const ut = await up.text(); if (!up.ok) throw new Error('upload ' + ut.slice(0, 400)); const a0 = JSON.parse(ut); const a = a0.asset || a0; console.log('asset', a.id, a.duration);
const cmds = [{ type: 'asset.add', asset: a }, { type: 'clip.update', id: CID, patch: { assetId: a.id, duration: D, in: 0 } }, { type: 'project.update', patch: { title: TITLE, duration: D } }];
const env = { projectId: P, baseRevision: await rev(), requestId: rid('swap'), commands: cmds };
await j('POST', '/api/plan', env); const cm = await j('POST', '/api/commands', env);
console.log('ok rev', cm.project?.revision ?? cm.revision);
