<script lang="ts">
  import { app, refreshJobs } from '../lib/state.svelte';
  import { get, post, thumb } from '../lib/api';
  let note = $state<Record<string, string>>({}); let series = $state(''); let spot = $state<any>(null); let err = $state('');
  const open = $derived((app.jobs?.checks || []).filter((c: any) => c.status === 'open' || c.status === 'retry'));
  const done = $derived((app.jobs?.checks || []).filter((c: any) => c.status === 'dismissed'));
  async function act(c: any, a: string) {
    err = '';
    try { app.jobs = await post(`/api/jobs/checks/${encodeURIComponent(c.item)}/${a}`, { note: note[c.item] || '' }); } catch (e: any) { err = e.message; }
  }
  async function loadSpot() { if (!series) return; try { spot = await get(`/api/spot?series=${encodeURIComponent(series)}&n=24`); } catch (e: any) { err = e.message; } }
  const when = (t: number) => new Date(t * 1000).toLocaleString('zh-CN', { hour12: false });
</script>

<div class="page">
  <h1>入库检查</h1>
  <p class="muted">每集写库后自动核对：库里有记录、镜头数和向量对得上、缩略图齐、镜头覆盖时长 ≥ 90%（防半截入库）、镜头密度在 1–60 个/分钟。没通过的不删缓存，列在这里。</p>
  {#if err}<p class="err">{err}</p>{/if}
  <div class="card">
    <h2>待处理 · {open.length}</h2>
    {#each open as c (c.item)}
      <div class="item">
        <div class="col"><b>{c.name}</b><span class="why">{c.why}</span><span class="dim small">{c.meta?.series || ''} · {when(c.time)}{c.status === 'retry' ? ' · 已排进重试（任务下次开始时重跑）' : ''}</span></div>
        <input class="field" placeholder="忽略的理由（可空）" bind:value={note[c.item]} aria-label="忽略理由" />
        <button class="btn sm" onclick={() => act(c, 'retry')} disabled={c.status === 'retry'}>重试</button>
        <button class="btn sm ghost" onclick={() => act(c, 'dismiss')}>忽略</button>
      </div>
    {:else}<p class="dim">没有待处理的。</p>{/each}
  </div>
  {#if done.length}
    <div class="card"><h2>已忽略 · {done.length}</h2>
      {#each done as c}<p class="small"><b>{c.name}</b> <span class="dim">{c.why}</span>{c.note ? ` · 理由：${c.note}` : ''}</p>{/each}
    </div>
  {/if}
  <div class="card">
    <h2>按系列抽查</h2>
    <p class="muted small">随机抽 24 个镜头看切得对不对、字幕/台标标得准不准。</p>
    <div class="row">
      <select class="field" bind:value={series} onchange={loadSpot} aria-label="系列">
        <option value="">选一个系列</option>
        {#each (app.meta?.library.series || []) as s}<option>{s}</option>{/each}
      </select>
      <button class="btn sm" onclick={loadSpot} disabled={!series}>换一批</button>
    </div>
    {#if spot}
      <div class="grid">
        {#each spot.items as s}
          <figure><img loading="lazy" alt="" src={thumb(s.md5, s.thumbs[Math.floor(s.thumbs.length / 2)])} />
            <figcaption class="small">{s.title} #{s.idx} · {s.dur}s · {s.type}{s.sub ? ' · 字幕' : ''}</figcaption></figure>
        {/each}
      </div>
    {/if}
  </div>
</div>

<style>
  .page { padding: 22px 26px; display: flex; flex-direction: column; gap: 16px; } p { margin: 0; } .small { font-size: 12px; } .err { color: var(--coral); }
  .card { display: flex; flex-direction: column; gap: 10px; }
  .item { display: flex; gap: 10px; align-items: center; padding: 10px 12px; border-radius: 8px; background: var(--bad-bg); border: 1px solid var(--bad-line); flex-wrap: wrap; }
  .col { flex: 1 1 300px; display: flex; flex-direction: column; gap: 2px; } .why { color: var(--bad-fg); font-size: 13px; }
  .row { display: flex; gap: 10px; align-items: center; }
  .grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(180px, 1fr)); gap: 10px; }
  figure { margin: 0; } figure img { width: 100%; aspect-ratio: 16/9; object-fit: cover; border-radius: 6px; } figcaption { color: var(--muted); }
</style>
