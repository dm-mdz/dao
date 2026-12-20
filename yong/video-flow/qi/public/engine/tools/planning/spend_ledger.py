"""Read-only check of one episode's paid-generation ledger: authorization, quote, actual.

The ledger lives with the episode (outside this repository). It records what the user
authorized (services, uses, request and spend limits), the quote before each request
and the actual charge after it. This tool only reads and reports; it never submits,
approves or retries anything. Price estimates come from preview.py or the service's
own quote; the actual charge comes from the service's bill or receipt.

Usage: python qi/public/engine/tools/planning/spend_ledger.py episode/production/spend-ledger.json [--json]
"""
import argparse
import json
import math
from pathlib import Path
import sys

OVERRUN_RATIO = 1.3
COUNTED = {'submitted', 'done', 'failed', 'unknown'}
STATUSES = COUNTED | {'planned', 'cancelled'}


def _money(value, where):
    if value is None:
        return None
    if (not isinstance(value, dict) or type(value.get('amount')) not in (int, float)
            or not math.isfinite(value['amount']) or value['amount'] < 0
            or not isinstance(value.get('unit'), str) or not value['unit']):
        raise ValueError(where + ': amount must be {"amount": number >= 0, "unit": "CNY|USD|credits|..."}')
    return value


def check(ledger):
    if not isinstance(ledger, dict) or ledger.get('schema') != 'spend-ledger/1':
        raise ValueError('schema must be spend-ledger/1')
    auths = {}
    for a in ledger.get('authorizations', []):
        if not isinstance(a, dict) or not isinstance(a.get('id'), str) or a['id'] in auths:
            raise ValueError('authorizations need unique ids')
        if not isinstance(a.get('services'), list) or not a['services']:
            raise ValueError(a['id'] + ': services must list the authorized service ids')
        if not a.get('evidence'):
            raise ValueError(a['id'] + ': evidence of the user authorization is required')
        _money(a.get('credit_limit'), a['id'] + '.credit_limit')
        auths[a['id']] = a
    issues, seen = [], set()
    used = {k: {'requests': 0, 'spend': 0.0, 'pending_quote': 0.0} for k in auths}
    for r in ledger.get('requests', []):
        if not isinstance(r, dict) or not isinstance(r.get('id'), str) or r['id'] in seen:
            raise ValueError('requests need unique ids')
        seen.add(r['id'])
        status = r.get('status')
        if status not in STATUSES:
            raise ValueError(r['id'] + ': status must be one of ' + ', '.join(sorted(STATUSES)))
        quote, actual = _money(r.get('quote'), r['id'] + '.quote'), _money(r.get('actual'), r['id'] + '.actual')
        auth = auths.get(r.get('authorization'))
        if auth is None:
            issues.append({'request': r['id'], 'level': 'block', 'message': '没有对应的用户授权：先请用户授权，不提交'})
            continue
        if r.get('service') not in auth['services']:
            issues.append({'request': r['id'], 'level': 'block', 'message': f"服务 {r.get('service')} 不在授权 {auth['id']} 范围内：首次使用的付费服务要先单独授权"})
        uses = auth.get('uses')
        if uses and r.get('use') not in uses:
            issues.append({'request': r['id'], 'level': 'block', 'message': f"用途 {r.get('use')} 不在授权 {auth['id']} 范围内"})
        if quote is None and status != 'cancelled':
            issues.append({'request': r['id'], 'level': 'block', 'message': '缺少提交前报价'})
        limit = auth.get('credit_limit')
        for value in (quote, actual):
            if value and limit and value['unit'] != limit['unit']:
                raise ValueError(r['id'] + ': unit differs from its authorization credit_limit')
        if status in COUNTED:
            used[auth['id']]['requests'] += 1
            if actual is not None:
                used[auth['id']]['spend'] += actual['amount']
            elif quote is not None:
                used[auth['id']]['pending_quote'] += quote['amount']
        if status == 'unknown':
            issues.append({'request': r['id'], 'level': 'block', 'message': '结果不明：先按原任务编号查询，不重复提交'})
        if status == 'done' and actual is None:
            issues.append({'request': r['id'], 'level': 'warn', 'message': '已完成但未记实际扣费：按账单或回执补记'})
        if actual is not None and quote is not None and quote['amount'] > 0 and actual['amount'] > quote['amount'] * OVERRUN_RATIO:
            issues.append({'request': r['id'], 'level': 'block', 'message': f"实际 {actual['amount']} 超出报价 {quote['amount']} 的 30% 以上：暂停授权 {auth['id']} 下的后续请求，告诉用户后再继续"})
    summary = []
    for key, a in auths.items():
        u = used[key]
        row = {'authorization': key, 'requests_used': u['requests'], 'max_requests': a.get('max_requests'),
               'spend_actual': round(u['spend'], 6), 'spend_pending_quote': round(u['pending_quote'], 6),
               'credit_limit': a.get('credit_limit')}
        if isinstance(a.get('max_requests'), int) and u['requests'] > a['max_requests']:
            issues.append({'authorization': key, 'level': 'block', 'message': f"请求数 {u['requests']} 超过上限 {a['max_requests']}：超出部分需要新授权"})
        limit = a.get('credit_limit')
        if limit and u['spend'] + u['pending_quote'] > limit['amount']:
            issues.append({'authorization': key, 'level': 'block', 'message': f"已花 {round(u['spend'], 6)} 加待结算 {round(u['pending_quote'], 6)} 超过额度 {limit['amount']} {limit['unit']}：需要新授权"})
        summary.append(row)
    blocked = any(i['level'] == 'block' for i in issues)
    return {'schema': 'spend-check/1', 'readOnly': True, 'approved': False, 'blocked': blocked, 'issues': issues, 'authorizations': summary}


def main(argv=None):
    parser = argparse.ArgumentParser(description='付费生成授权与对账检查（只读）')
    parser.add_argument('ledger')
    parser.add_argument('--json', action='store_true')
    args = parser.parse_args(argv)
    try:
        result = check(json.loads(Path(args.ledger).read_text(encoding='utf-8-sig')))
    except (OSError, ValueError) as error:
        print('对账检查失败：' + str(error), file=sys.stderr)
        return 2
    sys.stdout.reconfigure(encoding='utf-8')
    if args.json:
        print(json.dumps(result, ensure_ascii=False, indent=2))
    else:
        for row in result['authorizations']:
            limit = row['credit_limit']
            print(f"授权 {row['authorization']}：已用请求 {row['requests_used']}/{row['max_requests'] if row['max_requests'] is not None else '不限'}，"
                  f"实际花费 {row['spend_actual']}，待结算报价 {row['spend_pending_quote']}" +
                  (f"，额度 {limit['amount']} {limit['unit']}" if limit else ''))
        for issue in result['issues']:
            print(('[需处理] ' if issue['level'] == 'block' else '[提醒] ') + issue.get('request', issue.get('authorization', '')) + '：' + issue['message'])
        if not result['issues']:
            print('授权、报价和实际花费一致，没有需要处理的问题。')
    return 1 if result['blocked'] else 0


if __name__ == '__main__':
    raise SystemExit(main())
