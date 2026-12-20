<script lang="ts">
  import { get, post, n } from '../lib/api';
  import { app } from '../lib/state.svelte';
  let { onCreated }: { onCreated: () => void } = $props();
  let src = $state<any>(null), err = $state(''), picked = $state<string[]>([]), folder = $state(''), category = $state(''), busy = $state(false);
  $effect(() => { get('/api/sources').then(r => (src = r)).catch(e => (err = e.message)); });
  const tauri = (window as any).__TAURI__;
  async function browse() {
    try { const p = await tauri.dialog.open({ directory: true, multiple: false, title: '选一个放视频的文件夹' }); if (p) folder = p; } catch (e: any) { err = e.message; }
  }
  async function create(body: any) {
    busy = true; err = '';
    try { app.jobs = await post('/api/jobs/create', body); onCreated(); } catch (e: any) { err = e.message; } finally { busy = false; }
  }
  const toggle = (c: string) => (picked = picked.includes(c) ? picked.filter(x => x !== c) : [...picked, c]);
</script>

<div class="page">
  <h1>素材来源</h1>
  <p class="muted">镜头库只收原始视频：建库把每集切成镜头、算画面特征、识别字幕台标，建完核对无误后删下载缓存。库里已有的自动跳过，可以随时暂停、续跑。</p>
  {#if err}<p class="err">{err}</p>{/if}

  <div class="card">
    <h2>百度网盘 · &lt;netdisk_material_dir&gt;</h2>
    {#if src}
      {#if src.netdisk.length}
        <table>
          <thead><tr><th></th><th>分类</th><th class="r">视频</th><th class="r">大小</th><th class="r">已入库</th><th>进度</th></tr></thead>
          <tbody>
          {#each src.netdisk as c}
            <tr class:sel={picked.includes(c.name)} onclick={() => toggle(c.name)}>
              <td><input type="checkbox" checked={picked.includes(c.name)} aria-label={'选择 ' + c.name} onclick={(e) => e.stopPropagation()} onchange={() => toggle(c.name)} /></td>
              <td>{c.name}</td><td class="r mono">{n(c.files)}</td><td class="r mono">{n(c.gb)} GB</td><td class="r mono">{n(c.indexed)}</td>
              <td><div class="bar"><div style="width:{c.files ? (c.indexed / c.files) * 100 : 0}%"></div></div></td>
            </tr>
          {/each}
          </tbody>
        </table>
        <div class="row">
          <span class="muted small">{picked.length ? `已选 ${picked.length} 个分类，按选的顺序建` : '勾选要建库的分类'}</span>
          <button class="btn primary" disabled={!picked.length || busy} onclick={() => create({ kind: 'netdisk', cats: picked })}>开始建库</button>
        </div>
      {:else}<p class="dim">没找到网盘索引（{src.netdisk_index}）。先用网盘工具建索引。</p>{/if}
    {:else}<p class="dim">载入中…</p>{/if}
  </div>

  <div class="card">
    <h2>本地文件夹</h2>
    <p class="muted small">新片场下载、自己拍的素材等。子文件夹名当作系列名；原片原地不动、永不删除。</p>
    <div class="row">
      <input class="field grow" bind:value={folder} placeholder="例如 <video_root>/素材库/<来源目录>" aria-label="文件夹路径" />
      {#if tauri?.dialog}<button class="btn" onclick={browse}>选择…</button>{/if}
    </div>
    <div class="row">
      <input class="field" bind:value={category} placeholder="分类名（可空，默认用文件夹名）" aria-label="分类名" />
      <button class="btn primary" disabled={!folder || busy} onclick={() => create({ kind: 'folder', folder, category: category || undefined })}>开始建库</button>
    </div>
    {#if src?.folders?.length}<p class="dim small">建过：{src.folders.join('；')}</p>{/if}
  </div>
</div>

<style>
  .page { padding: 22px 26px; display: flex; flex-direction: column; gap: 16px; max-width: 980px; }
  p { margin: 0; } .small { font-size: 12px; } .err { color: var(--coral); }
  .card { display: flex; flex-direction: column; gap: 12px; }
  table { width: 100%; border-collapse: collapse; font-size: 13px; }
  th { text-align: left; font-weight: 500; color: var(--dim); font-size: 12px; padding: 6px; } td { padding: 8px 6px; border-top: 1px solid var(--line); }
  tr { cursor: pointer; } tbody tr:hover { background: #1c1e22; } tr.sel { background: var(--accent-bg); }
  .r { text-align: right; } td .bar { min-width: 120px; }
  .row { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; } .row .btn.primary { margin-left: auto; } .grow { flex: 1; min-width: 240px; }
</style>
