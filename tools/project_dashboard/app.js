'use strict';

// All report content is text, including evidence. Never interpret log HTML.
const $ = id => document.getElementById(id);
const node = (tag, text, cls) => {
  const item = document.createElement(tag);
  if (text !== undefined) item.textContent = String(text);
  if (cls) item.className = cls;
  return item;
};
const LABELS = {
  PASS: 'Passed', FAIL: 'Failed', FAILED: 'Failed', RUNNING: 'In progress',
  ACTIVE: 'Active', PREPARED: 'Prepared', PENDING: 'Pending', TODO: 'To do',
  UNKNOWN: 'Unknown', INCONNU: 'Unknown', IDLE: 'Idle', BLOCKED: 'Blocked',
  REVIEW_PENDING: 'Review pending', COMPLETED: 'Complete, review pending', VERIFIED: 'Verified',
  ACCEPTED: 'Accepted', ACCEPTED_AFTER_CHANGES: 'Accepted after changes', REJECTED: 'Rejected',
  REVIEW_INCONCLUSIVE: 'Inconclusive review', REVIEW_UNKNOWN: 'Unverified review',
  NOT_TESTED: 'Not tested', MIXED: 'Partial', PARTIAL: 'Partial', STALE: 'Stale', INTERRUPTED: 'Interrupted',
  OBSERVED: 'Observed', ROUTED: 'Routed, qualification pending', TIMING_PASS: 'Timing passed', PLANNED: 'Planned',
  IMPLEMENTED: 'Implemented', HOST_VALIDATED: 'Host validated', NO_GAIN: 'Gain unproven',
  STARTING: 'Starting', FINALIZING: 'Finalizing', STOPPED: 'Stopped', NO_ACTIVE: 'Inactive', INCOMPLETE: 'Incomplete',
  ABSENT: 'Absent', NO_PROCESS: 'Process absent', SIMULATION_PASS: 'Simulation passed'
};
const LEVELS = {simulation: 'Simulation', hardware: 'On board', timing: 'Timing',
  local: 'Local software', visual: 'Visual', synthesis: 'Synthesis', software: 'Software',
  rtl: 'RTL simulation', integration: 'Integration', host: 'On host',
  performance: 'Performance', planned: 'Planned', review: 'Review', transfer: 'Transfer'};
let data = null;
let inFlight = false;
let lastHeartbeat = 0;
let collectionHealthy = false;
let signature = null;

function elapsedNode(tag, worker) {
  const item = node(tag, duration(worker.elapsed_s));
  if (category(worker.state) === 'running' && typeof worker.elapsed_s === 'number') {
    item.dataset.elapsed = worker.elapsed_s;
    item.dataset.observed = Date.now();
  }
  return item;
}

function category(status) {
  const key = String(status || 'UNKNOWN').toUpperCase();
  if (['PASS', 'VERIFIED', 'VALIDATED', 'ACCEPTED', 'ACCEPTED_AFTER_CHANGES', 'DONE'].includes(key)) return 'pass';
  if (['FAIL', 'FAILED', 'BLOCKED', 'ERROR', 'REJECTED'].includes(key)) return 'fail';
  if (['RUNNING', 'ACTIVE'].includes(key)) return 'running';
  if (['PENDING', 'PREPARED', 'TODO', 'PLANNED', 'NOT_TESTED', 'REVIEW_PENDING', 'MIXED', 'PARTIAL', 'STALE'].includes(key)) return 'pending';
  return 'neutral';
}

function badge(status) {
  return node('span', LABELS[String(status).toUpperCase()] || status || 'Unknown', 'badge ' + category(status));
}

function date(value) {
  if (value === null || value === undefined || value === '') return 'Not recorded';
  const when = new Date(typeof value === 'number' ? value * 1000 : value);
  return Number.isNaN(when.getTime()) ? String(value) : when.toLocaleString('en-GB', {month: 'short', day: 'numeric', hour: '2-digit', minute: '2-digit', second: '2-digit'});
}

function duration(value) {
  if (typeof value !== 'number') return '—';
  const seconds = Math.max(0, Math.floor(value));
  if (seconds < 60) return seconds + ' s';
  return (seconds >= 3600 ? Math.floor(seconds / 3600) + ' h ' : '') + Math.floor(seconds / 60) % 60 + ' min';
}

