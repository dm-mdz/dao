<script lang="ts">
  import { app, refreshJobs } from '../lib/state.svelte';
  import { post, n } from '../lib/api';
  import Swimlane from '../lib/Swimlane.svelte';

  let minutes = $state(8); let err = $state('');
  const J = $derived(app.jobs);
  const D = $derived(app.jobs?.download); const S = $derived(app.settings);
  let saved = $state('');
  async function saveDl(patch: any) {
    err = ''; saved = '';
    try { app.settings = await post('/api/settings', patch); saved = '已生效'; setTimeout(() => (saved = ''), 1500); } catch (e: any) { err = e.message; }
  }

  const active = $derived(J?.jobs?.find((j: any) => j.id === J.active) || J?.jobs?.findLast?.((j: any) => ['paused', 'queued'].includes(j.status)));
  const STATUS: Record<string, [string, string]> = { running: ['运行中', 'ok'], pausing: ['暂停中（下载已停，在建这集做完）…', 'warn'], paused: ['已暂停', 'warn'],
    queued: ['排队中', 'dim'], stopping: ['停止中…', 'warn'], stopped: ['已停止', 'dim'], done: ['已完成', 'ok'], error: ['出错', 'bad'] };
  async function act(job: any, a: string) {
    err = '';
    try { app.jobs = await post(`/api/jobs/${job.id}/${a}`); } catch (e: any) { err = e.message; }
  }
  const pct = (j: any) => (j.total ? ((j.done + j.skipped + j.failed) / j.total) * 100 : 0);
  const elapsedH = (j: any) => (j.started ? ((Date.now() / 1000 - j.started) / 3600) : 0);
  const eta = (j: any) => {
    const doneN = j.done + j.skipped + j.failed; const h = elapsedH(j);
    if (!doneN || !h) return '—';
    const left = ((j.total - doneN) / doneN) * h; return left < 1 ? `≈ ${Math.round(left * 60)} 分` : `≈ ${left.toFixed(1)} h`;
  };
  const stageNow = $derived.by(() => {
    const out: Record<string, any> = {};
    for (const s of (J?.lanes?.spans || [])) { const cur = out[s.lane]; if (!cur || s.t0 > cur.t0) out[s.lane] = s; }
    return out;
  });
</script>

