<script lang="ts">
  import { app } from '../lib/state.svelte';
  import { get, post, thumb, previewUrl, fmtTime, n } from '../lib/api';
  import GpuPill from '../lib/GpuPill.svelte';

  let q = $state('');
  let types = $state<string[]>([]);
  let series = $state('');
  let nosub = $state(false), nologo = $state(false), good = $state(false);
  let mindur = $state(0);
  let res = $state<any>(null), busy = $state(false), err = $state('');
  let sel = $state<any>(null), frame = $state(0), msg = $state('');
  let likeOf = $state<any>(null);
  let limit = $state(60);

  async function search(more = false) {
    if (!q.trim() && !likeOf) return;
    busy = true; err = '';
    const p = new URLSearchParams({ limit: String(more ? limit : (limit = 60)) });
    if (likeOf) p.set('like', `${likeOf.md5}:${likeOf.idx}`); else p.set('q', q.trim());
    if (types.length) p.set('type', types.join(','));
    if (series) p.set('series', series);
    if (nosub) p.set('nosub', '1'); if (nologo) p.set('nologo', '1'); if (good) p.set('good', '1');
    if (mindur) p.set('mindur', String(mindur));
    try { res = await get('/api/search?' + p); if (!more) sel = res.items[0] || null; }
    catch (e: any) { err = e.message; } finally { busy = false; }
  }
  const toggleType = (t: string) => { types = types.includes(t) ? types.filter(x => x !== t) : [...types, t]; search(); };
  const like = (s: any) => { likeOf = s; q = ''; search(); };
  const clearLike = () => { likeOf = null; };
  async function verdict(v: string) {
    if (!sel) return;
    await post('/api/note', { md5: sel.md5, idx: sel.idx, verdict: sel.verdict === v ? '' : v, who: '界面' });
    sel.verdict = sel.verdict === v ? null : v;
    if (v === 'bad' && sel.verdict === 'bad' && res) res.items = res.items.filter((x: any) => x !== sel);
  }
  async function use() {
    if (!sel) return; msg = '正在从原片截取…';
    try { const r = await post('/api/use', { md5: sel.md5, idx: sel.idx, project: app.project }); msg = '已保存：' + r.saved; }
    catch (e: any) { msg = '没成功：' + e.message; }
  }
  async function setProject() { await post('/api/project', { project: app.project }); msg = app.project ? '工程目录已设置' : ''; }
  const copy = (t: string) => { navigator.clipboard?.writeText(t); msg = '已复制'; };
  const pick = (s: any) => { sel = s; frame = 0; msg = ''; };
  let hover = $state<string>(''); let hoverF = $state(0); let timer: any;
  const enter = (s: any) => { hover = s.md5 + s.idx; hoverF = 0; clearInterval(timer); if (s.thumbs.length > 1) timer = setInterval(() => (hoverF = (hoverF + 1) % s.thumbs.length), 700); };
  const leave = () => { hover = ''; clearInterval(timer); };
  const onKey = (e: KeyboardEvent) => {
    if (!res?.items?.length || (e.target as HTMLElement).tagName === 'INPUT') return;
    const i = res.items.indexOf(sel);
    if (e.key === 'ArrowRight') pick(res.items[Math.min(res.items.length - 1, i + 1)]);
    if (e.key === 'ArrowLeft') pick(res.items[Math.max(0, i - 1)]);
  };
</script>

