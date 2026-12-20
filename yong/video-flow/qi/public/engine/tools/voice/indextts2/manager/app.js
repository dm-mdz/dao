let token = sessionStorage.getItem('indextts-manager-key') || '';
let busy = false;
const $ = id => document.getElementById(id);
const actions = {start:'启动',stop:'停止',restart:'重启'};
const states = {running:'服务已启动',stopped:'服务已停止',safety_blocked:'进程身份需核对'};
const phases = {idle:'暂无生成记录或上一段已完成',generating:'正在生成音频',faulted:'推理出现错误',unknown:'推理状态暂不确定',stopped:'可按需启动',loading_or_unresponsive:'正在加载或接口暂未响应'};
async function api(path, body) {
  const response = await fetch(path, {method:body ? 'POST':'GET',headers:{Authorization:'Bearer '+token,...(body?{'Content-Type':'application/json'}:{})},...(body?{body:JSON.stringify(body)}:{})});
  const data = await response.json();
  if (!response.ok) throw new Error(response.status===401 ? '访问密钥不正确，请重新输入。' : (data.error || '接口请求失败'));
  return data;
}
function uuid() {return window.crypto?.randomUUID ? crypto.randomUUID() : Date.now()+'-'+Math.random().toString(36).slice(2);}
function operation(job) {
  if(!job){$('operation').textContent='暂无操作';$('operation-id').textContent='';return;}
  const label={running:'执行中',queued:'等待执行',succeeded:'已完成',failed:'失败',interrupted:'管理端曾重启，请重新查看服务状态'}[job.state] || job.state;
  $('operation').textContent=(actions[job.action]||job.action)+'：'+label+(job.error?' · '+job.error:'');
  $('operation-id').textContent='操作编号 '+job.id;
  busy=['running','queued'].includes(job.state);
  document.querySelectorAll('[data-action]').forEach(b=>b.disabled=busy);
}

const validNumber = value => typeof value === 'number' && Number.isFinite(value);
const mem = value => validNumber(value) ? (value/1024).toFixed(2)+' GiB' : '不可读';
const pct = value => validNumber(value) ? value.toFixed(1)+'%' : '采样中 / 不可读';
function showResources(r) {
  $('extended-resources').hidden=r.schema_version!==2;
  if(r.schema_version!==2)return;
  const sample=r.sampling||{}, ram=r.memory||{}, cpu=r.cpu||{}, proc=r.service_process||{}, pg=r.service_gpu||{};
  const gpu=(r.gpus||[]).find(card=>card.shared.state==='ok') || (r.gpus||[])[0];
  $('resource-sampling').textContent=(sample.stale?'资源数据尚未就绪或已过期':'资源采样正常')+
    (validNumber(sample.age_seconds)?' · 距采样 '+sample.age_seconds.toFixed(1)+' 秒':'')+
    (sample.sampled_at?' · '+new Date(sample.sampled_at).toLocaleTimeString():'')+
    (sample.errors?.length?' · 部分数据源不可用：'+sample.errors.join(', '):'');
  $('shared-gpu').textContent=gpu ? mem(gpu.shared.used_mib) : '不可读';
  $('shared-detail').textContent=gpu ? '可用上限 '+mem(gpu.shared.limit_mib)+'；上限不代表已占用。' : 'Windows 未返回共享 GPU 内存计数器。';
  $('cpu-load').textContent=pct(cpu.utilization_percent);
  $('cpu-detail').textContent=(cpu.logical_cores||'—')+' 个逻辑核心 · '+(r.device?.hostname||'')+
    (validNumber(r.device?.uptime_seconds)?' · 开机 '+(r.device.uptime_seconds/3600).toFixed(1)+' 小时':'');
  $('ram-detail').textContent='已用 '+mem(ram.used_mib)+' / 总量 '+mem(ram.total_mib)+' · 可用 '+mem(ram.available_mib);
  $('process-memory').textContent=proc.state==='service_not_running'?'服务已停止':mem(proc.rss_mib);
  $('process-memory-detail').textContent=proc.pid?'PID '+proc.pid+' · 私有提交 '+mem(proc.private_mib)+' · CPU '+pct(proc.cpu_percent):'语音服务启动后显示进程占用';
  $('process-gpu-detail').textContent=pg.pid?'该进程专用显存 '+mem(pg.dedicated_used_mib)+' · 共享 '+mem(pg.shared_used_mib):'管理程序本身不加载语音模型';
  const rows=$('gpu-adapters');rows.replaceChildren();
  const observed=(r.gpus||[]).filter(card=>card.dedicated.state==='ok' || card.shared.state==='ok');
  for(const card of observed.length?observed:(r.gpus||[])) {
    const tr=document.createElement('tr');
    for(const value of [card.name,mem(card.dedicated.used_mib)+' / '+mem(card.dedicated.total_mib),mem(card.shared.used_mib)+' / '+mem(card.shared.limit_mib)]) {
      const td=document.createElement('td');td.textContent=value;tr.append(td);
    }
    rows.append(tr);
  }
  $('commit-memory').textContent=mem(ram.committed_mib)+' / '+mem(ram.commit_limit_mib);
  $('commit-detail').textContent='提交占比 '+pct(ram.commit_used_percent)+'；此数值不是物理 RAM 使用量。';
  $('disk-detail').replaceChildren();
  for(const disk of r.disks||[]) {
    const p=document.createElement('p');p.textContent=disk.volume+' 可用 '+mem(disk.free_mib)+' / 总量 '+mem(disk.total_mib)+' · 已用 '+pct(disk.used_percent);$('disk-detail').append(p);
  }
}

