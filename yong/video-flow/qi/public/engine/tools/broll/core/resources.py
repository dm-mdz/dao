"""显卡、磁盘与“让路”程序的状态，后台每 10 秒刷新一次，界面和建库任务都读这里。"""
import re
import csv
import io
import os
import shutil
import subprocess
import threading
import time
from pathlib import Path

NOWIN = 0x08000000 if os.name == 'nt' else 0      # CREATE_NO_WINDOW：后台查询不弹黑框


def _run(cmd, timeout=8):
    try:
        return subprocess.run(cmd, capture_output=True, stdin=subprocess.DEVNULL, text=True, encoding='utf-8', errors='replace',
                              timeout=timeout, creationflags=NOWIN).stdout
    except (OSError, subprocess.TimeoutExpired):
        return ''


def gpu_info():
    out = _run(['nvidia-smi', '--query-gpu=name,memory.total,memory.used,utilization.gpu,temperature.gpu',
                '--format=csv,noheader,nounits'])
    gpus = []
    for row in csv.reader(io.StringIO(out)):
        if len(row) >= 5:
            name, tot, used, util, temp = [x.strip() for x in row[:5]]
            gpus.append({'name': name, 'total_gb': round(float(tot) / 1024, 1), 'used_gb': round(float(used) / 1024, 1),
                         'util': int(util) if util.isdigit() else None, 'temp': int(temp) if temp.isdigit() else None})
    procs = []
    out = _run(['nvidia-smi', '--query-compute-apps=pid,process_name,used_memory', '--format=csv,noheader,nounits'])
    for row in csv.reader(io.StringIO(out)):
        if len(row) >= 3:
            mem = row[2].strip()
            procs.append({'pid': int(row[0]), 'name': Path(row[1].strip()).name,
                          'used_gb': round(float(mem) / 1024, 2) if mem.replace('.', '').isdigit() else None})
    return {'gpus': gpus, 'procs': procs}


def running_processes(need_cmdline=False):
    """返回 {exe 小写: [命令行…]}。只有让路规则里写了“exe:关键词”时才取命令行（较慢）。"""
    found = {}
    if os.name == 'nt':
        if need_cmdline:
            out = _run(['powershell', '-NoProfile', '-Command',
                        'Get-CimInstance Win32_Process | ForEach-Object { $_.Name + "`t" + $_.WorkingSetSize + "`t" + $_.CommandLine }'], timeout=15)
            for line in out.splitlines():
                name, _, rest = line.partition('\t')
                ws, _, cmd = rest.partition('\t')
                if ws.strip().isdigit() and int(ws) < 2048 * 1024:   # 僵尸进程，见下面 tasklist 分支的说明
                    continue
                found.setdefault(name.strip().lower(), []).append(cmd)
        else:
            out = _run(['tasklist', '/fo', 'csv', '/nh'])
            for row in csv.reader(io.StringIO(out)):
                if row:
                    # 2026-10-28：内存不到 2 MB 的是已退出、只剩进程对象的僵尸（实测 AfterFX 僵尸 276 K、句柄 0，被别的进程握着杀不掉，也不占显存），
                    # 不算“开着”，否则建库会一直让路。真开着的 AE/达芬奇/PR 至少几百 MB。
                    kb = re.sub(r'\D', '', row[4]) if len(row) > 4 else ''
                    if kb and int(kb) < 2048:
                        continue
                    found.setdefault(row[0].strip().lower(), []).append('')
    else:
        out = _run(['ps', '-eo', 'comm=,args='])
        for line in out.splitlines():
            parts = line.strip().split(None, 1)
            if parts:
                found.setdefault(parts[0].lower(), []).append(parts[1] if len(parts) > 1 else '')
    return found


def dir_size(path):
    total = 0
    for root, _, files in os.walk(path):
        for f in files:
            try:
                total += os.path.getsize(os.path.join(root, f))
            except OSError:
                pass
    return total


class Resources:
    def __init__(self, cfg, events=None, every=10):
        self.cfg, self.events, self.every = cfg, events, every
        self.snapshot = {}
        self.lock = threading.Lock()
        self._stop = threading.Event()
        self.refresh()
        threading.Thread(target=self._loop, daemon=True, name='resources').start()

    def yield_blockers(self, procs=None):
        """当前开着、需要让路的程序名列表。"""
        rules = [r for r in self.cfg.settings.get('yield_apps', []) if r.get('on')]
        if not rules:
            return []
        procs = procs if procs is not None else running_processes(any(':' in r['exe'] for r in rules))
        hits = []
        for r in rules:
            exe, _, key = r['exe'].partition(':')
            cmds = procs.get(exe.lower())
            if cmds is None:
                continue
            if key and not any(key.lower() in (c or '').lower() for c in cmds):
                continue
            hits.append(r.get('name') or exe)
        return hits

    def refresh(self):
        rules = [r for r in self.cfg.settings.get('yield_apps', []) if r.get('on')]
        procs = running_processes(any(':' in r['exe'] for r in rules))
        cache_bytes = dir_size(self.cfg.cache) if self.cfg.cache.exists() else 0
        disk = shutil.disk_usage(self.cfg.cache if self.cfg.cache.exists() else self.cfg.lib)
        snap = {'t': time.time(), 'gpu': gpu_info(), 'blockers': self.yield_blockers(procs),
                'cache': {'used_gb': round(cache_bytes / 1e9, 1), 'limit_gb': self.cfg.settings['cache_limit_gb'], 'path': str(self.cfg.cache)},
                'disk': {'free_gb': round(disk.free / 1e9, 1), 'total_gb': round(disk.total / 1e9, 1)}}
        with self.lock:
            changed = snap['blockers'] != self.snapshot.get('blockers')
            self.snapshot = snap
        if self.events:
            self.events.publish('resources', snap)
            if changed:
                self.events.publish('yield', {'blockers': snap['blockers']})
        return snap

    def _loop(self):
        while not self._stop.wait(self.every):
            try:
                self.refresh()
            except Exception as e:        # 监控失败不影响服务
                if self.events:
                    self.events.publish('error', {'where': 'resources', 'error': str(e)})

    def close(self):
        self._stop.set()
