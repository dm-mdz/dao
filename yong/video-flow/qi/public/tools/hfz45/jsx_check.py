"""AE 脚本（build<期>.jsx / lib<期>.jsx / run<期>.jsx）改动检查：改前留底 → 改完和改前对比 → 单文件体检。不开 AE。

起因：11-03 008 的 build8.jsx 在 10-31 加了一句行尾注释，把同一行后面的落位、旋转关键帧全写进了注释里，
AE 照常建完不报错，三张牌一直叠在画面中间不动，到 S7 才被画面岗发现。

用法（只用标准库，node 可选；Windows 用本机配置里的 msys_python 或 gpu_python，Linux/mac 用 python3）：
  1. 改前留底   python jsx_check.py snap <build8.jsx> [--tag s7fix]
                 → 同目录复制一份 build8_<tag>前_<月日>.jsx（已有同名就加时分），不改原文件
  2. 改完对比   python jsx_check.py diff <build8.jsx> [--before 留底文件|auto] [--expect 57-59,101]
                 → 列出每处改动（只改注释 / 改了代码）、被注释吞掉的代码句、--expect 以外的计划外改动、
                   改动落在哪个合成（G_<id>）要重渲；再对新文件做一遍体检。--before 默认 auto＝同目录
                   <文件名>_*.jsx 留底里和现在最接近的一份（输出第二行写明比的是哪份，不对就用 --before 指定）
  3. 体检       python jsx_check.py lint <文件或目录…>
                 → 行尾注释里像代码（吞代码）、整行注释掉的代码（确认是有意停用）、括号不配对、字符串没收尾、
                   node 在就做一遍语法解析（ExtendScript 的 #include/#target 行先当注释）
  render_gfx.ps1 渲之前会自动跑一遍 lint（结果 fx/G_v1/ae/jsx_check.txt，只记进 render.log，不拦渲染）。
  然后：AE 里建工程 → render_gfx.ps1 只重渲上面列出的合成 → 用 qa 的逐帧拼图看动作真的变了：
     python <engine_root>/tools/qa/frame_sheets.py grid --video <G_<id>_v1.mov> --frames 0-120 --out <自己的检查目录>

退出码：0 = 没有错误（可能有提示）；1 = 有错误（吞代码、计划外改动、括号不配对、语法错）；2 = 用法/文件问题。
所有判断都是给人看的候选：「整行注释掉的代码」「像代码」可能是有意的，看过写结论即可，不靠退出码硬拦。
"""
import argparse
import difflib
import json
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

CODE_LIKE = [
    (re.compile(r'\b(?:var|let|const)\s+[A-Za-z_$][\w$]*\s*='), '变量定义'),
    (re.compile(r'[A-Za-z_$][\w$.]*\s*\((?:[^()]|\([^()]*\))*\)\s*;'), '函数调用;'),
    (re.compile(r'[A-Za-z_$][\w$.\]\[\'"]*\s*(?:[+\-*/]?=)(?!=)\s*[^=;，。]+;'), '赋值;'),
    (re.compile(r'\b(?:if|for|while)\s*\(.*\)\s*\{'), 'if/for/while {'),
    (re.compile(r'^\s*\}\s*(?:else\b|\)|;|$)'), '收尾括号'),
]
PREPROC = re.compile(r'^\s*#(?:include|includepath|target|targetengine|script|strict|engine)\b')
SECTION = [re.compile(p) for p in (r'\bwant\(\s*"([^"]+)"\s*\)', r'\bmk\(\s*"([^"]+)"', r'newComp\([^,]+,\s*"G_([^"]+)"')]
GEN_DEF = re.compile(r'\bfunction\s+([A-Za-z_$][\w$]*)\s*\(\s*id\b')   # comp generators: function flipComp(id, ...)
FUNC = re.compile(r'\bfunction\s+([A-Za-z_$][\w$]*)\s*\(')
REGEX_BEFORE = set('(,=:[!&|?{};+-*%<>~^')
REGEX_WORDS = {'return', 'typeof', 'case', 'in', 'of', 'new', 'delete', 'void', 'throw', 'else', 'do'}


