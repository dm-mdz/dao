"""Read-only Windows/NVIDIA telemetry; never imports torch or loads a voice model."""
from __future__ import annotations
import base64, copy, csv, ctypes, json, os, re, socket, subprocess, threading, time, uuid
from datetime import datetime
from pathlib import Path
import psutil

MIB=1048576
HIDDEN=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0

def mib(value):
    return round(float(value)/MIB,2) if value is not None else None

def as_list(value):
    return value if isinstance(value,list) else ([] if value is None else [value])

def gpu_snapshot(raw, service_pid, monotonic_now):
    raw=raw or {}
    stamp=raw.get('sampled_monotonic')
    age=round(max(0,monotonic_now-stamp),2) if stamp is not None else None
    windows=raw.get('windows',{})
    result={'sampling':{'sampled_at':raw.get('sampled_at'),'age_seconds':age,
        'stale':age is None or age>20,'target_interval_seconds':5,
        'errors':raw.get('errors',[])},'gpus':[],
        'service_gpu':{'pid':service_pid,'state':'unavailable' if service_pid else 'service_not_running',
            'dedicated_used_mib':None,'shared_used_mib':None,'source':'Windows GPU Process Memory',
            'note':'Per-process counters can include shared allocations and are not additive across processes.'}}
    adapters=raw.get('adapters',[])
    if not adapters:
        # Retain explicit counter identities if DXGI names/capacities are unavailable.
        adapters=[{'name':r['Name'],'luid':re.sub(r'_phys_\d+$','',r['Name'])} for r in as_list(windows.get('adapters'))]
    for adapter in adapters:
        prefix=adapter['luid'].lower()+'_phys_'
        counters=[r for r in as_list(windows.get('adapters')) if r.get('Name','').lower().startswith(prefix)]
        # A linked multi-node adapter is not silently added: its sharing semantics differ.
        counter=counters[0] if len(counters)==1 else {}
        matches=[r for r in raw.get('nvidia',[]) if r['name'].casefold()==adapter['name'].casefold()]
        same_named_adapters=[a for a in adapters if a['name'].casefold()==adapter['name'].casefold()]
        driver=matches[0] if len(matches)==1 and len(same_named_adapters)==1 else None
        dedicated=mib(counter.get('DedicatedUsage'))
        shared=mib(counter.get('SharedUsage'))
        total=mib(adapter.get('dedicated_total_bytes'))
        limit=mib(adapter.get('shared_limit_bytes'))
        card={'name':adapter['name'],'adapter_luid':adapter['luid'],
            'dedicated':{'used_mib':dedicated,'total_mib':total,
                'free_estimate_mib':round(max(0,total-dedicated),2) if total is not None and dedicated is not None else None,
                'state':'ok' if dedicated is not None else 'unavailable',
                'usage_source':'Windows GPU Adapter Memory','capacity_source':'DXGI adapter description'},
            'shared':{'used_mib':shared,'limit_mib':limit,'state':'ok' if shared is not None else 'unavailable',
                'usage_source':'Windows GPU Adapter Memory','capacity_source':'DXGI SharedSystemMemory',
                'note':'System RAM usable by this GPU; the limit is not preallocated usage or extra physical RAM.'},
            'driver':driver,'utilization_percent':driver.get('utilization_percent') if driver else None,
            'temperature_c':driver.get('temperature_c') if driver else None}
        result['gpus'].append(card)
    if service_pid:
        matching=[r for r in as_list(windows.get('processes')) if r.get('Name','').lower().startswith(f'pid_{service_pid}_')]
        if matching:
            result['service_gpu'].update(state='ok',
                dedicated_used_mib=mib(sum(r['DedicatedUsage'] for r in matching)) if all(r.get('DedicatedUsage') is not None for r in matching) else None,
                shared_used_mib=mib(sum(r['SharedUsage'] for r in matching)) if all(r.get('SharedUsage') is not None for r in matching) else None)
    return result

