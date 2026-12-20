// 往 CutBuddy 工程发一批命令（评审问题、回复、结论等）。用法：node cbcmd.mjs <服务> <projectId> <commands.json>
import fs from 'node:fs'; import crypto from 'node:crypto';
const [S, P, F] = process.argv.slice(2);
const H = { 'Content-Type': 'application/json', 'X-CutBuddy-Client': 'cutbuddy-mcp' };
async function j(m, u, b) { const r = await fetch(S + u, { method: m, headers: H, body: b ? JSON.stringify(b) : undefined }); const t = await r.text(); if (!r.ok) throw new Error(`${r.status} ${u} ${t.slice(0, 600)}`); return JSON.parse(t); }
const cmds = JSON.parse(fs.readFileSync(F, 'utf8'));
const rev = (await j('GET', `/api/project?projectId=${P}`)).revision;
const env = { projectId: P, baseRevision: rev, requestId: `cmd-${crypto.randomUUID().slice(0, 8)}`, commands: cmds };
await j('POST', '/api/plan', env); const r = await j('POST', '/api/commands', env);
console.log('ok rev', r.project?.revision ?? r.revision, 'issues', (r.project?.issues || []).length);