# ------------------------------------------------------------------ scanning
def read(path):
    raw = Path(path).read_bytes()
    for enc in ('utf-8-sig', 'gb18030'):
        try:
            return raw.decode(enc)
        except UnicodeDecodeError:
            continue
    return raw.decode('utf-8', 'replace')


def scan(src):
    """Split every line into code / masked code (string+regex insides blanked) / comment text.

    Returns (lines, problems): lines = [{'code', 'mask', 'cmt', 'cmt_kind'}], problems = unterminated strings."""
    lines, problems = [], []
    code, mask, cmt, kind = [], [], [], None
    state, tail, i, n, ln = None, '', 0, len(src), 1

    def push():
        nonlocal code, mask, cmt, kind
        lines.append({'code': ''.join(code), 'mask': ''.join(mask), 'cmt': ''.join(cmt), 'cmt_kind': kind})
        code, mask, cmt, kind = [], [], [], ('block' if state == 'block' else None)

    while i < n:
        ch = src[i]
        if ch == '\n':
            if state in ("'", '"'):
                problems.append({'line': ln, 'kind': '字符串没收尾', 'text': ''.join(code).strip()[:80]})
                state = None
            if state in ('regex', 'rclass'):
                state = None
            if state == 'line':
                state = None
            push(); ln += 1; i += 1
            continue
        if ch == '\r':
            i += 1; continue
        if state == 'block':
            if src.startswith('*/', i):
                cmt.append('*/'); i += 2; state = None; continue
            cmt.append(ch); i += 1; continue
        if state == 'line':
            cmt.append(ch); i += 1; continue
        if state in ("'", '"', '`'):
            code.append(ch)
            if ch == '\\' and i + 1 < n and src[i + 1] != '\n':
                code.append(src[i + 1]); mask.append('__'); i += 2; continue
            if ch == state:
                state = None; mask.append(ch)
            else:
                mask.append('_')
            i += 1; continue
        if state in ('regex', 'rclass'):
            code.append(ch); mask.append('_')
            if ch == '\\' and i + 1 < n and src[i + 1] != '\n':
                code.append(src[i + 1]); mask.append('_'); i += 2; continue
            if state == 'regex' and ch == '[':
                state = 'rclass'
            elif state == 'rclass' and ch == ']':
                state = 'regex'
            elif state == 'regex' and ch == '/':
                state = None; tail = (tail + 'r')[-40:]
            i += 1; continue
        if src.startswith('//', i):
            state = 'line'; kind = kind or 'line'; cmt.append(''); i += 2; continue
        if src.startswith('/*', i):
            state = 'block'; kind = kind or 'block'; i += 2; continue
        if ch in '\'"`':
            state = ch; code.append(ch); mask.append(ch); i += 1; continue
        if ch == '/':
            t = tail.rstrip()
            word = re.search(r'([A-Za-z_$][\w$]*)$', t)
            if not t or t[-1] in REGEX_BEFORE or (word and word.group(1) in REGEX_WORDS):
                state = 'regex'; code.append(ch); mask.append('_'); i += 1; continue
        code.append(ch); mask.append(ch); tail = (tail + ch)[-40:]
        i += 1
    push()
    return lines, problems


def code_like(text):
    hits = [lab for rx, lab in CODE_LIKE if rx.search(text)]
    return hits


def brackets(lines):
    pairs, stack = {')': '(', ']': '[', '}': '{'}, []
    for ln, L in enumerate(lines, 1):
        for col, ch in enumerate(L['mask'], 1):
            if ch in '([{':
                stack.append((ch, ln, col))
            elif ch in ')]}':
                if not stack or stack[-1][0] != pairs[ch]:
                    return {'line': ln, 'kind': '括号不配对', 'text': f'第 {ln} 行第 {col} 列多了 {ch}' +
                            (f'（前面未闭合的 {stack[-1][0]} 在第 {stack[-1][1]} 行）' if stack else '')}
                stack.pop()
    if stack:
        ch, ln, col = stack[-1]
        return {'line': ln, 'kind': '括号不配对', 'text': f'第 {ln} 行第 {col} 列的 {ch} 到文件末尾都没闭合（共 {len(stack)} 个未闭合）'}
    return None


