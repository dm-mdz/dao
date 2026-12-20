"""Generated review views share facts, preserve comments and expose real media only."""
import base64
import copy
import html as html_module
from html.parser import HTMLParser
import json
from pathlib import Path
import sys
import tempfile
import unittest
import shutil
import subprocess

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import production_record as report
from test_production_gate import fixture


class Inputs(HTMLParser):
    def __init__(self): super().__init__(); self.radios = []; self.images = []
    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if tag == 'input' and a.get('type') == 'radio': self.radios.append(a)
        if tag == 'img': self.images.append(a)


class HumanProductionReportTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name); (self.root / 'production').mkdir()
        (self.root / 'evidence').mkdir()
        self.path = self.root / 'production/production.json'
        self.c, self.p, _ = fixture()
        self.c['versions'] = {'project_id': 'synthetic-project', 'output': 'r1', 'process': 'process-1'}
        self.png = self.root / 'evidence/frame.png'
        self.png.write_bytes(base64.b64decode('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jYZkAAAAASUVORK5CYII='))
        self.save()

    def save(self): self.path.write_text(json.dumps(self.c), encoding='utf-8')

    def media(self, version='r1'):
        event = {'schema': 'production-event/1', 'id': 'check-media', 'kind': 'check', 'data': {
            'id': 'picture-review', 'kind': 'visual', 'status': 'pending', 'version': version,
            'scope': 'S0, frames 0-60', 'note': 'Synthetic evidence only; review its positioning',
            'evidence': ['evidence/frame.png'], 'media': [{'path': 'evidence/frame.png', 'scene_ids': ['S0'],
                'version': version, 'start_frame': 0, 'end_frame': 60, 'layer': 'visual', 'label': 'Actual registered frame'}]}}
        report.record_event(self.root, self.path, event)
        self.c = json.loads(self.path.read_text('utf-8'))

    def write(self):
        return report.write_record(self.root, self.c, self.p, {}, self.path)

    def test_human_front_is_generated_and_director_rows_follow_timeline_not_input_order(self):
        self.c['segments'] = list(reversed(self.c['segments'])); self.save()
        body = self.write().read_text('utf-8')
        front = body.split('## B.')[0]
        self.assertIn('## A.', front)
        self.assertLess(front.index('S0'), front.index('S7'))
        self.assertIn('实际并行未核实', front)
        self.assertIn('未登记可看听证据', front)

    def test_front_distinguishes_verified_parallel_from_queue_overlap_and_merge(self):
        steps = {step['id']: step for step in self.c['steps']}
        for ident in ('visual', 'sound'):
            steps[ident].update(clock_verified=True, clock_domain='worker-A',
                execution_started='2026-10-02T10:01:00+08:00', execution_finished='2026-10-02T10:02:00+08:00')
        steps['mix']['depends_on'] = ['visual', 'sound']; self.save()
        front = self.write().read_text('utf-8').split('## B.')[0]
        self.assertIn('已核实执行重叠：sound', front)
        self.assertIn('合流：visual, sound', front)
        self.assertIn('2026-10-02T10:01:00+08:00', front)
        steps['sound']['clock_domain'] = 'unverified-other-host'; self.save()
        front = self.write().read_text('utf-8').split('## B.')[0]
        self.assertNotIn('已核实执行重叠', front)

    def test_registered_media_embeds_with_version_and_no_default_review_acceptance(self):
        self.media(); before = self.path.read_bytes()
        record = self.write(); html = record.with_suffix('.html').read_text('utf-8')
        parser = Inputs(); parser.feed(html)
        self.assertEqual(len(parser.images), 1)
        self.assertIn('../evidence/frame.png', parser.images[0]['src'])
        self.assertTrue(parser.radios)
        self.assertFalse(any('checked' in a for a in parser.radios))
        self.assertIn('r1', html)
        self.assertEqual(self.path.read_bytes(), before)

    def test_changed_output_marks_old_media_and_regeneration_preserves_user_comments(self):
        self.media(); path = self.write()
        body = path.read_text('utf-8').replace('<!-- production:user:human -->', '<!-- production:user:human -->\n用户原话：保留这个疑问。')
        path.write_text(body, encoding='utf-8')
        self.c['versions']['output'] = 'r2'; self.save()
        updated = self.write().read_text('utf-8')
        self.assertEqual(updated.count('用户原话：保留这个疑问。'), 1)
        self.assertIn('旧版证据', updated)
        self.assertIn('r2', updated)

    def test_evidence_file_modified_after_registration_is_not_embedded_as_valid(self):
        self.media(); self.png.write_bytes(b'changed after capture')
        path = self.write(); html = path.with_suffix('.html').read_text('utf-8')
        parser = Inputs(); parser.feed(html)
        self.assertEqual(parser.images, [])
        self.assertIn('文件指纹已变', html)

    def test_media_path_must_be_registered_and_cannot_claim_an_unsafe_link(self):
        event = {'schema': 'production-event/1', 'id': 'unsafe-media', 'kind': 'check', 'data': {
            'id': 'C1', 'kind': 'visual', 'status': 'pending', 'version': 'r1', 'scope': 'S0', 'note': 'synthetic',
            'media': [{'path': 'javascript:alert(1)', 'scene_ids': ['S0'], 'version': 'r1',
                       'start_frame': 0, 'end_frame': 60, 'layer': 'visual', 'label': 'bad'}]}}
        with self.assertRaisesRegex(ValueError, 'media|evidence'):
            report.record_event(self.root, self.path, event)

    def test_human_generated_block_edits_are_protected_like_technical_blocks(self):
        path = self.write(); before = path.read_text('utf-8')
        self.assertIn('## A.', before)
        edited = before.replace('## A.', '## A. 用户手改', 1)
        path.write_text(edited, encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'edited'):
            self.write()
        self.assertEqual(path.read_text('utf-8'), edited)

    def test_freeze_rejects_a_report_after_its_fact_source_changes(self):
        path = self.write(); self.c['versions']['output'] = 'r2'; self.save()
        with self.assertRaisesRegex(ValueError, 'stale|source|version'):
            report.freeze_record(self.root, path)

    def test_freeze_api_cannot_copy_a_document_outside_the_episode(self):
        with tempfile.TemporaryDirectory() as other:
            outside = Path(other) / 'unrelated.md'; outside.write_text('unrelated external note', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'within|root|path'):
                report.freeze_record(self.root, outside)

    def test_html_escapes_untrusted_text_and_exports_only_a_version_bound_draft(self):
        event = {'schema': 'production-event/1', 'id': 'r1', 'kind': 'review', 'data': {
            'id': 'R1', 'dimension': 'video', 'version': 'r1', 'decision': 'pending', 'comment': '</script><img src=x onerror=alert(1)>'}}
        report.record_event(self.root, self.path, event); self.c = json.loads(self.path.read_text('utf-8'))
        path = self.write(); html = path.with_suffix('.html').read_text('utf-8')
        self.assertNotIn('<img src=x', html)
        self.assertIn('production-review-draft/1', html)
        self.assertIn('synthetic-project', html)
        self.assertIn('未选择', html)

    def test_pending_contract_checks_and_original_review_snapshot_are_visible(self):
        self.c['checks'][1]['status'] = 'pending'; self.save()
        self.p['production'] = {'reviews': 'production/reviews.json'}
        source = self.root / 'production/reviews.json'
        source.write_text(json.dumps({'schema': 'production-review-source/1', 'items': [
            {'id': 'R-original', 'description': '用户原话：杯壁挡住了', 'start_frame': 30, 'end_frame': 90}]}), encoding='utf-8')
        path = self.write()
        html = path.with_suffix('.html').read_text('utf-8')
        self.assertIn('visual-check', html.split('<details>')[0])
        self.assertIn('用户原话：杯壁挡住了', html.split('<details>')[0])
        source.write_text(json.dumps({'schema': 'production-review-source/1', 'items': []}), encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'stale.*review'):
            report.freeze_record(self.root, path)

    def test_original_snapshot_comment_survives_accepted_followup_with_same_id(self):
        self.p['production'] = {'reviews': 'production/reviews.json'}
        source = self.root / 'production/reviews.json'
        source.write_text(json.dumps({'schema': 'production-review-source/1', 'items': [
            {'id': 'R1', 'description': 'Original wording must survive', 'version': 'r0',
             'start_frame': 30, 'end_frame': 90}]}), encoding='utf-8')
        self.c['process_events'] = [{'id': 'followup', 'kind': 'review', 'data': {
            'id': 'R1', 'dimension': 'video', 'version': 'r1', 'seen_version': 'r1',
            'decision': 'accepted', 'comment': 'Revised result reviewed',
            'response': 'Changed the foreground', 'evidence': ['evidence/frame.png']}}]
        self.save()
        path = self.write()
        for body in (path.read_text('utf-8'), path.with_suffix('.html').read_text('utf-8')):
            self.assertIn('Original wording must survive', body)
            self.assertIn('Revised result reviewed', body)
            self.assertIn('r0', body)
            self.assertIn('30', body)
            self.assertIn('90', body)
        self.assertEqual(json.loads(source.read_text('utf-8'))['items'][0]['version'], 'r0')

    def test_ai_acceptance_report_exposes_actor_authority_and_content_revision(self):
        self.c['versions']['project_revision'] = 14
        self.c['process_events'] = [{'id': 'accepted-ai', 'kind': 'review', 'data': {
            'id': 'R1', 'dimension': 'video', 'version': 'r1', 'seen_version': 'r1',
            'decision': 'accepted', 'comment': 'Checked the requested scene',
            'actor': {'kind': 'agent', 'id': 'review-agent-sentinel'},
            'contentRevision': 14, 'revision': 15,
            'scope': {'type': 'review', 'id': 'R1'},
            'authorization': {'policyId': 'policy-sentinel', 'roomId': 'room-1',
                              'taskId': 'task-1', 'reference': 'user-grant-sentinel'},
            'evidence': ['evidence/frame.png']}}]
        self.save()
        path = self.write()
        for body in (path.read_text('utf-8'), path.with_suffix('.html').read_text('utf-8')):
            for fact in ('review-agent-sentinel', 'policy-sentinel', 'user-grant-sentinel',
                         'contentRevision', '14', 'evidence/frame.png'):
                self.assertIn(fact, body)
            self.assertNotIn('用户决定/版本资格', body)
            self.assertNotIn('实际接受仍须绑定用户证据', body)

    def test_legacy_acceptance_without_actor_is_reported_as_unknown_identity(self):
        self.c['process_events'] = [{'id': 'old', 'kind': 'review', 'data': {
            'id': 'R1', 'dimension': 'video', 'version': 'r1', 'decision': 'accepted',
            'comment': 'Historical acceptance', 'evidence': ['evidence/frame.png']}}]
        self.save()
        body = self.write().read_text('utf-8')
        self.assertIn('身份未记录', body)
        self.assertNotIn('用户决定/版本资格', body)

    def test_snapshot_acceptance_history_preserves_actor_and_revision_without_promoting_current(self):
        self.c['versions']['project_revision'] = 18
        self.p['production'] = {'reviews': 'production/reviews.json'}
        (self.root / 'production/reviews.json').write_text(json.dumps({
            'schema': 'production-review-source/1', 'items': [{
                'id': 'R1', 'description': 'Original retained', 'version': 'r0',
                'start_frame': 30, 'end_frame': 90, 'acceptanceHistory': [{
                    'kind': 'ai', 'actor': {'kind': 'agent', 'id': 'snapshot-agent-sentinel'},
                    'projectId': 'synthetic-project', 'contentRevision': 14, 'revision': 15,
                    'note': 'Snapshot checked', 'scope': {'type': 'review', 'id': 'R1'},
                    'evidence': ['evidence/frame.png'],
                    'authorization': {'policyId': 'snapshot-policy-sentinel', 'reference': 'saved grant'}}]}]}), encoding='utf-8')
        self.save()
        body = self.write().read_text('utf-8')
        for fact in ('snapshot-agent-sentinel', 'snapshot-policy-sentinel', 'Snapshot checked',
                     'contentRevision', '工程版本关系待核对'):
            self.assertIn(fact, body)
        self.assertIn('original:R1', body)

    def test_old_or_invalidated_ai_receipt_does_not_remove_current_review_question(self):
        self.c['versions']['project_revision'] = 18
        receipt = {'id': 'R1', 'dimension': 'video', 'version': 'r1', 'decision': 'accepted',
            'comment': 'Recheck this scope', 'actor': {'kind': 'agent', 'id': 'ai'},
            'authorization': {'policyId': 'policy'}, 'evidence': ['evidence/frame.png']}
        for status in ({'contentRevision': 14}, {'contentRevision': 18, 'invalidated': True}):
            with self.subTest(status=status):
                self.c['process_events'] = [{'id': 'receipt', 'kind': 'review', 'data': {**receipt, **status}}]
                view = report.review_view(self.c, self.p, {})
                self.assertTrue(any(q['id'] == 'video:R1' for q in view['questions']))
                if status.get('invalidated'):
                    self.assertIn('已失效', report.render_markdown(self.c, self.p, {}, human=view))

    def test_ai_actor_without_authorization_is_explicitly_unverified(self):
        self.c['process_events'] = [{'id': 'receipt', 'kind': 'review', 'data': {
            'id': 'R1', 'dimension': 'video', 'version': 'r1', 'decision': 'accepted',
            'comment': 'Recorded conclusion', 'actor': {'kind': 'agent', 'id': 'ai'},
            'evidence': ['evidence/frame.png']}}]
        body = report.render_markdown(self.c, self.p, {})
        self.assertIn('授权未记录，不据此认定授权验收', body)

    @unittest.skipUnless(shutil.which('node'), 'Node required for actual A1 core receipts')
    def test_actual_ai_core_receipt_distinguishes_inspected_and_recorded_revisions(self):
        script = '''
import {applyCommands,createProject} from './src/core/project.js';
let project=createProject({id:'synthetic-project'}), count=0;
const apply=(commands,context)=>(project=applyCommands(project,{projectId:project.id,
  baseRevision:project.revision,requestId:'report-'+(++count),commands},context).project);
apply([{type:'review.add',review:{id:'R1',category:'technical',subcategory:'other',
  start:0,end:30,note:'Original core review'}}]);
const context={authorizeAcceptance:()=>({actor:{kind:'agent',id:'core-agent'},authorization:{
  policyId:'policy',roomId:'room',taskId:'task',reference:'Synthetic authorized output scope',
  fromRevision:0,throughRevision:20}})};
apply([{type:'review.accept',id:'R1',kind:'ai',note:'Actual core acceptance receipt',
  evidence:['synthetic://review/R1'],contentRevision:project.revision}],context);
const accepted=project;
apply([{type:'review.comment',id:'R1',message:{id:'comment',role:'ai',text:'Additional explanation'}}]);
const discussed=project;
apply([{type:'review.update',id:'R1',patch:{status:'pending-review'}}]);
console.log(JSON.stringify({accepted,discussed,reopened:project}));
'''
        result = subprocess.run([shutil.which('node'), '--input-type=module', '-'],
            input=script, capture_output=True, text=True, encoding='utf-8',
            cwd=Path(__file__).resolve().parents[2] / 'workbench',
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0), timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)
        projects = json.loads(result.stdout)
        self.p['production'] = {'reviews': 'production/reviews.json'}
        source = self.root / 'production/reviews.json'
        def snapshot(project):
            review = copy.deepcopy(project['reviews'][0])
            return {'schema': 'production-review-source/1', 'projectId': project['id'],
                'revision': project['revision'], 'items': [{**review, 'description': review['note'],
                    'version': 'original-output', 'start_frame': review['start'], 'end_frame': review['end']}]}
        for name in ('accepted', 'discussed'):
            with self.subTest(name=name):
                project = projects[name]
                self.c['versions']['project_revision'] = project['revision']
                self.save(); source.write_text(json.dumps(snapshot(project)), encoding='utf-8')
                body = self.write().read_text('utf-8')
                self.assertIn('当前已记录 AI 验收', body)
                self.assertNotIn('历史工程版本；不沿用为当前接受', body)
                self.assertNotIn('**original:R1**', body)
                self.assertIn('contentRevision', body)
        # An older snapshot cannot prove whether a newer project changed content.
        self.c['versions']['project_revision'] = projects['reopened']['revision']
        self.save(); source.write_text(json.dumps(snapshot(projects['accepted'])), encoding='utf-8')
        body = self.write().read_text('utf-8')
        self.assertIn('工程版本关系待核对', body)
        self.assertNotIn('当前已记录 AI 验收', body)
        # An exact current snapshot can explicitly reopen the accepted issue.
        source.write_text(json.dumps(snapshot(projects['reopened'])), encoding='utf-8')
        body = self.write().read_text('utf-8')
        self.assertIn('当前快照未保持接受', body)
        self.assertIn('**original:R1**', body)
        # Matching revision numbers alone do not qualify a malformed receipt.
        broken = snapshot(projects['accepted']); broken['items'][0]['acceptanceHistory'][0]['authorization'] = {}
        self.c['versions']['project_revision'] = projects['accepted']['revision']; self.save()
        source.write_text(json.dumps(broken), encoding='utf-8')
        body = self.write().read_text('utf-8')
        self.assertNotIn('当前已记录 AI 验收', body)
        self.assertIn('工程版本关系待核对', body)
        # Even structurally complete receipts must obey A1's version contract.
        for invalid in ('impossible_revision_step', 'outside_authorized_revisions'):
            with self.subTest(invalid=invalid):
                broken = snapshot(projects['accepted'])
                receipt = broken['items'][0]['acceptanceHistory'][0]
                if invalid == 'impossible_revision_step':
                    receipt['contentRevision'] = receipt['revision']
                else:
                    receipt['authorization']['fromRevision'] = receipt['contentRevision'] + 1
                source.write_text(json.dumps(broken), encoding='utf-8')
                body = self.write().read_text('utf-8')
                self.assertNotIn('当前已记录 AI 验收', body)
                self.assertIn('工程版本关系待核对', body)

    @unittest.skipUnless(shutil.which('node'), 'Node required for actual review thread history')
    def test_actual_core_message_history_survives_rewritten_review_in_both_report_views(self):
        script = '''
import {applyCommands,createProject} from './src/core/project.js';
let project=createProject({id:'synthetic-project'}), count=0;
const apply=(commands,context)=>(project=applyCommands(project,{projectId:project.id,
  baseRevision:project.revision,requestId:'history-'+(++count),commands},context).project);
apply([{type:'review.add',review:{id:'R1',category:'technical',subcategory:'other',
  start:30,end:90,note:'Original wording sentinel'}}]);
const context={authorizeAcceptance:()=>({actor:{kind:'agent',id:'history-agent'},authorization:{
  policyId:'policy',roomId:'room',taskId:'task',reference:'Synthetic output review permission',
  fromRevision:0,throughRevision:20}})};
apply([{type:'review.accept',id:'R1',kind:'ai',note:'Historical acceptance sentinel',
  evidence:['synthetic://review/R1'],contentRevision:project.revision}],context);
apply([{type:'review.update',id:'R1',patch:{note:'Current rewritten requirement sentinel',start:60,end:120}}]);
apply([{type:'review.comment',id:'R1',message:{id:'human-followup',role:'human',
  author:'human-author-sentinel',text:'Human followup sentinel'}}]);
apply([{type:'review.comment',id:'R1',message:{id:'ai-reply',role:'ai',
  author:'ai-author-sentinel',text:'AI reply sentinel'}}]);
console.log(JSON.stringify(project));
'''
        result = subprocess.run([shutil.which('node'), '--input-type=module', '-'],
            input=script, capture_output=True, text=True, encoding='utf-8',
            cwd=Path(__file__).resolve().parents[2] / 'workbench',
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0), timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)
        project = json.loads(result.stdout); review = project['reviews'][0]
        self.c['versions']['project_revision'] = project['revision']; self.save()
        self.p['production'] = {'reviews': 'production/reviews.json'}
        source = self.root / 'production/reviews.json'
        source.write_text(json.dumps({'schema': 'production-review-source/1',
            'projectId': project['id'], 'revision': project['revision'],
            'items': [{**review, 'description': review['note'], 'version': 'r1',
                       'start_frame': review['start'], 'end_frame': review['end']}]}), encoding='utf-8')
        before = source.read_bytes()
        path = self.write()
        view = report.review_view(self.c, self.p, {}, self.root, path)
        self.assertEqual(view['original_reviews'][0][1], 'Original wording sentinel')
        self.assertEqual(view['original_reviews'][0][2]['start_frame'], 30)
        self.assertEqual(view['original_reviews'][0][2]['end_frame'], 90)
        question = next(q for q in view['questions'] if q['id'] == 'original:R1')
        self.assertEqual(question['text'], 'Current rewritten requirement sentinel')
        self.assertEqual(question['context']['当前快照范围'], [60, 120])
        for target in (path, path.with_suffix('.html')):
            body = target.read_text('utf-8')
            self.assertNotIn('当前已记录 AI 验收', body)
            for message in review['messages']:
                for field in ('text', 'id', 'role', 'kind', 'createdAt', 'author'):
                    if field not in message: continue
                    expected = report.safe(message[field])
                    if target.suffix == '.html': expected = html_module.escape(expected, quote=True)
                    self.assertTrue(expected in body, 'Missing message ' + message['id'] + ' field ' + field)
            for field in ('contentRevision', 'revision', 'clipId', 'sequenceId'):
                self.assertIn(field, body)
        self.assertEqual(source.read_bytes(), before)

    @unittest.skipUnless(shutil.which('node'), 'Node required for actual human reacceptance receipts')
    def test_actual_core_human_reacceptance_does_not_relabel_old_ai_receipt_as_current(self):
        script = '''
import {applyCommands,createProject} from './src/core/project.js';
let project=createProject({id:'synthetic-project'}), count=0;
const apply=(commands,context)=>(project=applyCommands(project,{projectId:project.id,
  baseRevision:project.revision,requestId:'identity-'+(++count),commands},context).project);
apply([{type:'review.add',review:{id:'R1',category:'technical',subcategory:'other',
  start:0,end:30,note:'Actual identity transition review'}}]);
const context={authorizeAcceptance:()=>({actor:{kind:'agent',id:'identity-agent'},authorization:{
  policyId:'policy',roomId:'room',taskId:'task',reference:'Synthetic output review permission',
  fromRevision:0,throughRevision:20}})};
const accept=()=>apply([{type:'review.accept',id:'R1',kind:'ai',note:'Actual AI acceptance',
  evidence:['synthetic://review/R1'],contentRevision:project.revision}],context);
accept();
const accepted=project;
// The human may explicitly accept the already previewed accepted revision.
apply([{type:'review.update',id:'R1',patch:{status:'accepted',contentRevision:project.revision}}]);
const human=project;
apply([{type:'review.comment',id:'R1',message:{id:'explain',role:'ai',text:'Explanation after human acceptance'}}]);
const discussed=project;
accept();
console.log(JSON.stringify({accepted,human,discussed,aiAgain:project}));
'''
        result = subprocess.run([shutil.which('node'), '--input-type=module', '-'],
            input=script, capture_output=True, text=True, encoding='utf-8',
            cwd=Path(__file__).resolve().parents[2] / 'workbench',
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0), timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.p['production'] = {'reviews': 'production/reviews.json'}
        source = self.root / 'production/reviews.json'
        for name, project in json.loads(result.stdout).items():
            with self.subTest(name=name):
                review = project['reviews'][0]
                self.c['versions']['project_revision'] = project['revision']; self.save()
                source.write_text(json.dumps({'schema': 'production-review-source/1',
                    'projectId': project['id'], 'revision': project['revision'],
                    'items': [{**review, 'description': review['note'], 'version': 'r1',
                               'start_frame': review['start'], 'end_frame': review['end']}]}), encoding='utf-8')
                path = self.write()
                for target in (path, path.with_suffix('.html')):
                    body = target.read_text('utf-8')
                    self.assertEqual('当前已记录 AI 验收' in body, name in ('accepted', 'aiAgain'))
                    self.assertIn('Actual AI acceptance', body)

    def test_old_seven_block_record_upgrade_preserves_notes_and_frozen_media_paths(self):
        self.media(); path = self.write()
        original = path.read_text('utf-8')
        legacy = '旧版首页评语\n' + original[original.index('<!-- production:auto:0:start -->'):]
        path.write_text(legacy, encoding='utf-8')
        updated = self.write()
        self.assertEqual(updated.read_text('utf-8').count('旧版首页评语'), 1)
        frozen = report.freeze_record(self.root, updated)
        parsed = Inputs(); parsed.feed(frozen.with_suffix('.html').read_text('utf-8'))
        self.assertEqual((frozen.parent / parsed.images[0]['src']).resolve(), self.png)

    def test_changed_plan_rejects_freeze_and_unrelated_html_is_preserved(self):
        plan_path = self.root / 'production/plan.json'
        plan_path.write_text(json.dumps(self.p), encoding='utf-8')
        path = report.write_record(self.root, self.c, self.p, {}, self.path, plan_path)
        self.p['scenes'][0]['purpose'] = 'changed'; plan_path.write_text(json.dumps(self.p), encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'stale.*plan'):
            report.freeze_record(self.root, path)
        path.with_suffix('.html').write_text('<p>my original user document</p>', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'HTML target'):
            self.write()
        self.assertEqual(path.with_suffix('.html').read_text('utf-8'), '<p>my original user document</p>')

    @unittest.skipUnless(shutil.which('node'), 'Node required for the generated draft-script logic test')
    def test_generated_draft_script_restores_only_same_report_and_exports_no_default_approval(self):
        self.media(); path = self.write()
        result = subprocess.run([shutil.which('node'), str(Path(__file__).with_name('review-draft-harness.cjs')),
                                 str(path.with_suffix('.html'))], capture_output=True, text=True,
                                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0), timeout=15)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__': unittest.main()