function readable(value) {
  if (value === null || value === undefined) return 'Not recorded';
  if (typeof value === 'string') return value;
  if (Array.isArray(value)) return value.map(readable).join(' · ');
  return Object.entries(value).map(([key, val]) => key + ' : ' + readable(val)).join(' · ');
}

function evidenceButton(path) {
  if (!path || typeof path !== 'string') return node('span', '—');
  const button = node('button', 'View evidence ↗', 'evidence');
  button.type = 'button'; button.title = path;
  button.onclick = () => openEvidence(path);
  return button;
}

function appendEvidence(parent, evidence) {
  if (evidence && typeof evidence === 'object' && !Array.isArray(evidence)) {
    const button = node('button', 'Activity details ↗', 'evidence');
    button.type = 'button';
    button.onclick = () => {
      $('evidencePath').textContent = 'Worker observation';
      $('evidenceMeta').textContent = 'Process identity and counter sources; no commands or keys exposed.';
      $('evidenceText').textContent = JSON.stringify(evidence, null, 2);
      $('evidenceDialog').showModal();
    };
    parent.append(button); return;
  }
  const paths = Array.isArray(evidence) ? evidence : [evidence];
  for (const path of paths) if (typeof path === 'string' && path) parent.append(evidenceButton(path));
}

async function openEvidence(path) {
  $('evidencePath').textContent = path;
  $('evidenceMeta').textContent = '';
    $('evidenceText').textContent = 'Loading…';
  $('evidenceDialog').showModal();
  try {
    const response = await fetch('/api/evidence?path=' + encodeURIComponent(path));
    const result = await response.json();
    if (!response.ok) throw new Error(result.error || 'Evidence unavailable');
    $('evidenceMeta').textContent = result.bytes + ' bytes · ' + (result.truncated ? 'Tail excerpt only' : 'SHA-256 ' + result.sha256);
    $('evidenceText').textContent = result.text;
  } catch (error) { $('evidenceText').textContent = error.message; }
}

function renderInvestigation(value) {
  const box = node('div', undefined, 'investigation');
  const investigation = value || {status: 'MISSING', error: 'No investigation has been recorded.'};
  if (investigation.status !== 'OK') {
    box.append(node('p', investigation.error || 'Investigation data is unavailable.',
      'investigation-note ' + (investigation.status === 'ERROR' ? 'fail' : 'pending')));
  }
  const grid = node('div', undefined, 'investigation-grid');
  const problem = investigation.problem || {};
  const identification = node('section', undefined, 'investigation-section');
  identification.append(node('h3', 'Problem identification'),
    node('p', problem.summary || 'Problem not documented.', 'problem-summary'));
  const established = problem.cause_status === 'ESTABLISHED';
  identification.append(node('span', established ? 'Cause established' : 'Cause unknown',
    'badge ' + (established ? 'pass' : 'pending')),
    node('p', problem.cause || 'The cause has not been established.'));
  if (problem.check?.evidence) appendEvidence(identification, problem.check.evidence);
  grid.append(identification);

  const diagnostics = node('section', undefined, 'investigation-section');
  diagnostics.append(node('h3', 'Diagnostics performed'));
  if (!investigation.observations?.length) diagnostics.append(node('p', 'No diagnostic result recorded.'));
  for (const observation of investigation.observations || []) {
    const item = node('div', undefined, 'investigation-item');
    const check = observation.check || {status: 'UNKNOWN'};
    item.append(node('small', observation.id || 'Unidentified observation', 'investigation-id'),
      node('strong', observation.action || 'Diagnostic not documented.'), badge(check.status));
    const verified = ['PASS', 'FAIL', 'OBSERVED'].includes(check.status);
    item.append(node('p', (verified ? 'Result: ' : 'Reported result (unverified): ') +
      (observation.result || 'No result recorded.')));
    if (check.level) item.append(node('small', 'Scope: ' + (LEVELS[check.level] || check.level)));
    appendEvidence(item, check.evidence); diagnostics.append(item);
  }
  grid.append(diagnostics);

  const plan = node('section', undefined, 'investigation-section');
  plan.append(node('h3', 'Tests to run'));
  if (!investigation.next_tests?.length) plan.append(node('p', 'No next test recorded.'));
  for (const test of investigation.next_tests || []) {
    const item = node('div', undefined, 'investigation-item');
    item.append(node('small', test.id || 'Unidentified test', 'investigation-id'),
      node('strong', test.action || 'Test action not documented.'));
    // Plan state is reported by the project owner, not inferred from a worker.
    item.append(test.state === 'RUNNING'
      ? node('span', 'In progress (reported)', 'badge running') : test.state === 'DONE'
        ? node('span', 'Completed (see result)', 'badge neutral') : badge(test.state || 'UNKNOWN'));
    item.append(node('p', 'Expected: ' + (test.expected || 'Expected result not documented.')));
    if (test.dependency) item.append(node('p', 'Dependency / blocker: ' + test.dependency, 'dependency'));
    if (test.state === 'DONE' && test.check) item.append(badge(test.check.status));
    appendEvidence(item, test.check?.evidence); plan.append(item);
  }
  grid.append(plan); box.append(grid); return box;
}

