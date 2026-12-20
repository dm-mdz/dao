import { get, listen } from './api';

export const app = $state({
  meta: null as any, gpu: null as any, res: null as any, jobs: null as any, settings: null as any,
  online: false, error: '' as string, project: '' as string,
});

let jobsTimer: any = null;
export async function refreshMeta() {
  try {
    app.meta = await get('/api/meta'); app.gpu = app.meta.gpu; app.settings = app.meta.config.settings;
    app.project = app.meta.project || app.project; app.online = true; app.error = '';
  } catch (e: any) { app.online = false; app.error = String(e.message || e); }
}
export async function refreshJobs() { try { app.jobs = await get('/api/jobs'); } catch { /* 离线时忽略 */ } }
export async function refreshRes() { try { app.res = await get('/api/resources'); } catch { /* */ } }

export function start() {
  const boot = async () => { await refreshMeta(); if (!app.online) setTimeout(boot, 2000); else { refreshJobs(); refreshRes(); } };
  boot();
  let pending = false;
  const stop = listen((topic, data) => {
    if (topic === 'gpu') { app.gpu = data.state; setTimeout(async () => { try { app.gpu = await get('/api/gpu'); } catch { /* */ } }, 300); }
    else if (topic === 'resources') app.res = data;
    else if (topic === 'settings') app.settings = data;
    else if (topic === 'library') refreshMeta();
    else if (topic === 'job' || topic === 'stage' || topic === 'yield') {
      if (!pending) { pending = true; setTimeout(() => { pending = false; refreshJobs(); }, 700); }   // 合并刷新，不逐事件拉
    }
  });
  jobsTimer = setInterval(() => { if (app.jobs?.active) refreshJobs(); }, 3000);    // 运行中时泳道随时间推进
  const gpuTimer = setInterval(async () => { try { app.gpu = await get('/api/gpu'); } catch { /* */ } }, 10000);
  return () => { stop(); clearInterval(jobsTimer); clearInterval(gpuTimer); };
}