async function refresh() {
  if(!token || document.hidden) return;
  try {
    const data=await api('/status');
    $('login').hidden=true;$('dashboard').hidden=false;
    const s=data.service,r=data.resources,g=r.gpu;
    $('service-state').textContent=s.phase==='faulted'?'推理需要恢复':(states[s.state]||s.state);
    $('service-detail').textContent=(phases[s.phase]||s.phase)+(s.pid?' · PID '+s.pid:'')+(s.state==='running'?' · 网页'+(s.http_available?'在线':'未响应'):'');
    $('gpu-memory').textContent=g ? mem(g.used_mib)+' / '+mem(g.total_mib):'采样中 / 不可读';
    $('gpu-bar').value=g && validNumber(g.used_mib) && g.total_mib>0 ? g.used_mib/g.total_mib*100:0;
    $('gpu-detail').textContent=g ? g.name+' · 利用率 '+pct(g.utilization_percent)+' · '+(validNumber(g.temperature_c)?g.temperature_c+'°C':'温度不可读'):'管理端本身不加载声音模型';
    $('ram').textContent=r.ram_used_percent+'%';$('ram-detail').textContent='可用 '+(r.ram_available_mib/1024).toFixed(1)+' GiB';
    showResources(r);
    $('checked').textContent='更新于 '+new Date(data.checked_at).toLocaleTimeString();
    $('voice-link').href=data.tts_url;
    $('message').textContent=s.error||'';
    operation(data.operation);
  } catch(error) {$('message').textContent='连接未完成：'+error.message;}
}
$('login-form').addEventListener('submit',async event=>{event.preventDefault();token=$('key').value.trim();try{await api('/status');sessionStorage.setItem('indextts-manager-key',token);$('key').value='';await refresh();}catch(error){$('message').textContent=error.message;}});
$('logout').addEventListener('click',()=>{token='';sessionStorage.removeItem('indextts-manager-key');$('dashboard').hidden=true;$('login').hidden=false;$('message').textContent='已断开管理会话，语音服务运行状态没有改变。';});
document.querySelectorAll('[data-action]').forEach(button=>button.addEventListener('click',async()=>{if(busy)return;busy=true;document.querySelectorAll('[data-action]').forEach(b=>b.disabled=true);try{const job=await api('/'+button.dataset.action,{request_id:uuid()});operation(job);$('message').textContent='操作已接收。可刷新页面查询结果，不要重复提交。';}catch(error){busy=false;$('message').textContent=error.message;document.querySelectorAll('[data-action]').forEach(b=>b.disabled=false);}}));
setInterval(refresh,4000);refresh();