function overview() {
  const topics = data.topics || [], workers = data.workers || [];
  const features = topics.flatMap(t => t.features || []);
  const tests = features.flatMap(f => f.tests || []);
  const active = workers.filter(w => category(w.state) === 'running').length;
  $('totals').replaceChildren();
  for (const [label, value, note] of [
    ['Topics', topics.length, 'Boards and software tracked separately'],
    ['Documented features', features.length, 'State and scope recorded'],
    ['Referenced test results', tests.length, 'Successes and failures retained'],
    ['Verified active workers', active, 'Observed process identities']
  ]) {
    const box = node('div', undefined, 'stat');
    box.append(node('span', label), node('strong', value), node('small', note));
    $('totals').append(box);
  }
  $('topics').replaceChildren();
  for (const topic of topics) {
    const article = node('article', undefined, 'topic');
    const top = node('div', undefined, 'topic-top');
    const title = node('div', undefined, 'topic-title');
    title.append(node('h2', topic.title));
    const loaded = node('div', undefined, 'loaded');
    loaded.append(node('b', 'LAST DOCUMENTED BOARD VERSION'), node('span', readable(topic.loaded)));
    top.append(title);
    const history = node('details', undefined, 'topic-history');
    history.dataset.disclosure = 'topic:' + topic.id;
    history.append(node('summary', 'History, loaded version and earlier work'));
    const body = node('div', undefined, 'topic-body');
    body.append(badge(topic.status), node('p', topic.summary), loaded);
    for (const [key, label] of [['done', 'EARLIER COMPLETED WORK'], ['next', 'EARLIER PLANNED WORK']]) {
      const group = node('div');
      const list = node('ul', undefined, 'checklist ' + key);
      for (const text of topic[key] || []) list.append(node('li', readable(text)));
      group.append(node('div', label, 'section-label'), list); body.append(group);
    }
    const link = node('a', 'All features, tests and evidence →', 'topic-link');
    link.href = '#features';
    link.onclick = () => { $('topicFilter').value = topic.id; renderFeatures(); };
    body.append(link); history.append(body);
    article.append(top, renderInvestigation(topic.investigation), history); $('topics').append(article);
  }
  $('workersPreview').replaceChildren();
  const ordered = [...workers].sort((a, b) => (category(b.state) === 'running') - (category(a.state) === 'running')).slice(0, 5);
  if (!ordered.length) $('workersPreview').append(node('p', 'No verifiable worker in the current collection.'));
  for (const worker of ordered) {
    const row = node('div', undefined, 'worker-preview');
    const description = node('span', worker.title || worker.task || 'Task not recorded');
    description.append(node('small', worker.model || 'Unknown model'));
    row.append(badge(worker.state), description, elapsedNode('span', worker));
    $('workersPreview').append(row);
  }
  $('workerCount').textContent = active;
}

// Every number has a known-count denominator. Incomplete measurement is not 0.
function measured(summary, formatter = value => String(value)) {
  if (!summary || summary.value === null || summary.value === undefined) return '—';
  const suffix = summary.known < summary.total ? ` (${summary.known}/${summary.total} measured)` : '';
  return formatter(summary.value) + suffix;
}

