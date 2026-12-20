#!/usr/bin/env python3
"""整片配音（IndexTTS2 Gradio 客户端）：按 tts_lines.json 逐段生成（Match prompt audio）。

用法：
  python3 tts_gen.py <tts_lines.json> <输出目录> <遍号 a|b|c...> [只做的段 P01,P02] \\
      --binding <声音绑定.json> [--endpoint <http://host:port>] [--retry]
  （也兼容 --channel <频道名>，按本机配置 channel_assets/<频道>/声音/声音绑定.json 解析）

说明：
- 本脚本仅支持 IndexTTS2 Gradio 协议（/gradio_api/info、/gradio_api/upload、/gradio_api/call/gen_single）；
  若使用其他本地 48 kHz 配音引擎，请调用对应引擎目录脚本。
- 未传 --endpoint 时从本机配置 services.tts 读取服务地址。配音时显卡建议独占（先关达芬奇）。
- 输出 <输出目录>/<段>_<遍>.wav，已存在跳过；每条写一行 JSON 日志（event_id、耗时）。
- 保留 Codex 测试 F07/F09/F12 安全语义：参考音频唯一文件名上传并回读 SHA256 核对；
  提交后先记 event_id；状态不明或失败默认不自动重发（加 --retry 才重发）。
"""
import argparse
import hashlib
import json
import sys
import time
import urllib.error
import urllib.request
import uuid
from pathlib import Path
from typing import Any, Dict, Optional, Sequence, Tuple


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description='整片配音（IndexTTS2 Gradio 客户端）：按 tts_lines.json 逐段生成 WAV'
    )
    ap.add_argument('tts_lines', type=Path, help='台词 JSON 路径（tts_lines.json）')
    ap.add_argument('outdir', type=Path, help='输出目录')
    ap.add_argument('take', help='遍号（如 a / b / c）')
    ap.add_argument('only', nargs='?', default='', help='仅生成的段号，逗号分隔（如 P01,P02）')
    ap.add_argument(
        '--endpoint',
        default='',
        help='IndexTTS2 Gradio 服务地址（不填则读本机配置 services.tts）',
    )
    src_group = ap.add_mutually_exclusive_group(required=True)
    src_group.add_argument(
        '--binding',
        type=Path,
        default=None,
        help='声音绑定 JSON 路径（含参考音频与参数，与 --channel 二选一）',
    )
    src_group.add_argument(
        '--channel',
        default='',
        help='兼容旧参：按本机配置 channel_assets/<频道>/声音/声音绑定.json 解析（与 --binding 二选一）',
    )
    ap.add_argument(
        '--retry',
        action='store_true',
        help='允许重发上次提交情况不明或失败的段',
    )
    return ap


def _load_paths_helpers():
    tools_dir = str(Path(__file__).resolve().parent.parent)
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    from paths import P as vp
    from paths import url as vu
    return vp, vu


def resolve_endpoint(endpoint_arg: str) -> str:
    if endpoint_arg:
        return endpoint_arg.rstrip('/')
    _, vu = _load_paths_helpers()
    return vu('tts').rstrip('/')


def resolve_binding(
    binding_arg: Optional[Path],
    channel_arg: str,
) -> Tuple[Path, Dict[str, Any], Path]:
    if binding_arg is not None:
        binding_path = binding_arg
    elif channel_arg:
        vp, _ = _load_paths_helpers()
        binding_path = Path(vp('channel_assets', channel_arg)) / '声音' / '声音绑定.json'
    else:
        raise ValueError('必须指定 --binding <声音绑定.json> 或 --channel <频道名>（二者选一）')

    if not binding_path.is_file():
        raise FileNotFoundError(f'找不到声音绑定文件：{binding_path}')

    bind = json.loads(binding_path.read_text(encoding='utf-8-sig'))
    ref_raw = Path(bind['参考音频'])
    ref_path = ref_raw if ref_raw.is_absolute() else (binding_path.parent / ref_raw)
    return binding_path, bind, ref_path


def build_opener() -> urllib.request.OpenerDirector:
    return urllib.request.build_opener(urllib.request.ProxyHandler({}))


def http_get(opener: urllib.request.OpenerDirector, base_url: str, path: str, timeout: int = 30) -> bytes:
    with opener.open(base_url + path, timeout=timeout) as resp:
        return resp.read()


