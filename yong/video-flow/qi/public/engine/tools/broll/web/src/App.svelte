<script lang="ts">
  import { onMount } from 'svelte';
  import { app, start } from './lib/state.svelte';
  import { n } from './lib/api';
  import Search from './pages/Search.svelte';
  import Jobs from './pages/Jobs.svelte';
  import Sources from './pages/Sources.svelte';
  import Checks from './pages/Checks.svelte';
  import Resources from './pages/Resources.svelte';

  const pages = [
    { id: 'search', label: '检索', icon: 'M11 4a7 7 0 1 0 0 14 7 7 0 0 0 0-14zM20 20l-4-4' },
    { id: 'jobs', label: '建库任务', icon: 'M4 7h16M4 12h16M4 17h10' },
    { id: 'sources', label: '素材来源', icon: 'M4 4h16v16H4zM4 10h16M10 10v10' },
    { id: 'checks', label: '入库检查', icon: 'M5 12l4 4 10-10' },
    { id: 'gpu', label: '显卡与资源', icon: 'M12 9a3 3 0 1 0 0 6 3 3 0 0 0 0-6zM12 3v3M12 18v3M3 12h3M18 12h3M5.6 5.6l2.1 2.1M16.3 16.3l2.1 2.1M5.6 18.4l2.1-2.1M16.3 7.7l2.1-2.1' },
  ];
  let page = $state(location.hash.slice(2) || 'search');
  const go = (id: string) => { page = id; location.hash = '/' + id; };
  onMount(() => {
    const onHash = () => (page = location.hash.slice(2) || 'search');
    window.addEventListener('hashchange', onHash);
    const stop = start();
    return () => { stop(); window.removeEventListener('hashchange', onHash); };
  });

  const active = $derived(app.jobs?.jobs?.find((j: any) => j.id === app.jobs?.active));
  const pct = $derived(active && active.total ? Math.round(((active.done + active.skipped + active.failed) / active.total) * 100) : null);
  const openChecks = $derived(app.jobs?.checks?.filter((c: any) => c.status === 'open').length || 0);
  const lanUrl = $derived(app.meta ? `${app.meta.config.https ? 'https' : 'http'}://${app.meta.config.lan_ip || location.hostname}:${app.meta.config.port}` : '');
</script>

<div class="shell">
  <nav aria-label="主导航">
    <div class="brand">
      <div class="logo"><svg aria-hidden="true" width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="#1A1206" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="5" width="18" height="14" rx="2"/><path d="M7 5v14M17 5v14M3 9h4M3 15h4M17 9h4M17 15h4"/></svg></div>
      <div class="col"><b>镜头库</b><span class="dim small">dao · 器 · broll</span></div>
    </div>
    {#each pages as p}
      <button class="nav" class:on={page === p.id} onclick={() => go(p.id)} aria-current={page === p.id ? 'page' : undefined}>
        <svg aria-hidden="true" width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><path d={p.icon}/></svg>
        {p.label}
        {#if p.id === 'jobs' && pct !== null}<span class="badge mono">{pct}%</span>{/if}
        {#if p.id === 'checks' && openChecks}<span class="badge mono bad">{openChecks}</span>{/if}
      </button>
    {/each}
    <div class="libbox">
      <span class="dim small">库</span>
      {#if app.meta}
        <span class="mono">{n(app.meta.library.videos)} 部 · {n(app.meta.library.shots)} 镜</span>
        <span class="dim small">局域网 {lanUrl}</span>
      {:else}
        <span class="mono {app.online ? '' : 'badtxt'}">{app.online ? '载入中…' : '服务未连接'}</span>
        {#if app.error}<span class="dim small">{app.error}</span>{/if}
      {/if}
    </div>
  </nav>
  <main>
    {#if page === 'search'}<Search />
    {:else if page === 'jobs'}<Jobs />
    {:else if page === 'sources'}<Sources onCreated={() => go('jobs')} />
    {:else if page === 'checks'}<Checks />
    {:else}<Resources />{/if}
  </main>
</div>

<style>
  .shell { display: flex; height: 100%; }
  nav { flex: 0 0 216px; background: var(--nav); border-right: 1px solid var(--line); padding: 20px 14px; display: flex; flex-direction: column; gap: 6px; }
  .brand { display: flex; align-items: center; gap: 10px; padding: 4px 8px 18px; }
  .logo { width: 30px; height: 30px; border-radius: 8px; background: var(--accent); display: flex; align-items: center; justify-content: center; }
  .col { display: flex; flex-direction: column; } .small { font-size: 11px; }
  .nav { display: flex; align-items: center; gap: 10px; padding: 10px 12px; border-radius: 8px; border: 0; background: transparent; color: var(--fg2); text-align: left; }
  .nav:hover { background: #1c1e22; }
  .nav.on { background: var(--accent-bg); color: var(--accent); font-weight: 600; }
  .badge { margin-left: auto; font-size: 11px; color: var(--accent); } .badge.bad { color: var(--coral); }
  .libbox { margin-top: auto; padding: 12px; border-radius: 10px; background: var(--panel); border: 1px solid var(--line); display: flex; flex-direction: column; gap: 6px; font-size: 13px; }
  .badtxt { color: var(--coral); }
  main { flex: 1; min-width: 0; overflow: auto; }
  @media (max-width: 720px) {
    .shell { flex-direction: column; } nav { flex: none; flex-direction: row; flex-wrap: wrap; padding: 8px; }
    .brand, .libbox { display: none; } .nav { padding: 8px 10px; }
  }
</style>