function metricTable(headers, rows) {
  const wrap = node('div', undefined, 'table-scroll');
  const table = node('table'), head = node('thead'), line = node('tr'), body = node('tbody');
  for (const heading of headers) line.append(node('th', heading));
  head.append(line);
  for (const cells of rows) {
    const row = node('tr');
    for (const value of cells) {
      const cell = node('td');
      cell.append(typeof value === 'object' && value !== null ? value : node('span', value ?? '—'));
      row.append(cell);
    }
    body.append(row);
  }
  table.append(head, body); wrap.append(table); return wrap;
}

function renderOccupancy(value) {
  const box = node('div', undefined, 'occupancy');
  const sample = value || {status: 'MISSING', target: .8, capacity: 4, ratio: null};
  const ratio = typeof sample.ratio === 'number' && Number.isFinite(sample.ratio) ? sample.ratio : null;
  const heading = node('div', undefined, 'occupancy-heading');
  heading.append(node('strong', 'OpenCode execution occupancy'),
    node('strong', ratio === null ? '— measured' : (ratio * 100).toFixed(1) + '% measured'),
    node('span', '80% target · 4 execution slots', 'pill'));
  const progress = node('progress'); progress.max = 1; progress.value = ratio ?? 0;
  progress.setAttribute('aria-label', 'Measured occupancy; target eighty percent');
  if (ratio === null) progress.hidden = true;
  box.append(heading, progress,
    node('p', sample.message || 'No measured occupancy history is available.'),
    node('small', `${duration(sample.covered_s)} observed of 15 min · ${sample.active ?? '—'} verified executing now. ` +
      'Queued, blocked, review-pending and unproven processes are excluded.'));
  if (sample.excluded?.unproven_or_stale) box.append(node('p',
    sample.excluded.unproven_or_stale + ' live candidate(s) lack recent execution evidence.', 'dependency'));
  box.append(node('small', 'Conservative sample intervals; includes tool execution, not provider GPU utilisation.'));
  return box;
}

