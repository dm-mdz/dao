"""Read-only execution preview: reuse/build/request facts, never authorization."""
from datetime import date
import hashlib
import math
from pathlib import Path


def step_graph(contract):
    steps=contract.get('steps', [])
    if not isinstance(steps,list): raise ValueError('steps must be an array')
    indexed={}
    for step in steps:
        if not isinstance(step,dict) or not isinstance(step.get('id'),str) or not step['id'] or step['id'] in indexed:
            raise ValueError('unique nonempty step IDs required')
        parents=step.get('depends_on',[])
        if not isinstance(parents,list) or any(not isinstance(key,str) or not key for key in parents):
            raise ValueError('step dependencies must be an array of IDs')
        indexed[step['id']]=step
    active,done=set(),set()
    def visit(key):
        if key not in indexed: raise ValueError('missing step dependency: '+key)
        if key in active: raise ValueError('step dependency cycle: '+key)
        if key in done: return
        active.add(key)
        for parent in indexed[key].get('depends_on',[]): visit(parent)
        active.remove(key);done.add(key)
    for key in indexed: visit(key)
    return steps


def preview(contract, assets, root, services=None, prices=None):
    root = Path(root).resolve()
    services, prices = services or {}, prices or {}
    if isinstance(assets, dict): assets = assets.get('assets', assets)
    if isinstance(assets, list):
        indexed={}
        for asset in assets:
            if not isinstance(asset,dict) or not isinstance(asset.get('id'),str) or not asset['id'] or asset['id'] in indexed:
                raise ValueError('unique nonempty asset IDs required')
            indexed[asset['id']]=asset
        assets=indexed
    if not isinstance(assets,dict): raise ValueError('assets must be a map or array')
    steps=step_graph(contract)
    rows, totals, unknown, overflow = [], {}, [], set()
    active, checked=set(),{}
    def available(key, expected=None):
        asset = assets.get(key)
        if not asset: return False
        if expected is not None and expected != asset.get('sha256'): return False
        if key in active: raise ValueError('asset dependency cycle: '+str(key))
        if key in checked: return checked[key]
        parents=asset.get('inputs',{})
        if not isinstance(parents,dict): raise ValueError('asset inputs must be a hash map')
        active.add(key)
        try:
            # A matching output file is reusable only while its complete recorded inputs remain current.
            dependencies=[isinstance(digest,str) and len(digest)==64 and available(parent,digest) for parent,digest in parents.items()]
            p = root / asset['path']
            if not p.resolve().is_relative_to(root) or any(x.is_symlink() for x in [p, *p.parents]):
                raise ValueError('asset escapes episode root')
            current=False
            if p.is_file():
                with p.open('rb') as stream: current=hashlib.file_digest(stream,'sha256').hexdigest()==asset.get('sha256')
            checked[key]=current and all(dependencies)
            return checked[key]
        finally: active.remove(key)
    for step in steps:
        issues = []
        for key, expected in step.get('inputs', {}).items():
            if not available(key, expected): issues.append('missing or stale input: ' + key)
        outputs = step.get('outputs', {})
        reuse = bool(outputs) and all(available(k, v) for k, v in outputs.items())
        request = step.get('request')
        if request is not None and not isinstance(request, dict): raise ValueError('request must be an object')
        action = 'reuse' if reuse else 'external-request' if request is not None else 'rebuild'
        estimate = None
        if request is not None and not reuse:
            service = services.get(request.get('service_id'))
            inputs = request.get('input', {})
            if not isinstance(inputs, dict):
                issues.append('request input must be an object'); inputs = {}
            if service is None: issues.append('service capability not configured')
            else:
                if service.get('enabled') is False: issues.append('service disabled')
                limits = service.get('limits', {})
                duration = inputs.get('durationSeconds', inputs.get('duration'))
                if duration is not None and (type(duration) not in (int,float) or not math.isfinite(duration) or duration <= 0): issues.append('invalid duration')
                elif duration is not None and (duration < limits.get('minDuration',0) or duration > limits.get('maxDuration',math.inf)): issues.append('duration outside service capability')
                references = inputs.get('references', inputs.get('referenceImages', []))
                if not isinstance(references, list): issues.append('references must be an array')
                elif len(references) > limits.get('maxReferences',math.inf): issues.append('too many references')
                prompt = inputs.get('prompt', inputs.get('text', ''))
                if not isinstance(prompt, str): issues.append('prompt must be text')
                elif len(prompt) > limits.get('maxPromptLength',math.inf): issues.append('prompt too long')
                if inputs.get('resolution') and limits.get('resolutions') and inputs['resolution'] not in limits['resolutions']: issues.append('unsupported resolution')
            price = prices.get(request.get('service_id'))
            if price and price.get('basis') in ('free','per-request','per-second'):
                date.fromisoformat(price['asOf'])
                if not price.get('source'): raise ValueError('price source required')
                qty = inputs.get('durationSeconds',inputs.get('duration')) if price['basis']=='per-second' else 1
                if price['basis']=='free': estimate = {'known':True,'amount':0,'currency':None,'asOf':price['asOf'],'source':price['source']}
                elif type(qty) in (int,float) and math.isfinite(qty) and qty>0:
                    unit=price['unitPrice']
                    if type(unit) not in (int,float) or not math.isfinite(unit) or unit<0: raise ValueError('invalid unit price')
                    currency = price.get('currency')
                    if not isinstance(currency, str) or len(currency) != 3 or not currency.isascii() or not currency.isupper() or not currency.isalpha(): raise ValueError('invalid price currency')
                    amount = qty * unit
                    if math.isfinite(amount): estimate={'known':True,'amount':round(amount,6),'currency':currency,'asOf':price['asOf'],'source':price['source']}
            if estimate is not None and estimate['currency']:
                currency=estimate['currency']; total=totals.get(currency,0)+estimate['amount']
                if math.isfinite(total): totals[currency]=total
                else:
                    overflow.add(currency)
                    estimate={'known':False,'reason':'price total overflow','source':estimate['source'],'asOf':estimate['asOf']}
            if estimate is None: estimate={'known':False}
            if not estimate['known']: unknown.append(step['id'])
        rows.append({'id':step['id'],'action':action,'issues':issues,'estimate':estimate,'depends_on':step.get('depends_on',[])})
    return {'schema':'execution-preview/1','sideEffects':False,'approved':False,'priceIsEstimate':True,'ready':all(not r['issues'] for r in rows),'rows':rows,'knownTotals':totals,'unknownPriceRows':unknown,'totalIncomplete':bool(unknown),'overflowCurrencies':sorted(overflow)}