NODE_JS = r"""
const fs=require('fs'),vm=require('vm');const f=process.argv[1];
let s=fs.readFileSync(f,'utf8').replace(/^\uFEFF/,'');
s=s.split(/\r?\n/).map(l=>/^\s*#(include|includepath|target|targetengine|script|strict|engine)\b/.test(l)?'//'+l:l).join('\n');
try{new vm.Script(s,{filename:'x.jsx'});console.log('OK');}
catch(e){const m=(e.stack||'').match(/x\.jsx:(\d+)/);console.log('ERR\t'+(m?m[1]:'0')+'\t'+e.message);}
"""


def node_syntax(path):
    node = shutil.which('node')
    if not node:
        try:
            _td = str(Path(__file__).resolve().parent.parent)
            if _td not in sys.path:
                sys.path.insert(0, _td)
            from paths import P as _VP
            cand = _VP('node_exe')
            if cand and Path(cand).exists():
                node = cand
        except Exception:
            pass
    if not node:
        return None, 'node 不在，跳过语法解析'
    r = subprocess.run([node, '-e', NODE_JS, str(path)], capture_output=True)
    out = r.stdout.decode('utf-8', 'replace').strip()
    if out.startswith('OK'):
        return None, 'node 语法解析通过'
    if out.startswith('ERR'):
        _, ln, msg = (out.split('\t', 2) + ['', ''])[:3]
        return {'line': int(ln or 0), 'kind': '语法错', 'text': msg}, 'node 语法解析报错'
    return None, 'node 语法解析没跑成：' + (r.stderr.decode('utf-8', 'replace').strip()[:200])


def lint(path, use_node=True):
    src = read(path)
    lines, problems = scan(src)
    errors, hints = list(problems), []
    for ln, L in enumerate(lines, 1):
        c = L['cmt'].strip()
        if not c or L['cmt_kind'] != 'line':
            continue
        hit = code_like(c)
        if not hit:
            continue
        if L['code'].strip():
            hints.append({'line': ln, 'kind': '行尾注释里像代码', 'why': '、'.join(hit),
                          'text': c[:160], 'note': '这一行 // 后面的代码不会执行（008 build8.jsx 第 57 行就是这样吞掉了关键帧）'})
        else:
            hints.append({'line': ln, 'kind': '整行注释掉的代码', 'why': '、'.join(hit), 'text': c[:160],
                          'note': '确认是有意停用'})
    b = brackets(lines)
    if b:
        errors.append(b)
    syn, syn_note = node_syntax(path) if use_node else (None, '没做语法解析（--no-node）')
    if syn:
        errors.append(syn)
    return {'file': str(path), 'lines': len(lines), 'errors': errors, 'hints': hints, 'syntax': syn_note}


# ------------------------------------------------------------------ diff
def norm(s):
    return re.sub(r'\s+', '', s)


def statements(code):
    out = []
    for part in re.split(r';', code):
        p = norm(part)
        if len(p) >= 4 and re.search(r'[(=]', p):
            out.append(p)
    return out


