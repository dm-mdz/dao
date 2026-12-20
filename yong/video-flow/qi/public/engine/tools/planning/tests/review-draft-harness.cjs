// Runs the generated script against a tiny in-memory DOM model, not a browser.
// This verifies state handling only; it does not claim layout/media/download UI.
const {readFileSync} = require('node:fs');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const html = readFileSync(process.argv[2], 'utf8');
const data = JSON.parse(html.match(/<script type="application\/json" id="review-data">([\s\S]*?)<\/script>/)[1]);
const script = html.match(/<script>([\s\S]*?)<\/script>/)[1];
const storage = new Map();
function start(identity = data.identity, quota = false) {
  const state = {downloads: [], clicked: 0, elements: {}, events: {}};
  const questions = data.questions.map(q => ({...q, inputs: q.options.map(o => ({value:o.id, checked:false}))}));
  const form = {elements:{}, events:{}, addEventListener(name, fn) {this.events[name] = fn;},
    querySelector(selector) {
      const index = Number(selector.match(/name="q(\d+)"/)[1]);
      const selected = selector.includes(':checked');
      const value = selected ? null : selector.match(/value="([^"]+)"/)[1];
      return questions[index].inputs.find(i => selected ? i.checked : i.value === value);
    }, reset() {for (const [i,q] of questions.entries()) {q.inputs.forEach(v => v.checked = false); this.elements['note'+i].value='';}}};
  questions.forEach((q,i) => {form.elements['note'+i] = {value:''};});
  state.elements['review-data'] = {textContent:JSON.stringify({identity, questions:data.questions})};
  state.elements.review = form; state.elements.status = {textContent:''};
  for (const id of ['download','clear']) state.elements[id] = {addEventListener(name, fn) {this[name] = fn;}};
  const context = {
    document:{getElementById:id => state.elements[id], createElement:() => ({click() {state.clicked++;}})},
    window:{addEventListener:(name,fn) => {state.events[name]=fn;}},
    localStorage:{getItem:k=>storage.get(k) ?? null, setItem(k,v) {if(quota) throw Error('unavailable'); storage.set(k,v);}, removeItem:k=>storage.delete(k)},
    Blob:class {constructor(parts) {this.parts=parts;}},
    URL:{createObjectURL(blob) {state.downloads.push(JSON.parse(blob.parts.join(''))); return 'blob:synthetic';}, revokeObjectURL() {}},
    setTimeout:fn=>fn(), Date, encodeURIComponent,
  };
  vm.runInNewContext(script, context, {timeout:1000});
  return {state, form, questions};
}
assert.ok(data.questions.length > 0, 'need an actual generated question');
let x = start();
assert.ok(x.questions.every(q => q.inputs.every(i=>!i.checked)), 'all choices begin blank');
x.questions[0].inputs.find(i=>i.value==='revise').checked = true;
x.form.elements.note0.value = 'Synthetic user text, not production approval'; x.form.events.input();
assert.match(x.state.elements.status.textContent, /已保存/);
assert.equal(storage.size, 1);
assert.match([...storage.keys()][0], new RegExp(data.identity.report_sha256));
x = start(); assert.equal(x.form.elements.note0.value, 'Synthetic user text, not production approval');
assert.ok(x.questions[0].inputs.find(i=>i.value==='revise').checked);
x.state.elements.download.click();
const downloaded = x.state.downloads[0];
assert.equal(downloaded.schema, 'production-review-draft/1'); assert.equal(downloaded.status, 'draft');
assert.equal(downloaded.project_id, data.identity.project_id); assert.equal(downloaded.report_sha256, data.identity.report_sha256);
assert.equal(downloaded.items[0].option, 'revise'); assert.ok(downloaded.items.slice(1).every(i=>i.option===null));
assert.equal(downloaded.items[0].version, data.questions[0].version);
const next = start({...data.identity, report_sha256:'f'.repeat(64)});
assert.ok(next.questions.every(q=>q.inputs.every(i=>!i.checked)), 'new report never inherits old selections');
const unavailable = start({...data.identity, report_sha256:'0'.repeat(64)}, true);
unavailable.form.elements.note0.value='unsaved'; unavailable.form.events.input();
assert.match(unavailable.state.elements.status.textContent, /无法保存/);
let warned=false; unavailable.state.events.beforeunload({preventDefault(){warned=true;}}); assert.ok(warned);
x.state.elements.clear.click(); assert.ok(x.questions.every(q=>q.inputs.every(i=>!i.checked))); assert.equal(x.form.elements.note0.value,'');
console.log('PASS: blank choices; save/restore; version isolation; draft download; storage-failure warning; clear');
