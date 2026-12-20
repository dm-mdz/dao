// 与 broll-core 通信。网页由服务自己托管时同源；桌面端（Tauri）里从 window.__BROLL_BASE__ 取服务地址。
const BASE: string = (window as any).__BROLL_BASE__ || '';

export async function get<T = any>(path: string): Promise<T> {
  const r = await fetch(BASE + path);
  const j = await r.json();
  if (!r.ok) throw new Error(j.error || r.statusText);
  return j;
}

export async function post<T = any>(path: string, body: unknown = {}): Promise<T> {
  const r = await fetch(BASE + path, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
  const j = await r.json();
  if (!r.ok) throw new Error(j.error || r.statusText);
  return j;
}

export const thumb = (md5: string, f: string) => `${BASE}/thumb/${md5}/${encodeURIComponent(f)}`;
export const previewUrl = (md5: string, idx: number) => `${BASE}/preview?md5=${md5}&idx=${idx}`;

export function listen(onEvent: (topic: string, data: any) => void): () => void {
  let es: EventSource | null = null; let closed = false; let last = 0;
  const open = () => {
    es = new EventSource(`${BASE}/api/events?since=${last}`);
    for (const t of ['gpu', 'resources', 'yield', 'job', 'stage', 'error', 'settings', 'library'])
      es.addEventListener(t, (e: MessageEvent) => { const ev = JSON.parse(e.data); last = ev.seq; onEvent(t, ev.data); });
    es.onerror = () => { es?.close(); if (!closed) setTimeout(open, 3000); };
  };
  open();
  return () => { closed = true; es?.close(); };
}

export const fmtTime = (s: number) => {
  const m = Math.floor(s / 60), r = s - m * 60;
  return `${m}:${r.toFixed(1).padStart(4, '0')}`;
};
export const n = (x: number) => x.toLocaleString('zh-CN');