function renderPerformance() {
  const host = $('performance');
  if (!host) return;
  host.replaceChildren();
  const perf = data.performance || {status: 'MISSING', models: [], missions: [], coverage: {}};
  const coverage = perf.coverage || {};
  const panel = node('section', undefined, 'panel performance-panel');
  panel.append(node('h2', 'Worker performance'), renderOccupancy(data.occupancy));
  panel.append(node('p', `${coverage.attempts ?? '—'} registered attempts · ${coverage.registries_opened ?? '—'} local registries. ` +
    'Exact models and execution modes remain separate; this is not the provider billing total.', 'footnote'));
  if (perf.status !== 'OK') panel.append(node('p',
    perf.status === 'MISSING' ? 'No readable performance registry has been recorded.' :
      'Performance coverage is incomplete: ' + readable(coverage.issues) + (coverage.limited ? ' · collection limit reached' : ''),
    'investigation-note pending'));
  const rows = (perf.models || []).map(group => {
    const identity = node('span', group.model);
    identity.append(node('small', group.mode));
    const quality = group.quality || {};
    const score = quality.mean === null || quality.mean === undefined ? '— no verified score' :
      quality.mean.toFixed(1) + '/100 · ' + quality.known + '/' + quality.total + ' reviewed';
    const outcome = count => measured({value: group.status_known ? count : null, known: group.status_known, total: group.attempts});
    const truncated = measured({value: group.truncation_known ? group.truncated : null, known: group.truncation_known, total: group.attempts});
    const outcomes = node('span', `${outcome(group.completed)} completed · ${outcome(group.failed)} failed · ${truncated} truncated`);
    outcomes.append(node('small', `${group.accepted} accepted (${group.accepted_after_changes} after changes) · ${group.rejected} rejected`),
      node('small', `${group.review_pending} await review · ${group.infrastructure_failures} infrastructure / ${group.unknown_failures} unattributed failures`));
    const runtime = node('span', duration(group.duration?.median_s) + ' median');
    runtime.append(node('small', duration(group.duration?.p90_s) + ' p90 · ' + (group.duration?.known ?? 0) + '/' + group.attempts + ' measured'),
      node('small', 'Review: ' + measured(group.review_seconds, duration) + ' · corrections: ' + measured(group.rework_seconds, duration)));
    return [identity, `${group.missions} missions / ${group.attempts} attempts`, outcomes,
      measured(group.requests) + ' / ' + measured(group.tool_calls),
      measured(group.tests) + ' / ' + measured(group.test_failures), runtime, score];
  });
  panel.append(metricTable(['Model / mode', 'Work units', 'Outcomes', 'Requests / tools', 'Test commands / failures', 'Measured time', 'Verified quality'], rows),
    node('p', 'Failed test commands include deliberate initial failures. They are not model-quality failures. Mixed domains and difficulty levels are not a model ranking; review scores cover only verified evaluations.', 'footnote'));
  host.append(panel);

  const missions = node('section', undefined, 'panel performance-panel');
  missions.append(node('h2', 'Mission measurements'));
  const disclosure = node('details');
  disclosure.dataset.disclosure = 'performance-missions';
  disclosure.append(node('summary', 'Recorded attempts, contexts and individual reviews (' + (perf.missions || []).length + ')'));
  disclosure.append(metricTable(['Attempt / context', 'Model / mode', 'Result', 'Requests / tools', 'Tests / failures', 'Model time / review', 'Quality'],
    (perf.missions || []).map(mission => {
      const identity = node('span', mission.run_id);
      identity.append(node('small', (mission.task_id || 'Task unknown') + ' · ' + [mission.domain, mission.task_type, mission.difficulty].map(x => x || 'unknown').join(' / ')));
      const result = node('span', mission.status);
      result.append(node('small', 'Failure attribution: ' + mission.failure_kind));
      if (mission.truncated === true) result.append(node('small', 'Output truncated'));
      const quality = mission.review;
      const reviewed = node('span', quality?.state || 'Not evaluated');
      if (quality?.score !== null && quality?.score !== undefined) reviewed.append(node('small', quality.score + '/100'));
      if (quality?.evidence) reviewed.append(evidenceButton(quality.evidence));
      return [identity, mission.model + ' / ' + mission.mode, result,
        (mission.requests ?? '—') + ' / ' + (mission.tool_calls ?? '—'),
        (mission.tests ?? '—') + ' / ' + (mission.test_failures ?? '—'),
        duration(mission.elapsed_s) + ' / ' + duration(quality?.review_s), reviewed];
    })));
  missions.append(disclosure); host.append(missions);

  const lead = perf.coordination || {};
  const coordination = node('section', undefined, 'panel performance-panel');
  coordination.append(node('h2', 'Project coordination'), node('p',
    'Codex: architecture, diagnostic decisions, integration and independent review. Only explicitly recorded measurements are shown.'));
  coordination.append(metricTable(['Measurement start', 'Active review', 'Active integration', 'Model tokens', 'Hardware DMA verification'], [[
    date(lead.started_at), duration(lead.active_review_s), duration(lead.active_integration_s), lead.model_tokens ?? '—',
    lead.hardware_dma_test_passed === true ? 'Recorded as passed' : lead.hardware_dma_test_passed === false ? 'Not yet verified' : 'Unknown'
  ]]));
  coordination.append(node('p', 'Missing measurements remain unknown. Wall time is not reconstructed as active work; no self-awarded quality score.', 'footnote'));
  if (lead.evidence) coordination.append(evidenceButton(lead.evidence));
  host.append(coordination);
}

