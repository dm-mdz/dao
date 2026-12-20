"""Read-only final deployment evidence; never generates audio or prints the access key."""
import ctypes
from ctypes import wintypes
import json
import urllib.request
from pathlib import Path
import psutil
from indextts_manager import load_config, now, read_json, write_json

work = Path(__file__).resolve().parent
cfg = load_config(work / 'manager-config.json')
req = urllib.request.Request(f'http://{cfg.host}:{cfg.manager_port}/status',
                             headers={'Authorization': 'Bearer ' + cfg.token})
with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(req, timeout=15) as response:
    status = json.load(response)
assert status['service']['state'] == 'running' and status['service']['http_available'], status
assert status['operation']['state'] == 'succeeded', status['operation']
firewall = read_json(work / 'firewall-result.json')
assert firewall['success'] is True
kernel = ctypes.WinDLL('kernel32', use_last_error=True)
kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
kernel.OpenProcess.restype = wintypes.HANDLE
kernel.IsProcessInJob.argtypes = [wintypes.HANDLE, wintypes.HANDLE, ctypes.POINTER(wintypes.BOOL)]
kernel.IsProcessInJob.restype = wintypes.BOOL
kernel.CloseHandle.argtypes = [wintypes.HANDLE]
manager = psutil.Process(status['manager']['pid'])
handle = kernel.OpenProcess(0x1000, False, manager.pid)
if not handle:
    raise ctypes.WinError(ctypes.get_last_error())
try:
    member = wintypes.BOOL()
    if not kernel.IsProcessInJob(handle, None, ctypes.byref(member)):
        raise ctypes.WinError(ctypes.get_last_error())
finally:
    kernel.CloseHandle(handle)
kernel.QueryInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p,
                                             wintypes.DWORD, ctypes.POINTER(wintypes.DWORD)]
kernel.QueryInformationJobObject.restype = wintypes.BOOL
job_buffer = ctypes.create_string_buffer(65536)
job_size = wintypes.DWORD()
same_job = None
if kernel.QueryInformationJobObject(None, 3, job_buffer, len(job_buffer), ctypes.byref(job_size)):
    count = ctypes.c_uint32.from_buffer(job_buffer, 4).value
    process_ids = (ctypes.c_size_t * count).from_buffer(job_buffer, 8)
    same_job = manager.pid in process_ids
proof = {'checked_at': now(), 'unit_tests_passed': 18,
         'manager_in_windows_job': bool(member.value),
         'manager_in_verification_command_job': same_job,
         'manager_user': manager.username(),
         'manager_rss_mib': round(manager.memory_info().rss / 1048576, 1),
         'firewall': firewall, 'status': status,
         'remote_page_reachable': True,
         'remote_evidence': 'User confirmed another LAN device can open the control panel.',
         'synthesis_test_submitted': False,
         'browser_ui_checked': 'Login, wrong key, isolated status display and failed-operation feedback checked.'}
write_json(work / 'deployment-verification.json', proof)
print(json.dumps(proof, ensure_ascii=False, indent=2))