def upload_reference(
    opener: urllib.request.OpenerDirector,
    base_url: str,
    ref_file: Path,
) -> Dict[str, Any]:
    """上传参考音频：唯一文件名避开 Gradio 同名缓存（F12），上传后回读 SHA256 核对（F09）。"""
    data = Path(ref_file).read_bytes()
    want = hashlib.sha256(data).hexdigest()
    boundary = uuid.uuid4().hex
    name = f'ref_{want[:8]}_{boundary[:8]}.wav'
    header = (
        f'--{boundary}\r\n'
        f'Content-Disposition: form-data; name="files"; filename="{name}"\r\n'
        f'Content-Type: audio/wav\r\n\r\n'
    ).encode('utf-8')
    body = header + data + f'\r\n--{boundary}--\r\n'.encode('utf-8')
    req = urllib.request.Request(
        base_url + '/gradio_api/upload',
        data=body,
        headers={'Content-Type': f'multipart/form-data; boundary={boundary}'},
    )
    with opener.open(req, timeout=60) as resp:
        paths = json.loads(resp.read())

    got = None
    last_err = ''
    for _ in range(15):
        try:
            with opener.open(base_url + '/gradio_api/file=' + paths[0], timeout=30) as resp:
                got = hashlib.sha256(resp.read()).hexdigest()
            if got == want:
                break
        except (urllib.error.URLError, OSError) as exc:
            last_err = str(exc)
        time.sleep(1)

    if got != want:
        detail = f'（最后错误：{last_err}）' if last_err else ''
        raise SystemExit(
            f'参考音频上传后回读不一致（本地 {want[:12]}，服务端 {str(got)[:12]}）{detail}，不生成'
        )

    print(json.dumps({'reference_sha256': want, 'uploaded_as': name}, ensure_ascii=False), flush=True)
    return {'path': paths[0], 'meta': {'_type': 'gradio.FileData'}, 'orig_name': name}


def fetch_method_choice(opener: urllib.request.OpenerDirector, base_url: str) -> str:
    """探测 IndexTTS2 Gradio /gradio_api/info 并提取 Match prompt audio 选项；非 Gradio 协议明确报错。"""
    try:
        raw = http_get(opener, base_url, '/gradio_api/info', timeout=30)
        info = json.loads(raw)
        enum_vals = info['named_endpoints']['/gen_single']['parameters'][0]['type']['enum']
        for choice in enum_vals:
            low = choice.lower()
            if 'prompt' in low or 'same' in low or ('参考音' in choice and '情感' not in choice):
                return choice
        raise ValueError(f'未找到匹配参考音频的方法枚举：{enum_vals}')
    except (urllib.error.URLError, OSError, ValueError, KeyError, IndexError, TypeError) as exc:
        raise RuntimeError(
            f'IndexTTS2 Gradio 协议校验失败（{base_url}/gradio_api/info）：{exc}。'
            '本脚本仅支持 IndexTTS2 Gradio 接口；若服务为其他本地 48 kHz 配音引擎，请改用对应引擎脚本。'
        ) from exc


def stream_result(
    opener: urllib.request.OpenerDirector,
    base_url: str,
    event_id: str,
    out_path: Path,
    started_at: float,
) -> float:
    ev = ''
    buf = []
    with opener.open(base_url + '/gradio_api/call/gen_single/' + event_id, timeout=900) as resp:
        for raw in resp:
            line = raw.decode('utf-8').rstrip('\r\n')
            if line.startswith('event:'):
                ev = line[6:].strip()
            elif line.startswith('data:'):
                buf.append(line[5:].strip())
            elif not line:
                if ev == 'error':
                    raise RuntimeError('\n'.join(buf)[:300])
                if ev == 'complete':
                    payload = json.loads('\n'.join(buf))[0]
                    if isinstance(payload, dict):
                        payload = payload.get('value', payload)
                    out_path.parent.mkdir(parents=True, exist_ok=True)
                    tmp_path = out_path.with_suffix('.part')
                    with opener.open(payload['url'], timeout=120) as audio_resp:
                        tmp_path.write_bytes(audio_resp.read())
                    tmp_path.replace(out_path)
                    return round(time.time() - started_at, 1)
                ev = ''
                buf = []
    raise RuntimeError('no result')


