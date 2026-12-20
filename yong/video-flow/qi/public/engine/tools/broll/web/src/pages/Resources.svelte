<script lang="ts">
  import { app } from '../lib/state.svelte';
  import { post } from '../lib/api';
  let err = $state(''), saved = $state('');
  const g = $derived(app.gpu); const r = $derived(app.res); const s = $derived(app.settings);
  const gpu0 = $derived(r?.gpu?.gpus?.[0]);
  const heavy = $derived((r?.gpu?.procs || []).filter((p: any) => /resolve|afterfx|premiere|python|jianying|blender|ffmpeg|node/i.test(p.name)));
  async function save(patch: any) {
    err = ''; saved = '';
    try { app.settings = await post('/api/settings', patch); saved = '已保存'; setTimeout(() => (saved = ''), 1500); } catch (e: any) { err = e.message; }
  }
  async function releaseAll() { app.gpu = await post('/api/gpu/release_all', { why: '界面：立即释放' }); }
  async function release(id: string) { app.gpu = (await post('/api/gpu/release', { id })).gpu; }
  const ago = (t: number) => { const m = Math.round((Date.now() / 1000 - t) / 60); return m < 1 ? '刚刚' : `${m} 分钟前`; };
  const toggleApp = (i: number) => { const ya = s.yield_apps.map((a: any, k: number) => (k === i ? { ...a, on: !a.on } : a)); save({ yield_apps: ya }); };
</script>

<div class="page">
  <h1>显卡与资源</h1>
  {#if err}<p class="err">{err}</p>{/if}
  <div class="grid">
    <div class="card">
      <h2>检索显存</h2>
      {#if gpu0}
        <div class="kv"><span class="muted">{gpu0.name}</span><span class="mono">{gpu0.used_gb} / {gpu0.total_gb} GB · {gpu0.util ?? '—'}% · {gpu0.temp ?? '—'}°C</span></div>
        <div class="bar"><div style="width:{(gpu0.used_gb / gpu0.total_gb) * 100}%;background:var(--gpu)"></div></div>
      {/if}
      <div class="kv"><span>镜头库检索（文字模型 + 镜头向量在内存）</span><span class="mono">{g?.loaded ? `${g.vram_gb ?? '—'} GB` : '未加载'}</span></div>
      {#if heavy.length}<div class="procs">{#each heavy as p}<span class="tag">{p.name}{p.used_gb ? ` ${p.used_gb} GB` : ''}</span>{/each}</div>{/if}

      <h3>当前持有</h3>
      {#if g?.holders?.length}
        {#each g.holders as h}
          <div class="holder"><div class="col"><b>{h.name}</b><span class="dim small">持有自 {ago(h.since)} · 最近使用 {ago(h.last_use)}</span></div>
            <button class="btn sm ghost" onclick={() => release(h.id)}>放掉</button></div>
        {/each}
        <p class="dim small">AI 在选镜等重度使用阶段持有，常驻不释放；阶段结束由 AI 主动放掉。</p>
      {:else}
        <p class="dim small">{g?.loaded ? `没人持有：闲置 ${Math.ceil((g.release_in_s ?? 0) / 60)} 分钟后自动释放。` : '没加载：下次搜索时自动加载（约 1 秒）。'}</p>
      {/if}

      <h3>兜底：没人持有时，闲置多久自动释放</h3>
      {#if s}
        <div class="row">
          <input class="field num mono" type="number" min="1" max="240" value={s.idle_release_min} aria-label="闲置释放分钟"
                 onchange={(e) => save({ idle_release_min: Number((e.target as HTMLInputElement).value) })} />
          <span class="muted">分钟</span>
          <button class="btn danger" onclick={releaseAll} disabled={!g?.loaded}>立即释放显存</button>
          <span class="ok small">{saved}</span>
        </div>
        <p class="dim small">只是兜底（比如 AI 上下文压缩后忘了放）。立即释放会同时清掉所有持有者。</p>
      {/if}
    </div>

    <div class="card">
      <h2>建库给谁让路</h2>
      <p class="muted small">勾选的程序一打开，当前这集做完后暂停建库、退出工作进程还显存；程序关了自动续跑。</p>
      {#if s}
        {#each s.yield_apps as a, i}
          <label class="app"><input type="checkbox" checked={a.on} onchange={() => toggleApp(i)} />
            <span>{a.name}</span><span class="dim mono small">{a.exe}</span>
            {#if r?.blockers?.includes(a.name)}<span class="tag warn">正开着</span>{/if}</label>
        {/each}
      {/if}

      <h2 class="mt">服务与存储</h2>
      {#if app.meta}
        <div class="kv"><span class="muted">局域网服务</span><span class="mono">{app.meta.config.https ? 'https' : 'http'} · 端口 {app.meta.config.port}</span></div>
        <div class="kv"><span class="muted">库位置</span><span class="mono small">{app.meta.config.library}</span></div>
        <div class="kv"><span class="muted">下载缓存</span><span class="mono small">{app.meta.config.cache}</span></div>
      {/if}
      {#if s}
        <div class="row"><span class="muted">缓存上限</span>
          <input class="field num mono" type="number" min="20" max="2000" value={s.cache_limit_gb} aria-label="缓存上限 GB"
                 onchange={(e) => save({ cache_limit_gb: Number((e.target as HTMLInputElement).value) })} /><span class="muted">GB</span></div>
      {/if}
      {#if r}<div class="kv"><span class="muted">缓存所在磁盘剩余</span><span class="mono">{r.disk.free_gb} GB</span></div>{/if}
    </div>
  </div>
</div>

<style>
  .page { padding: 22px 26px; display: flex; flex-direction: column; gap: 16px; } p { margin: 0; } .small { font-size: 12px; } .err { color: var(--coral); }
  .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(380px, 1fr)); gap: 16px; align-items: start; }
  .card { display: flex; flex-direction: column; gap: 10px; }
  h3 { margin: 8px 0 0; font-size: 13px; font-weight: 600; color: var(--fg2); } .mt { margin-top: 12px; }
  .kv { display: flex; justify-content: space-between; gap: 10px; font-size: 13px; }
  .procs { display: flex; flex-wrap: wrap; gap: 6px; }
  .holder { display: flex; align-items: center; gap: 10px; padding: 10px 12px; border-radius: 8px; background: var(--ok-bg); border: 1px solid var(--ok-line); }
  .col { flex: 1; display: flex; flex-direction: column; }
  .row { display: flex; align-items: center; gap: 10px; flex-wrap: wrap; } .num { width: 90px; } .ok { color: var(--ok); }
  .app { display: flex; align-items: center; gap: 10px; padding: 6px 0; font-size: 13px; }
</style>
