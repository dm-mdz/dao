"""Count repeated review problems across episodes from CutBuddy project exports.

The trend that matters: does the user have to point out the same kind of problem again?
AI marks a repeat by replying in the review thread with a marker:

    〔重复:<问题类型>:第N次〕   e.g. 〔重复:音效可闻与选择:第3次〕

Problem types come from shu/public/cards/index.md. Items written by the user are told apart
from AI-written items by their note prefix (AI items start with 【 or an "R<n> " batch tag);
adjust with --ai-prefix when conventions change.

    python review_repeats.py ep001.json ep002.json [--json out.json]
"""
import argparse
import json
import re
import sys
from collections import Counter
from pathlib import Path

MARK = re.compile(r'〔重复[:：]([^:：〕]+)[:：]第\s*(\d+)\s*次〕')
DEFAULT_AI_PREFIX = [r'^【', r'^R\d+\s', r'^R\d+新增']


def load(path):
    doc = json.loads(Path(path).read_text(encoding='utf-8-sig'))
    return doc.get('project', doc)


def episode_stats(project, ai_patterns):
    user_items, repeats, types = 0, 0, Counter()
    for review in project.get('reviews', []):
        note = (review.get('note') or '').strip()
        if any(re.search(p, note) for p in ai_patterns):
            continue
        user_items += 1
        marks = [MARK.search(m.get('text', '')) for m in review.get('messages', [])]
        marks = [m for m in marks if m]
        if marks:
            repeats += 1
            types[marks[-1].group(1).strip()] += 1
    return {'title': project.get('title'), 'project_id': project.get('id'),
            'user_issues': user_items, 'repeats': repeats,
            'repeat_ratio': round(repeats / user_items, 2) if user_items else None,
            'repeat_types': dict(types.most_common())}


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('projects', nargs='+', type=Path, help='CutBuddy project JSON exports, oldest first')
    p.add_argument('--ai-prefix', action='append', help='regex for AI-written notes (repeatable)')
    p.add_argument('--json', type=Path)
    a = p.parse_args(argv)
    patterns = a.ai_prefix or DEFAULT_AI_PREFIX
    rows = [episode_stats(load(path), patterns) for path in a.projects]
    total = Counter()
    for row in rows:
        total.update(row['repeat_types'])
    report = {'tool': 'qa/review_repeats', 'episodes': rows, 'stubborn_types': dict(total.most_common(5)),
              'note': 'user issue count drops when reviews are lighter; read repeat_ratio together with user_issues'}
    text = json.dumps(report, ensure_ascii=False, indent=1)
    if a.json:
        a.json.write_text(text, encoding='utf-8')
    else:
        print(text)
    for row in rows:
        print(f"[review_repeats] {row['title']}: {row['repeats']}/{row['user_issues']} repeats", file=sys.stderr)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
