'use strict';
// Execute real rendering code against a DOM adapter which refuses innerHTML.
// This is a behavior test of text safety, layout order and default disclosure.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');

class Element {
  constructor(tag) { this.tagName = tag; this.children = []; this.text = ''; this.dataset = {}; this.open = false; }
  set textContent(value) { this.text = String(value); this.children = []; }
  get textContent() { return this.text + this.children.map(child => child.textContent).join(' '); }
  set innerHTML(value) { throw new Error('HTML interpretation is forbidden: ' + value); }
  setAttribute(key, value) { this[key] = value; }
  append(...children) { this.children.push(...children); }
  replaceChildren(...children) { this.text = ''; this.children = [...children]; }
}
const ids = new Map();
const element = id => {
  if (!ids.has(id)) ids.set(id, new Element('div'));
  return ids.get(id);
};
const document = {getElementById: element, createElement: tag => new Element(tag)};
const context = vm.createContext({document, Date});
const source = fs.readFileSync(path.join(__dirname, 'app.js'), 'utf8');
const end = source.indexOf("$('refresh').onclick");
assert(end > 0);
vm.runInContext(source.slice(0, end), context);
const descendants = node => [node, ...node.children.flatMap(descendants)];

const missing = context.renderInvestigation();
for (const title of ['Problem identification', 'Diagnostics performed', 'Tests to run']) {
  assert(missing.textContent.includes(title));
}
assert(missing.textContent.includes('No investigation has been recorded.'));
assert(missing.textContent.includes('Cause unknown'));
assert(missing.textContent.includes('No diagnostic result recorded.'));
assert(missing.textContent.includes('No next test recorded.'));

const payload = '<img src=x onerror=alert(1)>';
const investigation = {
  status: 'OK', error: null,
  problem: {summary: payload, cause_status: 'UNKNOWN', cause: 'Still under investigation'},
  observations: [{id: 'reg-read', action: 'Read SPI registers', result: 'Registers accessible; no DMA transfer tested.',
    check: {status: 'PASS', level: 'hardware', evidence: 'TESTS/registers.json'}},
    {id: payload, action: payload, result: payload, check: {status: 'UNKNOWN'}}],
  next_tests: [{id: 'dma', action: 'Run a real DMA transfer', expected: 'Exact bytes and completion', state: 'TODO', dependency: 'Kernel build'},
    {id: 'reported', action: 'Run timed capture', state: 'RUNNING', expected: 'Measured duration'},
    {id: 'finished', action: 'Rejected variant', state: 'DONE', expected: 'No corruption', check: {status: 'FAIL'}}]
};
const box = context.renderInvestigation(investigation);
assert(box.textContent.includes(payload));
assert(!descendants(box).some(n => n.tagName === 'img' || n.tagName === 'script'));
assert(box.textContent.includes('Reported result (unverified): ' + payload));
assert(box.textContent.includes('In progress (reported)'));
assert(box.textContent.includes('Dependency / blocker: Kernel build'));
assert(box.textContent.includes('Completed (see result)'));
assert(box.textContent.includes('Failed'));
const planned = descendants(box).find(n => n.tagName === 'section' && n.textContent.startsWith('Tests to run'));
assert(planned.textContent.includes('To do'));
assert(planned.textContent.includes('Run a real DMA transfer'));
assert(!planned.textContent.includes('Read SPI registers'));

const failed = context.renderInvestigation({status: 'ERROR', error: 'Invalid investigation structure.'});
assert(failed.textContent.includes('Invalid investigation structure.'));
assert(descendants(failed).some(n => n.className === 'investigation-note fail'));

context.fixture = {topics: [{id: 'spi', title: payload, summary: 'Historical summary', status: 'PARTIAL',
  loaded: 'Historical board', done: ['Earlier observation'], next: ['Earlier plan'], features: [], investigation}], workers: []};
vm.runInContext('data = fixture; overview();', context);
const card = element('topics').children[0];
assert.equal(card.children[1].className, 'investigation');
assert.equal(card.children[2].tagName, 'details');
assert.equal(card.children[2].open, false);
assert(card.children[2].textContent.includes('Historical summary'));
assert(!card.children[1].textContent.includes('Historical summary'));
assert.equal(element('topics').children.length, 1);
console.log('INVESTIGATION UI PASS: text safety, missing/error states, independent tests, collapsed history');

context.fixture.performance = {status: 'MISSING', coverage: {}, models: [], missions: [], coordination: {}};
vm.runInContext('renderPerformance()', context);
let performance = element('performance');
assert(performance.textContent.includes('Worker performance'));
assert(performance.textContent.includes('Mission measurements'));
assert(performance.textContent.includes('Project coordination'));
assert(performance.textContent.includes('80% target'));
assert(performance.textContent.includes('— measured'));
assert(!performance.textContent.includes('0% measured'));
assert(performance.textContent.includes('No readable performance registry'));
context.fixture.performance = {status: 'OK', coverage: {attempts: 1, registries_opened: 1}, models: [],
 missions: [{run_id: payload, task_id: 't', model: 'glm-5.3-flash', mode: 'execution', status: 'FAILED', failure_kind: 'unknown',
 requests: null, tool_calls: 4, tests: 2, test_failures: 1, elapsed_s: 20, review: null}], coordination: {}};
context.fixture.occupancy = {status: 'PARTIAL', ratio: .5, covered_s: 5, active: 2, message: 'Insufficient history'};
vm.runInContext('renderPerformance()', context);
performance = element('performance');
assert(performance.textContent.includes(payload));
assert(performance.textContent.includes('50.0% measured'));
assert(performance.textContent.includes('Insufficient history'));
assert(performance.textContent.includes('Not evaluated'));
assert(!descendants(performance).some(n => n.tagName === 'img'));
assert(descendants(performance).some(n => n.tagName === 'details' && !n.open));
console.log('PERFORMANCE UI PASS: unknowns, target/measurement separation, text escaping, collapsed attempts');

document.querySelectorAll = () => [...ids.values()].flatMap(descendants)
  .filter(item => item.tagName === 'details' && item.dataset.disclosure);
const historyNode = element('topics').children[0].children[2];
historyNode.open = true;
const remembered = context.rememberDisclosures();
vm.runInContext('overview(); renderPerformance()', context);
context.restoreDisclosures(remembered);
assert.equal(element('topics').children[0].children[2].open, true);
console.log('SSE DISCLOSURE PASS: open history survives real content rerender');