<div class="page">
  <div class="head">
    <h1>建库任务</h1>
    {#if active}<span class="st {STATUS[active.status]?.[1]}">{STATUS[active.status]?.[0]}</span>{/if}
    <div class="btns">
      <a class="btn" href="#/sources">＋ 添加来源</a>
      {#if active}
        {#if active.status === 'running'}<button class="btn primary" onclick={() => act(active, 'pause')} title="下载几秒内停；正在建库的这集做完后停">暂停</button>
        {:else if ['paused', 'stopped', 'queued'].includes(active.status)}<button class="btn primary" onclick={() => act(active, 'resume')} disabled={active.status === 'queued'}>继续</button>{/if}
        {#if ['running', 'paused', 'queued', 'pausing'].includes(active.status)}<button class="btn danger" onclick={() => act(active, 'stop')}>停止</button>{/if}
      {/if}
    </div>
  </div>
  {#if err}<p class="err">{err}</p>{/if}

  {#if J?.blockers?.length || active?.pause_reason}
    <div class="notice" role="status">
      <svg aria-hidden="true" width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="#F0A040" stroke-width="2" stroke-linecap="round"><path d="M12 3l9 16H3z"/><path d="M12 10v4M12 17v.5"/></svg>
      <span>{active?.pause_reason || `检测到 ${J.blockers.join('、')} 已打开：当前这集做完后自动暂停，关掉后自动继续。`}</span>
    </div>
  {/if}

  {#if active}
    <div class="card job">
      <div class="title"><b>{active.name}</b><span class="muted">{active.kind === 'netdisk' ? '<netdisk_material_dir>' : active.folder} · 原方法（每 0.5 秒一帧、逐镜字幕识别）</span></div>
      <div class="bar big"><div style="width:{pct(active)}%"></div></div>
      <div class="stats">
        <div><span class="k">视频</span><span class="v mono">{n(active.done)} / {n(active.total ?? 0)}</span><span class="s">已入库 / 总数</span></div>
        <div><span class="k">跳过 · 待处理</span><span class="v mono">{active.skipped} · {active.failed}</span><span class="s">库里已有 · 入库检查</span></div>
        <div><span class="k">体量</span><span class="v mono">{((active.bytes_done || 0) / 1e9).toFixed(0)} / {active.total_gb ?? '—'} GB</span><span class="s">已建 / 总量</span></div>
        <div><span class="k">下载速度</span><span class="v mono">{D?.active ? `${D.mbps} Mbps` : '—'}</span>
          <span class="s">{D?.active ? `${D.MBps} MB/s · ${D.name} ${D.size ? Math.min(100, Math.round((D.got / D.size) * 100)) : 0}%` : '没在下载'}</span></div>
        <div><span class="k">工作进程</span><span class="v mono">{J.worker.running ? (J.worker.ready ? '在跑' : '加载模型') : '已退出'}</span><span class="s">退出 = 显存已还</span></div>
        <div><span class="k">预计剩余</span><span class="v mono">{eta(active)}</span><span class="s">已运行 {elapsedH(active).toFixed(1)} h</span></div>
      </div>
      {#if active.kind === 'netdisk' && S}
        <div class="dl">
          <span class="muted">网盘下载限速</span>
          <input class="field num mono" type="number" min="0" max="10000" step="10" value={S.dl_limit_mbps} aria-label="下载限速 Mbps"
                 onchange={(e) => saveDl({ dl_limit_mbps: Number((e.target as HTMLInputElement).value) })} />
          <span class="muted">Mbps（0 = 不限速）</span>
          <span class="muted gap">每个文件连接数</span>
          <input class="field num mono" type="number" min="1" max="16" value={S.dl_conns} aria-label="下载连接数"
                 onchange={(e) => saveDl({ dl_conns: Number((e.target as HTMLInputElement).value) })} />
          <span class="okc small">{saved}</span>
          <span class="dim small">限速改了立即生效；连接数从下一集起生效。Mbps 和宽带“多少兆”同单位，建议留出三成给家里其他设备。</span>
        </div>
      {/if}
    </div>
  {:else}
    <div class="card"><p class="muted">还没有建库任务。到“素材来源”选网盘分类或本地文件夹开始。</p></div>
  {/if}

  <div class="card">
    <div class="title">
      <h2>流水线 · 最近 {minutes} 分钟</h2>
      <span class="muted small">每条色块 = 一集在这道工序上的时间；同一时刻上下几道工序在处理不同的集，就是错位并发</span>
      <span class="right">
        {#each [8, 15, 30] as m}<button class="chip" class:on={minutes === m} onclick={() => (minutes = m)}>{m} 分</button>{/each}
      </span>
    </div>
    {#if J?.lanes?.bottleneck}<p class="neck">瓶颈：{J.lanes.bottleneck}（忙 {Math.round((J.lanes.lanes.find((l: any) => l.name === J.lanes.bottleneck)?.busy || 0) * 100)}%）</p>{/if}
    {#if J?.lanes}<Swimlane lanes={J.lanes} {minutes} />{/if}
    <div class="stages">
      {#each (J?.lanes?.lanes || []) as l}
        {@const s = stageNow[l.name]}
        <div class="stage" class:hot={l.name === J.lanes.bottleneck} class:gpu={l.dev.includes('显卡')}>
          <div class="sh"><b>{l.name}</b><span class="mono">{l.dev}</span></div>
          <span class="now">{s ? s.label : '—'}</span>
          <span class="dim small mono">{s ? (s.t1 ? `${s.state === 'fail' ? '失败' : '完成'} · ${(s.t1 - s.t0).toFixed(1)} s` : '进行中') : ''}</span>
        </div>
      {/each}
    </div>
  </div>

  <div class="two">
    <div class="card">
      <h2>入库检查 · 待处理</h2>
      {#if J?.checks?.filter((c: any) => c.status === 'open').length}
        <a class="line bad" href="#/checks"><span class="mono">{J.checks.filter((c: any) => c.status === 'open').length} 集</span><span>没通过入库检查，缓存保留 → 去处理</span></a>
      {:else}<p class="line"><span class="mono okc">0</span><span>没有待处理的。每集写完都核对记录、向量、缩略图、覆盖率和镜头密度。</span></p>{/if}
    </div>
    <div class="card">
      <h2>磁盘</h2>
      {#if app.res}
        <div class="kv"><span class="muted">本机缓存</span><span class="mono">{app.res.cache.used_gb} / {app.res.cache.limit_gb} GB</span></div>
        <div class="bar"><div style="width:{Math.min(100, (app.res.cache.used_gb / app.res.cache.limit_gb) * 100)}%;background:var(--disk)"></div></div>
        <div class="kv"><span class="muted">剩余空间</span><span class="mono">{app.res.disk.free_gb} GB</span></div>
        <span class="dim small">每集确认入库后删本地缓存；本地文件夹的原片不删</span>
      {/if}
    </div>
  </div>

  {#if J?.jobs?.length > 1}
    <div class="card">
      <h2>全部任务</h2>
      <table>
        <tbody>
        {#each J.jobs as j}
          <tr><td>{j.name}</td><td class="{STATUS[j.status]?.[1]}">{STATUS[j.status]?.[0]}</td><td class="mono">{j.done}/{j.total ?? '—'}</td>
            <td class="r">{#if ['paused', 'stopped', 'done'].includes(j.status)}<button class="btn sm ghost" onclick={() => act(j, 'resume')}>继续</button>{/if}
              {#if !['running', 'pausing', 'stopping'].includes(j.status)}<button class="btn sm ghost" onclick={() => act(j, 'delete')}>删除记录</button>{/if}</td></tr>
        {/each}
        </tbody>
      </table>
    </div>
  {/if}
</div>

<style>
  .page { padding: 22px 26px; display: flex; flex-direction: column; gap: 18px; }
  .head { display: flex; flex-wrap: wrap; align-items: center; gap: 12px; } .btns { margin-left: auto; display: flex; gap: 8px; }
  a.btn { display: inline-flex; align-items: center; text-decoration: none; }
  .st { padding: 4px 10px; border-radius: 12px; font-size: 12px; background: var(--panel); }
  .ok { color: #8FDDAE; } .st.ok { background: var(--ok-bg); } .warn { color: var(--accent); } .st.warn { background: var(--accent-bg); } .bad { color: var(--coral); } .dim { color: var(--dim); }
  .notice { display: flex; align-items: center; gap: 12px; padding: 12px 16px; border-radius: 10px; background: var(--accent-bg); border: 1px solid var(--accent-line); color: var(--accent-soft); }
  .job { display: flex; flex-direction: column; gap: 16px; }
  .title { display: flex; flex-wrap: wrap; align-items: baseline; gap: 10px; } .title b { font-size: 17px; } .right { margin-left: auto; display: flex; gap: 6px; }
  .bar.big { height: 10px; border-radius: 5px; }
  .stats { display: grid; grid-template-columns: repeat(auto-fit, minmax(150px, 1fr)); gap: 12px; }
  .stats div { display: flex; flex-direction: column; gap: 3px; } .k { font-size: 12px; color: var(--dim); } .v { font-size: 20px; font-weight: 600; } .s { font-size: 12px; color: var(--muted); }
  .card { display: flex; flex-direction: column; gap: 12px; } .small { font-size: 12px; }
  .dl { display: flex; flex-wrap: wrap; align-items: center; gap: 8px 10px; font-size: 13px; padding-top: 12px; border-top: 1px solid var(--line); }
  .dl .num { width: 90px; } .dl .gap { margin-left: 12px; } .dl .dim { flex-basis: 100%; }
  .neck { margin: 0; font-size: 12px; color: var(--hot); }
  .stages { display: grid; grid-template-columns: repeat(auto-fit, minmax(130px, 1fr)); gap: 8px; }
  .stage { padding: 10px 12px; border-radius: 10px; background: var(--panel); border: 1px solid var(--line); display: flex; flex-direction: column; gap: 4px; min-width: 0; }
  .stage.gpu { background: var(--gpu-bg); border-color: var(--gpu-line); } .stage.hot { background: #2A1B17; border-color: #B8664F; }
  .sh { display: flex; justify-content: space-between; align-items: baseline; font-size: 13px; } .sh span { font-size: 11px; color: var(--muted); }
  .stage.gpu .sh span { color: var(--gpu); } .stage.hot .sh span { color: var(--hot); }
  .now { font-size: 12px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .two { display: flex; flex-wrap: wrap; gap: 16px; } .two > .card { flex: 1 1 320px; }
  .line { display: flex; align-items: center; gap: 10px; padding: 10px 12px; border-radius: 8px; background: var(--well); margin: 0; font-size: 13px; color: var(--fg2); text-decoration: none; }
  .line.bad { background: var(--bad-bg); border: 1px solid var(--bad-line); } .line.bad .mono { color: var(--bad-fg); } .okc { color: #8FDDAE; }
  .kv { display: flex; justify-content: space-between; font-size: 13px; }
  table { width: 100%; border-collapse: collapse; font-size: 13px; } td { padding: 8px 6px; border-top: 1px solid var(--line); } .r { text-align: right; }
  .err { color: var(--coral); margin: 0; }
</style>