<svelte:window onkeydown={onKey} />
<div class="wrap">
  <section class="results">
    <div class="row">
      <form class="search" onsubmit={(e) => { e.preventDefault(); likeOf = null; search(); }}>
        <svg aria-hidden="true" width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="#A3A7AE" stroke-width="2" stroke-linecap="round"><circle cx="11" cy="11" r="7"/><path d="M20 20l-4-4"/></svg>
        <label class="sr" for="q">用中文描述画面</label>
        <input id="q" bind:value={q} placeholder={likeOf ? '正在找相似镜头（输入文字改回描述搜索）' : '用中文描述画面，比如：夜里举着火把行军'} autocomplete="off" />
        <span class="dim mono small">Enter</span>
      </form>
      <GpuPill />
    </div>

    <div class="chips">
      {#if likeOf}<button class="chip on" onclick={clearLike}>相似于：{likeOf.title} #{likeOf.idx} ✕</button>{/if}
      {#each (app.meta?.library.types || []) as t}
        <button class="chip" class:on={types.includes(t)} onclick={() => toggleType(t)}>{t}</button>
      {/each}
      <select class="chip" bind:value={series} onchange={() => search()} aria-label="系列">
        <option value="">系列：全部</option>
        {#each (app.meta?.library.series || []) as s}<option value={s}>{s}</option>{/each}
      </select>
      <button class="chip" class:on={nosub} onclick={() => { nosub = !nosub; search(); }}>无字幕</button>
      <button class="chip" class:on={nologo} onclick={() => { nologo = !nologo; search(); }}>无台标</button>
      <button class="chip" class:on={mindur >= 2} onclick={() => { mindur = mindur ? 0 : 2; search(); }}>时长 ≥ 2 s</button>
      <button class="chip" class:on={good} onclick={() => { good = !good; search(); }}>只看标过“好用”</button>
    </div>

    {#if err}<p class="err">{err}</p>{/if}
    {#if res}
      <div class="sum">
        <span class="muted">{n(res.n)} 个镜头符合筛选 · 显示前 {res.items.length} · {res.seconds} 秒</span>
        <span class="dim">按匹配度排序 · ← → 切换</span>
      </div>
      <div class="grid">
        {#each res.items as s (s.md5 + s.idx)}
          <button class="shot" class:sel={sel === s} onclick={() => pick(s)} onmouseenter={() => enter(s)} onmouseleave={leave}
                  ondblclick={() => like(s)} title="双击：找相似镜头">
            <div class="img">
              <img loading="lazy" alt="" src={thumb(s.md5, s.thumbs[hover === s.md5 + s.idx ? hoverF : Math.floor(s.thumbs.length / 2)])} />
              <span class="badge tl mono">{s.score.toFixed(2)}</span>
              <span class="badge br mono">{s.dur}s</span>
              {#if s.sub}<span class="badge bl warn">字幕</span>{/if}
              {#if s.verdict === 'good'}<span class="badge tr okc">好用</span>{/if}
            </div>
            <div class="txt">
              <span class="t">{s.title}</span>
              <span class="m">{s.series} · {s.type}</span>
            </div>
          </button>
        {/each}
      </div>
      {#if res.items.length < res.n}
        <button class="btn ghost more" disabled={busy} onclick={() => { limit += 60; search(true); }}>再看 60 个</button>
      {/if}
    {:else}
      <div class="empty">
        <p>用一句中文描述想要的画面，按 Enter。</p>
        <p class="dim">检索在显卡上做；第一次搜要加载模型（约 1 秒），之后常驻，闲置超过设置的时间自动释放。</p>
      </div>
    {/if}
  </section>

  <aside aria-label="镜头预览">
    {#if sel}
      {#key sel.md5 + sel.idx}
        <video class="pv" controls autoplay muted loop preload="metadata" poster={thumb(sel.md5, sel.thumbs[0])} src={previewUrl(sel.md5, sel.idx)}></video>
      {/key}
      <div class="strip">
        {#each sel.thumbs as f, i}<img alt="" class:on={i === frame} src={thumb(sel.md5, f)} />{/each}
      </div>
      <div class="info">
        <span class="h">{sel.title} · 镜头 #{sel.idx}</span>
        <span class="muted">{sel.series}{sel.season ? ' · ' + sel.season : ''} · {sel.category || sel.source} · {sel.type}</span>
        <span class="dim mono small">{fmtTime(sel.t0)} – {fmtTime(sel.t1)} · {sel.dur} s · {Math.round(sel.fps || 0)}p · {sel.res}</span>
      </div>
      <div class="tags">
        {#each sel.tags as t}<span class="tag">{t}</span>{/each}
        {#if sel.sub}<span class="tag warn">底部字幕：{sel.sub_text || '有'}</span>{/if}
        {#if sel.logo}<span class="tag warn">片源有台标</span>{/if}
      </div>
      <div class="acts">
        <label class="proj"><span class="dim small">本期工程目录</span>
          <input class="field" bind:value={app.project} onchange={setProject} placeholder="例如 <video_root>/各期工程/<期次目录>" /></label>
        <button class="btn primary" onclick={use}>导出片段到工程 source\broll</button>
        <div class="two">
          <button class="btn good" class:on={sel.verdict === 'good'} onclick={() => verdict('good')}>{sel.verdict === 'good' ? '✓ 已标好用' : '标为好用'}</button>
          <button class="btn danger" onclick={() => verdict('bad')}>不能用</button>
        </div>
        <div class="two">
          <button class="btn ghost sm" onclick={() => like(sel)}>找相似镜头</button>
          <button class="btn ghost sm" onclick={() => copy(`${sel.series}/${sel.title} ${fmtTime(sel.t0)}-${fmtTime(sel.t1)} md5=${sel.md5}#${sel.idx}`)}>复制出处</button>
        </div>
        {#if msg}<p class="msg">{msg}</p>{/if}
      </div>
    {:else}
      <p class="dim">点左边的镜头在这里预览。</p>
    {/if}
  </aside>
</div>

<style>
  .wrap { display: flex; min-height: 100%; }
  .results { flex: 1; min-width: 0; padding: 22px 26px; display: flex; flex-direction: column; gap: 16px; }
  .row { display: flex; flex-wrap: wrap; gap: 12px; align-items: center; }
  .search { flex: 1 1 360px; display: flex; align-items: center; gap: 10px; height: 46px; padding: 0 14px; border-radius: 10px; background: var(--panel); border: 1px solid var(--line2); }
  .search:focus-within { border-color: var(--accent); }
  .search input { flex: 1; min-width: 0; background: transparent; border: 0; font-size: 15px; outline: none; }
  .sr { position: absolute; left: -9999px; } .small { font-size: 11px; }
  .chips { display: flex; flex-wrap: wrap; gap: 8px; } select.chip { appearance: none; padding-right: 14px; }
  .sum { display: flex; gap: 12px; font-size: 13px; } .sum .dim { margin-left: auto; }
  .grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(210px, 1fr)); gap: 14px; }
  .shot { display: flex; flex-direction: column; padding: 0; border-radius: 10px; overflow: hidden; background: var(--card); border: 1px solid var(--line); text-align: left; }
  .shot:hover { border-color: #4a5058; } .shot.sel { border-color: var(--accent); box-shadow: 0 0 0 1px var(--accent); }
  .img { position: relative; aspect-ratio: 16/9; background: #222; }
  .img img { width: 100%; height: 100%; object-fit: cover; display: block; }
  .badge { position: absolute; padding: 1px 7px; border-radius: 5px; background: rgba(15,16,18,.82); font-size: 11px; }
  .tl { left: 8px; top: 8px; color: var(--accent); } .br { right: 8px; bottom: 8px; } .bl { left: 8px; bottom: 8px; } .tr { right: 8px; top: 8px; }
  .warn { color: var(--hot); } .okc { color: var(--ok); }
  .txt { padding: 9px 12px; display: flex; flex-direction: column; gap: 2px; }
  .t { font-size: 13px; font-weight: 600; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .m { font-size: 12px; color: var(--muted); white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .more { align-self: center; } .err { color: var(--coral); }
  .empty { margin: 60px auto; text-align: center; color: var(--fg2); max-width: 460px; }
  aside { flex: 0 0 380px; background: var(--nav); border-left: 1px solid var(--line); padding: 22px 20px; display: flex; flex-direction: column; gap: 14px; position: sticky; top: 0; height: 100vh; overflow: auto; }
  .pv { width: 100%; aspect-ratio: 16/9; border-radius: 10px; background: #000; border: 1px solid var(--accent); }
  .strip { display: grid; grid-template-columns: repeat(3, 1fr); gap: 4px; }
  .strip img { width: 100%; aspect-ratio: 16/9; object-fit: cover; border-radius: 4px; border: 1px solid var(--line); }
  .info { display: flex; flex-direction: column; gap: 4px; } .h { font-size: 16px; font-weight: 700; }
  .tags { display: flex; flex-wrap: wrap; gap: 6px; }
  .acts { margin-top: auto; display: flex; flex-direction: column; gap: 8px; }
  .proj { display: flex; flex-direction: column; gap: 4px; } .proj .field { width: 100%; font-size: 12px; }
  .two { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; } .btn.good.on { border-color: var(--ok); }
  .msg { margin: 0; font-size: 12px; color: var(--fg2); word-break: break-all; }
  @media (max-width: 1100px) { .wrap { flex-direction: column; } aside { position: static; height: auto; flex: none; border-left: 0; border-top: 1px solid var(--line); } }
</style>
