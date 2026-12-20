<script lang="ts">
  import { app } from './state.svelte';
  const g = $derived(app.gpu);
  const text = $derived.by(() => {
    if (!g) return { main: '显卡检索', sub: '状态未知', on: false };
    if (!g.loaded) return { main: '显卡检索 · 未加载', sub: '搜索时自动加载', on: false };
    if (g.holders.length) return { main: '显卡检索 · 常驻', sub: `${g.holders[0].name} 持有${g.holders.length > 1 ? ` 等 ${g.holders.length} 个` : ''}`, on: true };
    if (g.release_in_s == null) return { main: '显卡检索 · 已加载', sub: '闲置计时中', on: true };
    const left = g.release_in_s < 60 ? `${g.release_in_s} 秒` : `${Math.ceil(g.release_in_s / 60)} 分钟`;
    return { main: '显卡检索 · 已加载', sub: `闲置 ${left}后自动释放（兜底）`, on: true };
  });
</script>
<div class="pill" class:on={text.on} title="检索用的文字模型占显存的状态">
  <span class="dot"></span><span class="main">{text.main}</span><span class="sub">{text.sub}</span>
</div>
<style>
  .pill { display: flex; align-items: center; gap: 8px; height: 46px; padding: 0 14px; border-radius: 10px; background: var(--panel); border: 1px solid var(--line2); white-space: nowrap; }
  .pill.on { background: var(--ok-bg); border-color: var(--ok-line); }
  .dot { width: 8px; height: 8px; border-radius: 4px; background: var(--dim); } .on .dot { background: var(--ok); }
  .main { font-size: 13px; color: var(--fg2); } .on .main { color: var(--ok-fg); }
  .sub { font-size: 12px; color: var(--dim); } .on .sub { color: var(--ok-dim); }
</style>