def dxgi_adapters():
    if os.name!='nt':return []
    class LUID(ctypes.Structure):
        _fields_=[('LowPart',ctypes.c_uint32),('HighPart',ctypes.c_int32)]
    class DESC(ctypes.Structure):
        _fields_=[('Description',ctypes.c_wchar*128),('VendorId',ctypes.c_uint32),
            ('DeviceId',ctypes.c_uint32),('SubSysId',ctypes.c_uint32),('Revision',ctypes.c_uint32),
            ('DedicatedVideoMemory',ctypes.c_size_t),('DedicatedSystemMemory',ctypes.c_size_t),
            ('SharedSystemMemory',ctypes.c_size_t),('AdapterLuid',LUID),('Flags',ctypes.c_uint32)]
    def method(ptr,index,result,*args):
        vtable=ctypes.cast(ptr,ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
        return ctypes.WINFUNCTYPE(result,ctypes.c_void_p,*args)(vtable[index])
    iid=(ctypes.c_ubyte*16).from_buffer_copy(uuid.UUID('770aae78-f26f-4dba-a829-253c83d1b387').bytes_le)
    factory=ctypes.c_void_p()
    create=ctypes.WinDLL('dxgi.dll').CreateDXGIFactory1
    create.argtypes=[ctypes.c_void_p,ctypes.POINTER(ctypes.c_void_p)];create.restype=ctypes.c_int32
    if create(ctypes.byref(iid),ctypes.byref(factory))<0:raise OSError('CreateDXGIFactory1 failed')
    output=[]
    try:
        for index in range(32):
            adapter=ctypes.c_void_p()
            code=method(factory,12,ctypes.c_int32,ctypes.c_uint32,ctypes.POINTER(ctypes.c_void_p))(factory,index,ctypes.byref(adapter))
            if code&0xffffffff==0x887A0002:break
            if code<0:raise OSError('EnumAdapters1 failed')
            try:
                desc=DESC()
                if method(adapter,10,ctypes.c_int32,ctypes.POINTER(DESC))(adapter,ctypes.byref(desc))<0:
                    raise OSError('GetDesc1 failed')
                if desc.Flags&2:continue
                output.append({'name':desc.Description,'vendor_id':desc.VendorId,
                    'luid':f'luid_0x{desc.AdapterLuid.HighPart&0xffffffff:08X}_0x{desc.AdapterLuid.LowPart:08X}',
                    'dedicated_total_bytes':desc.DedicatedVideoMemory,'shared_limit_bytes':desc.SharedSystemMemory})
            finally:method(adapter,2,ctypes.c_uint32)(adapter)
    finally:method(factory,2,ctypes.c_uint32)(factory)
    return output

WINDOWS_PROBE=r'''$ErrorActionPreference='Stop'
$ProgressPreference='SilentlyContinue'
[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)
$data=@{adapters=@();processes=@();memory=$null;errors=@()}
try{$data.adapters=@(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUAdapterMemory | Select-Object Name,DedicatedUsage,SharedUsage)}catch{$data.errors+='gpu_adapter_counters_unavailable'}
try{$data.processes=@(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUProcessMemory | Select-Object Name,DedicatedUsage,SharedUsage)}catch{$data.errors+='gpu_process_counters_unavailable'}
try{$data.memory=Get-CimInstance Win32_PerfFormattedData_PerfOS_Memory | Select-Object CommittedBytes,CommitLimit,PagesPersec}catch{$data.errors+='commit_counters_unavailable'}
$data | ConvertTo-Json -Depth 4 -Compress
'''

def command(args,timeout):
    return subprocess.run(args,stdin=subprocess.DEVNULL,capture_output=True,encoding='utf-8',
        errors='replace',timeout=timeout,creationflags=HIDDEN)

class ResourceSampler:
    def __init__(self,root):
        self.root=Path(root);self.lock=threading.Lock();self.raw=None;self.started=False
        self.shutdown=threading.Event();self.adapters=None;self.proc=None
        self.cpu_thread=None

    def start(self):
        with self.lock:
            if self.started:return
            self.started=True
            threading.Thread(target=self._loop,name='resource-sampler',daemon=True).start()

    def _loop(self):
        while not self.shutdown.is_set():
            began=time.monotonic()
            try:
                raw=self.collect()
                with self.lock:self.raw=raw
            except Exception:
                # A failed collection must become stale; never replace old observations with zeros.
                with self.lock:
                    if self.raw:self.raw['errors']=['resource_collection_failed']
            self.shutdown.wait(max(.5,5-(time.monotonic()-began)))

    def collect(self):
        raw={'sampled_at':datetime.now().astimezone().isoformat(),'sampled_monotonic':time.monotonic(),
            'errors':[],'adapters':[],'windows':{},'nvidia':[]}
        cpu=psutil.cpu_percent(None)
        raw['cpu_percent']=cpu if self.cpu_thread==threading.get_ident() else None
        self.cpu_thread=threading.get_ident()
        if self.adapters is None:
            try:self.adapters=dxgi_adapters()
            except Exception:raw['errors'].append('dxgi_capacity_unavailable')
        raw['adapters']=self.adapters or []
        if os.name=='nt':
            try:
                encoded=base64.b64encode(WINDOWS_PROBE.encode('utf-16le')).decode()
                proc=command(['powershell.exe','-NoProfile','-NonInteractive','-EncodedCommand',encoded],8)
                if proc.returncode:raise ValueError('windows_counter_probe_failed')
                raw['windows']=json.loads(proc.stdout.lstrip('\ufeff'))
                raw['errors'].extend(raw['windows'].get('errors',[]))
            except (OSError,ValueError,subprocess.TimeoutExpired):raw['errors'].append('windows_counters_unavailable')
        try:
            proc=command(['nvidia-smi','--query-gpu=index,name,memory.used,memory.total,memory.free,utilization.gpu,temperature.gpu',
                '--format=csv,noheader,nounits'],4)
            if proc.returncode:raise ValueError('nvidia_query_failed')
            for row in csv.reader(proc.stdout.splitlines()):
                if len(row)!=7:continue
                def number(item):
                    try:return float(item.strip())
                    except ValueError:return None
                raw['nvidia'].append(dict(index=number(row[0]),name=row[1].strip(),used_mib=number(row[2]),
                    total_mib=number(row[3]),free_mib=number(row[4]),utilization_percent=number(row[5]),
                    temperature_c=number(row[6]),source='nvidia-smi'))
        except (OSError,ValueError,subprocess.TimeoutExpired):raw['errors'].append('nvidia_smi_unavailable')
        return raw

    def snapshot(self,service_pid=None):
        self.start()
        with self.lock:raw=copy.deepcopy(self.raw)
        detail=gpu_snapshot(raw,service_pid,time.monotonic())
        vm=psutil.virtual_memory()
        windows=(raw or {}).get('windows',{})
        commit=windows.get('memory') or {}
        committed,limit=commit.get('CommittedBytes'),commit.get('CommitLimit')
        cpu=(raw or {}).get('cpu_percent')
        cpu_metrics={'utilization_percent':cpu,'logical_cores':psutil.cpu_count(),
            'physical_cores':psutil.cpu_count(logical=False),'source':'psutil','sampling':'between background samples'}
        memory={'total_mib':mib(vm.total),'used_mib':mib(vm.total-vm.available),'available_mib':mib(vm.available),
            'used_percent':vm.percent,'committed_mib':mib(committed),'commit_limit_mib':mib(limit),
            'commit_used_percent':round(100*committed/limit,2) if committed is not None and limit else None,
            'commit_state':'ok' if committed is not None else 'unavailable',
            'source':'psutil physical memory / Windows Memory commit counters',
            'note':'Commit includes memory backed by RAM or pagefile; shared GPU memory is part of system RAM.'}
        service={'pid':service_pid,'state':'service_not_running','rss_mib':None,'private_mib':None,'cpu_percent':None,
            'uptime_seconds':None,'thread_count':None,'source':'psutil'}
        if service_pid:
            try:
                if self.proc is None or self.proc.pid!=service_pid or not self.proc.is_running():
                    self.proc=psutil.Process(service_pid);self.proc.cpu_percent(None);fresh=True
                else:fresh=False
                with self.proc.oneshot():
                    info=self.proc.memory_info()
                    service.update(state='ok',rss_mib=mib(info.rss),private_mib=mib(getattr(info,'private',None)),
                        cpu_percent=None if fresh else self.proc.cpu_percent(None),
                        uptime_seconds=round(time.time()-self.proc.create_time(),1),thread_count=self.proc.num_threads())
            except psutil.Error:service['state']='unavailable'
        else:self.proc=None
        disks=[]
        for drive in sorted(set([self.root.anchor,Path(os.environ.get('SystemRoot',str(self.root))).anchor])):
            if not drive:continue
            try:
                usage=psutil.disk_usage(drive)
                disks.append({'volume':drive,'total_mib':mib(usage.total),'used_mib':mib(usage.used),
                    'free_mib':mib(usage.free),'used_percent':usage.percent,'state':'ok'})
            except OSError:disks.append({'volume':drive,'state':'unavailable'})
        nvidia=(raw or {}).get('nvidia',[])
        return dict(detail,schema_version=2,ram_used_percent=vm.percent,ram_available_mib=round(vm.available/MIB),
            gpu=nvidia[0] if nvidia else None,memory=memory,cpu=cpu_metrics,service_process=service,disks=disks,
            device={'hostname':socket.gethostname(),'uptime_seconds':round(time.time()-psutil.boot_time(),1)},
            torch_memory={'state':'unavailable','allocated_mib':None,'reserved_mib':None,
                'reason':'Requires measurements inside the inference process; device counters cannot separate tensors from cache.'})

if __name__=='__main__':
    sampler=ResourceSampler(Path(__file__).parent)
    sampler.raw=sampler.collect()
    print(json.dumps(sampler.snapshot(),ensure_ascii=False,indent=2))
