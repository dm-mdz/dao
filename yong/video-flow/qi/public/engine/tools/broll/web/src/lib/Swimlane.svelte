<script lang="ts">
  // 泳道图：每条色块 = 一集在这道工序上的时间；同一时刻上下几道工序在处理不同的集，就是错位并发。
  let { lanes, minutes = 8 }: { lanes: any; minutes?: number } = $props();
  const PAL = [['#E8A65A', '#F6C88E'], ['#7FB3F0', '#A9CCF6'], ['#8DD3A8', '#B5E5C6'], ['#D7A0E0', '#E8C3EE'], ['#F0D27A', '#F7E4AA'], ['#9FD8E0', '#C4E9EE'], ['#C9B6F2', '#DDD0F7'], ['#F2A3A3', '#F7C7C7']];
  const col = (item: string) => { let h = 0; for (const c of item) h = (h * 31 + c.charCodeAt(0)) >>> 0; return PAL[h % PAL.length]; };
  let now = $state(Date.now() / 1000);
  $effect(() => { const t = setInterval(() => (now = Date.now() / 1000), 1000); return () => clearInterval(t); });
  const W = $derived(minutes * 60);
  const rows = $derived((lanes?.lanes || []).map((l: any) => ({
    ...l,
    bars: (lanes.spans || []).filter((s: any) => s.lane === l.name && (s.t1 ?? now) > now - W).map((s: any) => {
      const a = Math.max(s.t0, now - W), b = s.t1 ?? now; const [c, e] = col(s.item);
      return { left: ((a - (now - W)) / W) * 100, width: Math.max(0.3, ((b - a) / W) * 100), c, e, label: s.label, run: !s.t1, fail: s.state === 'fail',
               tip: `${s.label}\n${l.name}：${(b - s.t0).toFixed(1)} 秒${s.t1 ? '' : '（进行中）'}${s.state === 'fail' ? ' · 失败' : ''}` };
    }),
  })));
  const ticks = $derived(Array.from({ length: 5 }, (_, i) => (i === 4 ? '现在' : `−${Math.round(minutes - (minutes / 4) * i)} 分`)));
  const devc = (d: string) => (d.includes('显卡') ? 'var(--gpu)' : 'var(--muted)');
</script>

<div class="lanes" role="img" aria-label="建库流水线泳道图">
  {#each rows as l}
    <div class="lane">
      <div class="name"><b>{l.name}</b><span class="mono" style="color:{l.name === lanes.bottleneck ? 'var(--hot)' : devc(l.dev)}">{l.dev} · 忙 {Math.round(l.busy * 100)}%</span></div>
      <div class="track">
        {#each l.bars as b}
          <div class="blk" class:run={b.run} class:fail={b.fail} title={b.tip}
               style="left:{b.left}%;width:{b.width}%;background:{b.c};border-color:{b.e}"><span>{b.label}</span></div>
        {/each}
        <div class="nowline"></div>
      </div>
    </div>
  {/each}
  <div class="lane axis"><div class="name"></div><div class="ticks mono">{#each ticks as t}<span>{t}</span>{/each}</div></div>
</div>

<style>
  .lanes { display: flex; flex-direction: column; gap: 6px; }
  .lane { display: flex; align-items: center; gap: 10px; }
  .name { flex: 0 0 150px; display: flex; flex-direction: column; gap: 1px; font-size: 13px; } .name span { font-size: 11px; }
  .track { flex: 1; position: relative; height: 30px; border-radius: 6px; background: var(--well); overflow: hidden; }
  .blk { position: absolute; top: 3px; height: 24px; border-radius: 4px; border: 1px solid; display: flex; align-items: center; padding: 0 6px; overflow: hidden; }
  .blk span { font-size: 11px; color: #0F1012; font-weight: 600; white-space: nowrap; }
  .blk.run { animation: pulse 1.6s ease-in-out infinite; } .blk.fail { background: repeating-linear-gradient(45deg, #5A2E2B 0 6px, #26171A 6px 12px) !important; }
  @keyframes pulse { 50% { opacity: .7; } }
  @media (prefers-reduced-motion: reduce) { .blk.run { animation: none; } }
  .nowline { position: absolute; top: 0; bottom: 0; right: 0; width: 2px; background: var(--fg); }
  .axis .name { height: 0; } .ticks { flex: 1; display: flex; justify-content: space-between; font-size: 11px; color: var(--dim); }
</style>