def section_of(lines_raw, ln):
    """Comps a line belongs to, and the function it sits in.

    Walks up from line ln: want("x") / mk("x") / newComp(.., "G_x") -> comp x; a call of a comp generator
    such as quoteComp("king", ...) (possibly the start of a multi-line call) -> comp king; the definition
    of a generator (function flipComp(id, ...)) -> every comp the file builds with it."""
    gens = {m.group(1) for t in lines_raw for m in [GEN_DEF.search(t)] if m}
    comps = func = None
    for k in range(ln - 1, -1, -1):
        t = lines_raw[k]
        if func is None:
            m = FUNC.search(t)
            if m:
                func = m.group(1)
        if comps is None:
            m = GEN_DEF.search(t)
            if m:
                rx = re.compile(r'(?<![\w$.])' + re.escape(m.group(1)) + r'\(\s*"([^"]+)"')
                comps = sorted({c.group(1) for x in lines_raw for c in rx.finditer(x)})
            else:
                for rx in SECTION:
                    m = rx.search(t)
                    if m:
                        comps = [m.group(1)]; break
                if comps is None and gens:
                    m = re.search(r'(?<![\w$.])(' + '|'.join(map(re.escape, gens)) + r')\(\s*"([^"]+)"', t)
                    if m:
                        comps = [m.group(2)]
        if comps is not None and func:
            break
    return comps or [], func


def callers(folder, names, skip):
    """For functions changed in a lib file: which comps in the build files of the same folder call them."""
    hit = {}
    for f in sorted(Path(folder).glob('build*.jsx')):
        if f.resolve() == Path(skip).resolve() or is_backup(f):
            continue
        raw = read(f).splitlines()
        for ln, t in enumerate(raw, 1):
            for nm in names:
                if re.search(r'\b' + re.escape(nm) + r'\s*\(', t) and not FUNC.search(t):
                    cs, _ = section_of(raw, ln)
                    hit.setdefault(nm, set()).update(cs)
    return {k: sorted(v) for k, v in hit.items()}


def is_backup(p):
    s = Path(p).stem
    return '前' in s or s.endswith(('_orig', '_bak')) or re.search(r'_bak\d*$|\.bak', s) is not None


def auto_before(path):
    """The backup to compare with: of the same-folder <name>_*.jsx copies, the one closest to the current file
    (fewest differing lines; newest on a tie). Not by date alone: copies made with cp -p / Copy-Item keep the
    source's date, so several backups can share one time."""
    p = Path(path)
    cands = [f for f in p.parent.glob(p.stem + '_*' + p.suffix) if f.resolve() != p.resolve()]
    if not cands:
        return None
    cur = read(p).splitlines()

    def score(f):
        return (difflib.SequenceMatcher(None, read(f).splitlines(), cur, autojunk=False).ratio(), f.stat().st_mtime)
    return max(cands, key=score)


def ranges(spec):
    out = set()
    for part in str(spec).replace('，', ',').split(','):
        part = part.strip()
        if not part:
            continue
        if '-' in part:
            a, b = part.split('-', 1); out |= set(range(int(a), int(b) + 1))
        else:
            out.add(int(part))
    return out