function renderFeatures() {
  if (!data) return;
  const topicId = $('topicFilter').value, filter = $('stateFilter').value;
  const search = $('search').value.toLocaleLowerCase('en');
  $('featureList').replaceChildren(); let count = 0;
  for (const topic of data.topics || []) {
    if (topicId !== 'all' && topic.id !== topicId) continue;
    for (const feature of topic.features || []) {
      const tests = feature.tests || [];
      if (filter !== 'all' && category(feature.state) !== filter && !tests.some(t => category(t.status) === filter)) continue;
      if (search && !JSON.stringify([topic.title, feature]).toLocaleLowerCase('en').includes(search)) continue;
      count++;
      const section = node('article', undefined, 'feature');
      const heading = node('div', undefined, 'feature-heading');
      heading.append(node('h3', feature.name), badge(feature.state), node('small', topic.title));
      section.append(heading);
      if (feature.detail) section.append(node('p', feature.detail));
      if (!tests.length) section.append(node('p', 'No test result referenced.'));
      for (const test of tests) {
        const row = node('div', undefined, 'test-row');
        row.append(node('span', LEVELS[test.level] || test.level || 'Scope not recorded', 'test-level'), badge(test.status), node('span', test.detail || 'Scope not recorded', 'test-detail'));
        const proof = node('div'); appendEvidence(proof, test.evidence); row.append(proof); section.append(row);
      }
      $('featureList').append(section);
    }
  }
  $('empty').hidden = count > 0;
}

function renderWorkers() {
  const workers = data.workers || [];
  $('workerRows').replaceChildren(); $('modelSummary').replaceChildren();
  for (const model of ['deepseek-v4.1-flash', 'glm-5.3-flash', 'minimax-m3.1-flash', 'beam']) {
    const entries = workers.filter(w => w.model === model);
    const active = entries.filter(w => category(w.state) === 'running').length;
    const card = node('div', model, 'model');
    card.append(node('small', active ? active + ' verified active task(s)' : entries.length ? 'No verified active task' : 'No documented activity'));
    $('modelSummary').append(card);
  }
  for (const worker of workers) {
    const row = node('tr'), title = node('td', worker.model || 'Unknown');
    title.append(node('small', worker.title || worker.task || 'Task not recorded'));
    if (worker.title && worker.task) title.append(node('small', worker.task));
    if (worker.run_id) title.append(node('small', 'Attempt: ' + worker.run_id));
    const state = node('td'); state.append(badge(worker.state));
    if (worker.detail) state.append(node('small', worker.detail));
    const proof = node('td'); appendEvidence(proof, worker.evidence);
    // A review judges one completed attempt; it does not change process state
    // or erase failed tests. Unknown scores stay absent rather than becoming 0.
    if (worker.review) {
      const review = worker.review;
      const score = typeof review.score === 'number' ? ' · ' + review.score + '/100' : '';
      state.append(node('small', 'Review : ' + (LABELS[review.state] || review.state) + score));
      if (review.evaluated_at) state.append(node('small', date(review.evaluated_at)));
      if (review.evidence) proof.append(evidenceButton(review.evidence));
    }
    row.append(title, state, elapsedNode('td', worker),
      node('td', (worker.requests ?? '—') + ' / ' + (worker.tool_calls ?? '—')),
      node('td', (worker.tests ?? '—') + ' / ' + (worker.failures ?? '—')),
      node('td', date(worker.last_activity)), proof);
    $('workerRows').append(row);
  }
}

function renderActivity() {
  $('builds').replaceChildren(); $('events').replaceChildren();
  for (const build of data.builds || []) {
    const item = node('div', undefined, 'build'), description = node('div');
    description.append(node('h3', build.name), node('p', build.detail));
    if (build.updated_at) description.append(node('p', 'Last observation: ' + date(build.updated_at), 'footnote'));
    appendEvidence(description, build.evidence);
    item.append(badge(build.state), description); $('builds').append(item);
  }
  for (const event of data.events || []) {
    const item = node('article', undefined, 'event');
    item.append(node('time', date(event.time) + (event.topic ? ' · ' + event.topic : '')),
      node('h3', event.title), node('p', event.detail));
    appendEvidence(item, event.evidence); $('events').append(item);
  }
}

function navigate() {
  const key = location.hash.slice(1);
  const view = ['overview', 'features', 'workers', 'activity'].includes(key) ? key : 'overview';
  for (const section of document.querySelectorAll('.view')) section.hidden = section.id !== view;
  for (const link of document.querySelectorAll('nav a')) {
    link.classList.toggle('active', link.dataset.view === view);
    if (link.dataset.view === view) $('pageTitle').textContent = link.textContent.replace(/\s+\d+$/, '');
  }
}

function rememberDisclosures() {
  return new Set([...document.querySelectorAll('details[data-disclosure]')]
    .filter(item => item.open).map(item => item.dataset.disclosure));
}