def submit_and_generate(
    opener: urllib.request.OpenerDirector,
    base_url: str,
    params: Dict[str, Any],
    method: str,
    prompt: Dict[str, Any],
    text: str,
    out_path: Path,
    job_path: Path,
) -> Tuple[str, float]:
    """提交一次：拿到 event_id 先落盘再等结果（F07：响应不明不重复提交）。"""
    data = [
        method,
        prompt,
        text,
        None,
        0.8,
        *([0.0] * 8),
        '',
        False,
        params['max_text_tokens_per_segment'],
        True,
        params['top_p'],
        params['top_k'],
        params['temperature'],
        0.0,
        params['num_beams'],
        params['repetition_penalty'],
        params['max_mel_tokens'],
    ]
    req = urllib.request.Request(
        base_url + '/gradio_api/call/gen_single',
        data=json.dumps({'data': data}).encode('utf-8'),
        headers={'Content-Type': 'application/json'},
    )
    job_path.write_text(json.dumps({'state': 'submitting', 'time': time.time()}), encoding='utf-8')
    try:
        with opener.open(req, timeout=30) as resp:
            event_id = json.loads(resp.read())['event_id']
    except Exception as exc:
        err_payload = {'state': 'submit_unknown', 'error': str(exc)[:200]}
        job_path.write_text(json.dumps(err_payload, ensure_ascii=False), encoding='utf-8')
        raise
    job_path.write_text(json.dumps({'state': 'submitted', 'event_id': event_id}), encoding='utf-8')
    return event_id, stream_result(opener, base_url, event_id, out_path, time.time())


def main(argv: Optional[Sequence[str]] = None) -> int:
    """每段一个任务文件 <段>_<遍>.job.json。已有 wav 跳过；有 event_id 没 wav 先接着取结果；
    提交情况不明或取结果失败的段不自动重发，确认服务端没有在生成后加 --retry 重跑。
    """
    args = build_parser().parse_args(argv)
    base_url = resolve_endpoint(args.endpoint)
    _, bind, ref_path = resolve_binding(args.binding, args.channel)
    params = bind['参数']

    lines = json.loads(args.tts_lines.read_text(encoding='utf-8-sig'))
    outdir = args.outdir
    take = args.take
    only = {seg.strip() for seg in args.only.split(',') if seg.strip()} if args.only else None
    outdir.mkdir(parents=True, exist_ok=True)

    opener = build_opener()
    try:
        method = fetch_method_choice(opener, base_url)
    except RuntimeError as exc:
        print(str(exc), file=sys.stderr, flush=True)
        return 1

    prompt = upload_reference(opener, base_url, ref_path)
    left = []
    for item in lines:
        line_id = item['id']
        if only and line_id not in only:
            continue
        out_path = outdir / f'{line_id}_{take}.wav'
        job_path = outdir / f'{line_id}_{take}.job.json'
        if out_path.exists():
            continue
        state = json.loads(job_path.read_text(encoding='utf-8')) if job_path.exists() else {}
        try:
            if state.get('event_id') and not args.retry:
                event_id = state['event_id']
                secs = stream_result(opener, base_url, event_id, out_path, time.time())
            elif state and not args.retry:
                left.append(line_id)
                skip_msg = {
                    'id': line_id,
                    'skip': state.get('state'),
                    'note': '上次提交情况不明，不自动重发；确认后加 --retry',
                }
                print(json.dumps(skip_msg, ensure_ascii=False), flush=True)
                continue
            else:
                event_id, secs = submit_and_generate(
                    opener, base_url, params, method, prompt, item['spoken'], out_path, job_path
                )
        except Exception as exc:
            left.append(line_id)
            err_msg = {
                'id': line_id,
                'error': str(exc)[:200],
                'note': '记下，没有自动重发',
            }
            print(json.dumps(err_msg, ensure_ascii=False), flush=True)
            continue

        done_state = {'state': 'done', 'event_id': event_id, 'secs': secs}
        job_path.write_text(json.dumps(done_state), encoding='utf-8')
        done_log = {
            'id': line_id,
            'take': take,
            'event_id': event_id,
            'secs': secs,
            'chars': len(item['spoken']),
        }
        print(json.dumps(done_log, ensure_ascii=False), flush=True)

    if left:
        print(json.dumps({'unfinished': left}, ensure_ascii=False), flush=True)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