def diff(after, before, expect=None, use_node=True):
    a_src, b_src = read(after), read(before)
    a_raw, b_raw = a_src.splitlines(), b_src.splitlines()
    a_lines, _ = scan(a_src)
    b_lines, _ = scan(b_src)
    sm = difflib.SequenceMatcher(None, b_raw, a_raw, autojunk=False)
    hunks, errors = [], []
    comps, funcs = set(), set()
    for tag, i1, i2, j1, j2 in sm.get_opcodes():
        if tag == 'equal':
            continue
        old_code = ' '.join(L['code'] for L in b_lines[i1:i2])
        new_code = ' '.join(L['code'] for L in a_lines[j1:j2])
        old_cmt = ' '.join(L['cmt'] for L in b_lines[i1:i2])
        new_cmt = ' '.join(L['cmt'] for L in a_lines[j1:j2])
        code_changed = norm(old_code) != norm(new_code)
        swallowed = []
        if code_changed:
            new_code_n, new_cmt_n, old_cmt_n = norm(new_code), norm(new_cmt), norm(old_cmt)
            for st in statements(old_code):
                if st not in new_code_n and st in new_cmt_n and st not in old_cmt_n:
                    swallowed.append(st)
        h = {'old': [i1 + 1, i2], 'new': [j1 + 1, j2], 'type': '改了代码' if code_changed else '只改注释/空白',
             'before': b_raw[i1:i2], 'after': a_raw[j1:j2]}
        if swallowed:
            h['swallowed'] = swallowed
            errors.append({'line': j1 + 1, 'kind': '注释吞代码',
                           'text': f'改前是代码、改后在注释里的 {len(swallowed)} 句：' + ' | '.join(s[:70] for s in swallowed)})
        if expect is not None:
            if j2 > j1:
                outside = [ln for ln in range(j1 + 1, j2 + 1) if ln not in expect]
            else:  # pure deletion: allowed when the line before or after the gap is planned
                outside = [] if (j1 in expect or j1 + 1 in expect) else [j1 + 1]
            if outside:
                h['unplanned'] = outside
                errors.append({'line': outside[0], 'kind': '计划外改动',
                               'text': f'新文件第 {outside[0]}' + (f'–{outside[-1]}' if len(outside) > 1 else '') +
                                       f' 行不在 --expect 里（{h["type"]}）'})
        if code_changed:
            hc = set()
            for ln in range(j1 + 1, max(j2, j1 + 1) + 1):
                cs, func = section_of(a_raw, min(ln, len(a_raw)))
                hc.update(cs)
                if func:
                    funcs.add(func)
            comps |= hc
            h['comps'] = sorted(hc)
        hunks.append(h)
    is_lib = Path(after).stem.lower().startswith('lib')
    users = callers(Path(after).parent, sorted(funcs), after) if is_lib and funcs else {}
    rep = lint(after, use_node)
    rep['errors'] = errors + rep['errors']
    changed_lines = {ln for h in hunks for ln in range(h['new'][0], h['new'][1] + 1)}
    rep['hints'] = [x for x in rep['hints'] if x['line'] in changed_lines or x['kind'] == '行尾注释里像代码']
    rep.update({'before': str(before), 'hunks': hunks,
                'summary': {'hunks': len(hunks), 'code_hunks': sum(h['type'] == '改了代码' for h in hunks),
                            'comment_only': sum(h['type'] != '改了代码' for h in hunks),
                            'lines_before': len(b_raw), 'lines_after': len(a_raw)},
                'rerender': sorted(set(comps) | {c for v in users.values() for c in v}),
                'lib_functions_changed': sorted(funcs) if is_lib else [], 'lib_callers': users})
    return rep


# ------------------------------------------------------------------ output
def show(rep, mode):
    out = []
    if mode == 'diff':
        s = rep['summary']
        out.append(f"== diff {rep['file']}\n   对比 {rep['before']}\n   {s['hunks']} 处改动：改代码 {s['code_hunks']}、只改注释 {s['comment_only']}；"
                   f"行数 {s['lines_before']} → {s['lines_after']}")
        for h in rep['hunks']:
            o, n = h['old'], h['new']
            where = f"改前 {o[0]}" + (f"–{o[1]}" if o[1] > o[0] else '') + f" → 改后 {n[0]}" + (f"–{n[1]}" if n[1] > n[0] else '')
            extra = (f"  合成 {','.join('G_' + c for c in h['comps'])}" if h.get('comps') else '')
            out.append(f"-- [{h['type']}] {where}{extra}")
            for t in h['before']:
                out.append('   - ' + t.strip()[:200])
            for t in h['after']:
                out.append('   + ' + t.strip()[:200])
        if rep['rerender']:
            out.append('要重渲并逐帧看动作的合成：' + '、'.join('G_' + c for c in rep['rerender']))
        if rep['lib_functions_changed']:
            out.append('lib 里改了的函数：' + '、'.join(rep['lib_functions_changed']) +
                       ('；调用它们的合成：' + '；'.join(f"{k} → {', '.join(v)}" for k, v in rep['lib_callers'].items())
                        if rep['lib_callers'] else '；同目录 build*.jsx 里没找到调用（用到它的合成都要重渲）'))
    else:
        out.append(f"== lint {rep['file']}（{rep['lines']} 行）")
    for e in rep['errors']:
        out.append(f"!! 错误 第 {e['line']} 行 {e['kind']}：{e['text']}")
    for x in rep['hints']:
        out.append(f"?? 提示 第 {x['line']} 行 {x['kind']}（{x['why']}）：{x['text'][:120]}  ← {x['note']}")
    out.append(f"   {rep['syntax']}；错误 {len(rep['errors'])}、提示 {len(rep['hints'])}")
    return '\n'.join(out)


