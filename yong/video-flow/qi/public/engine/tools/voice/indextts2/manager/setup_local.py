"""Create local credentials without printing them. Safe to rerun."""
import hashlib
import json
import secrets
from pathlib import Path

work = Path(__file__).resolve().parent
root = work.parent
key = work / 'access-token.txt'
if not key.exists():
    key.write_text(secrets.token_urlsafe(48) + '\n', encoding='utf-8')
config = work / 'manager-config.json'
if not config.exists():
    # 监听地址：默认只给本机用；要让局域网其他设备访问，设环境变量 INDEXTTS_HOST=本机局域网 IP，
    # INDEXTTS_ALLOW=允许访问的网段（逗号分隔，例如 <LAN_CIDR>），再按需开防火墙（Enable-Manager-LAN）。
    import os
    host = os.environ.get('INDEXTTS_HOST', '127.0.0.1')
    allow = [n.strip() for n in os.environ.get('INDEXTTS_ALLOW', '').split(',') if n.strip()] + ['127.0.0.0/8']
    reference = root / 'data/recordings_v1/reference.wav'
    expected = hashlib.sha256(reference.read_bytes()).hexdigest()   # 记下本机参考音频的指纹，之后换了文件服务会拒绝启动
    config.write_text(json.dumps({
        'root': str(root), 'host': host, 'tts_port': 7860, 'manager_port': 7861,
        'allowed_networks': allow,
        'token_file': str(key), 'reference_sha256': expected,
    }, indent=2), encoding='utf-8')
print('Local configuration and access key are ready; key is not printed.')