function restoreDisclosures(opened) {
  for (const item of document.querySelectorAll('details[data-disclosure]')) {
    item.open = opened.has(item.dataset.disclosure);
  }
}

function acceptSnapshot(received) {
  // A failed registry read is not an empty project. Keep any previous valid
  // snapshot visibly stale; heartbeats alone must not clear this error.
  if (received.registry_status !== 'OK') {
    const reason = received.registry_status === 'ERROR' && typeof received.registry_error === 'string'
      ? received.registry_error : 'Registry status is missing or invalid.';
    unavailable('Project registry unavailable: ' + reason);
    return;
  }
  if (!Array.isArray(received.topics)) throw new Error('Invalid collection format.');
  data = received;
  const meaningful = {...received};
  delete meaningful.generated_at; delete meaningful.served_at;
  meaningful.workers = (received.workers || []).map(worker => {
    const copy = {...worker}; delete copy.elapsed_s; return copy;
  });
  const nextSignature = JSON.stringify(meaningful);
  if (nextSignature !== signature) {
    const opened = rememberDisclosures();
    const selected = $('topicFilter').value;
    $('topicFilter').replaceChildren(new Option('All topics', 'all'));
    for (const topic of data.topics) $('topicFilter').append(new Option(topic.title, topic.id));
    $('topicFilter').value = [...$('topicFilter').options].some(o => o.value === selected) ? selected : 'all';
    overview(); renderPerformance(); renderFeatures(); renderWorkers(); renderActivity();
    restoreDisclosures(opened);
    signature = nextSignature;
  }
  collectionHealthy = true;
  heartbeat(received.generated_at || received.served_at);
}

function heartbeat(when) {
  lastHeartbeat = Date.now();
  if (!collectionHealthy) return;
  $('connection').textContent = 'Live'; $('connection').className = 'badge pass';
  $('updated').textContent = 'Observed: ' + date(when);
  $('error').hidden = true;
}

function unavailable(message) {
  collectionHealthy = false;
  $('connection').textContent = 'Data unavailable'; $('connection').className = 'badge fail';
  $('error').textContent = message + (data
    ? ' The last valid snapshot remains visible; it is not a current status.'
    : ' No valid project snapshot has been loaded.');
  $('error').hidden = false;
}

async function refresh() {
  if (inFlight) return;
  inFlight = true; $('refresh').disabled = true;
  try {
    const response = await fetch('/api/status', {cache: 'no-store', signal: AbortSignal.timeout(8000)});
    if (!response.ok) throw new Error('The server did not return a valid collection.');
    acceptSnapshot(await response.json());
  } catch (error) {
    unavailable(error.message);
  } finally { inFlight = false; $('refresh').disabled = false; }
}

function connectStream() {
  const stream = new EventSource('/api/events');
  stream.addEventListener('snapshot', event => {
    try { acceptSnapshot(JSON.parse(event.data)); }
    catch (error) { unavailable(error.message); }
  });
  stream.addEventListener('heartbeat', event => {
    try { heartbeat(JSON.parse(event.data).time); }
    catch { unavailable('Invalid collection heartbeat.'); }
  });
  stream.addEventListener('collection_error', () => unavailable('The server cannot read the evidence.'));
  stream.onerror = () => unavailable('Stream interrupted; reconnecting automatically.');
  window.addEventListener('pagehide', () => stream.close(), {once: true});
}

$('refresh').onclick = refresh;
$('closeEvidence').onclick = () => $('evidenceDialog').close();
for (const id of ['topicFilter', 'stateFilter', 'search']) $(id).addEventListener('input', renderFeatures);
window.addEventListener('hashchange', navigate);
navigate(); refresh(); connectStream();
setInterval(() => {
  if (lastHeartbeat && Date.now() - lastHeartbeat > 4500 && collectionHealthy) unavailable('No observation received for more than four seconds.');
  if (collectionHealthy) for (const item of document.querySelectorAll('[data-elapsed]')) {
    item.textContent = duration(Number(item.dataset.elapsed) + (Date.now() - Number(item.dataset.observed)) / 1000);
  }
}, 1000);