def main(argv=None):
    try:
        sys.stdout.reconfigure(errors='replace')
    except Exception:
        pass
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='mode', required=True)
    s = sub.add_parser('snap', help='改前留底：复制成 <名>_<tag>前_<月日>.jsx')
    s.add_argument('file', type=Path)
    s.add_argument('--tag', default='改')
    d = sub.add_parser('diff', help='改完和留底对比 + 体检')
    d.add_argument('file', type=Path)
    d.add_argument('--before', default='auto', help='留底文件；auto = 同目录 <名>_*.jsx 里和现在最接近的一份')
    d.add_argument('--expect', help='计划要改的行（新文件行号），如 57-59,101；不给就不查计划外')
    d.add_argument('--json', type=Path)
    d.add_argument('--out', type=Path, help='同时把文字报告写进这个文件（UTF-8）')
    d.add_argument('--no-node', action='store_true')
    l = sub.add_parser('lint', help='体检文件或目录（目录里跳过留底文件）')
    l.add_argument('paths', nargs='+', type=Path)
    l.add_argument('--json', type=Path)
    l.add_argument('--out', type=Path, help='同时把文字报告写进这个文件（UTF-8）')
    l.add_argument('--no-node', action='store_true')
    l.add_argument('--with-backups', action='store_true', help='目录里连留底文件（名字带“前”、_orig、_bak）一起查')
    a = p.parse_args(argv)
    if a.mode == 'snap':
        if not a.file.exists():
            print(f'找不到 {a.file}', file=sys.stderr); return 2
        tgt = a.file.with_name(f'{a.file.stem}_{a.tag}前_{time.strftime("%m%d")}{a.file.suffix}')
        if tgt.exists():
            tgt = a.file.with_name(f'{a.file.stem}_{a.tag}前_{time.strftime("%m%d_%H%M%S")}{a.file.suffix}')
        shutil.copy2(a.file, tgt)
        print(f'留底：{tgt}')
        return 0
    if a.mode == 'diff':
        if not a.file.exists():
            print(f'找不到 {a.file}', file=sys.stderr); return 2
        before = auto_before(a.file) if a.before == 'auto' else Path(a.before)
        if not before or not before.exists():
            print(f'没有留底可比（{a.before}）：改前先跑 snap，或用 --before 指定', file=sys.stderr); return 2
        rep = diff(a.file, before, ranges(a.expect) if a.expect else None, not a.no_node)
        text = show(rep, 'diff')
        print(text)
        if a.out:
            a.out.write_text(text + '\n', encoding='utf-8')
        if a.json:
            a.json.write_text(json.dumps(rep, ensure_ascii=False, indent=1), encoding='utf-8')
        return 1 if rep['errors'] else 0
    files = []
    for x in a.paths:
        if x.is_dir():
            files += [f for f in sorted(x.glob('*.jsx')) if a.with_backups or not is_backup(f)]
        elif x.exists():
            files.append(x)
        else:
            print(f'找不到 {x}', file=sys.stderr); return 2
    reps = [lint(f, not a.no_node) for f in files]
    text = '\n'.join(show(r, 'lint') for r in reps)
    print(text)
    if a.out:
        a.out.write_text(text + '\n', encoding='utf-8')
    if a.json:
        a.json.write_text(json.dumps(reps, ensure_ascii=False, indent=1), encoding='utf-8')
    return 1 if any(r['errors'] for r in reps) else 0


if __name__ == '__main__':
    raise SystemExit(main())
