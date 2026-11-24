import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {test} from "node:test";
import {hashIds, hashSlots, stripDigest, WinUIDivergenceCheck} from "../upstream/firefox/browser/base/content/WinUIDivergence.sys.mjs";

const vectors = JSON.parse(readFileSync(new URL("./fixtures/divergence-digest-vectors.json", import.meta.url), "utf8"));

function timers() {
  const queue = new Map();
  let next = 1;
  return {
    queue,
    setTimeout: (fn, delay) => (queue.set(next, {fn, delay}), next++),
    clearTimeout: id => queue.delete(id),
    run() {
      const [[id, {fn}]] = queue;
      queue.delete(id);
      fn();
    },
  };
}

function fixture(expected = () => stripDigest({tabRevision: 4, stripRevision: 7, tabs: [1, 2, 3], selected: 2, layout: [{group: 9, tab: 0}, {group: 9, tab: 1}, {group: 0, tab: 2}, {group: 0, tab: 3}]})) {
  const sent = [], logged = [], clock = timers();
  const check = new WinUIDivergenceCheck({expected, send: digest => sent.push(digest), log: (reason, details) => logged.push([reason, details]), intervalMs: 30000, confirmMs: 2000, timers: clock});
  return {check, sent, logged, clock};
}

test("hashes match ShellCore's shared vectors", () => {
  for (const {ids, hash} of vectors.ids) assert.equal(hashIds(ids), hash, JSON.stringify(ids));
  for (const {slots, hash} of vectors.slots) assert.equal(hashSlots(slots.map(([group, tab]) => ({group, tab}))), hash, JSON.stringify(slots));
});

test("a digest carries counts, hashes and revisions, never titles", () => {
  const digest = stripDigest({tabRevision: 4, stripRevision: 7, tabs: [1, 2, 3], selected: 2, layout: [{group: 5, tab: 0}, {group: 5, tab: 1}, {group: 0, tab: 2}]});
  assert.deepEqual(Object.keys(digest).sort(), ["groups", "hasLayout", "layoutHash", "selected", "stripRevision", "tabHash", "tabRevision", "tabs"]);
  assert.equal(digest.tabs, 3);
  assert.equal(digest.groups, 1);
  assert.equal(digest.tabHash, 2034659765);
  assert.equal(digest.layoutHash, hashSlots([{group: 5, tab: 0}, {group: 5, tab: 1}, {group: 0, tab: 2}]));
  assert.equal(stripDigest({tabRevision: 1, stripRevision: 1, tabs: [], selected: 0, layout: null}).hasLayout, false);
});

test("checks run on the interval and are skipped while Firefox is unsettled", () => {
  let settled = false;
  const f = fixture(() => (settled ? stripDigest({tabRevision: 1, stripRevision: 1, tabs: [1], selected: 1, layout: null}) : null));
  f.check.start();
  assert.equal([...f.clock.queue.values()][0].delay, 30000);
  f.clock.run();
  assert.equal(f.sent.length, 0);
  assert.equal(f.check.counts.skipped, 1);
  settled = true;
  f.clock.run();
  assert.equal(f.sent.length, 1);
  assert.equal(f.sent[0].check, 1);
  assert.equal(f.check.counts.checks, 1);
});

test("a suspect is confirmed soon and a report is logged once with fixed details", () => {
  const f = fixture();
  f.check.start();
  f.check.check();
  assert.equal(f.check.receive({kind: "strip-divergence", check: 1, outcome: "suspect", mask: 5}), true);
  assert.equal([...f.clock.queue.values()][0].delay, 2000);
  f.clock.run();
  assert.equal(f.sent.length, 2);
  f.check.receive({kind: "strip-divergence", check: 2, outcome: "report", mask: 5, tabs: 2, groups: 1, hasLayout: true, hasSelected: true, tabRevision: 4, stripRevision: 7});
  f.check.receive({kind: "strip-divergence", check: 2, outcome: "reported", mask: 5});
  assert.equal(f.logged.length, 1);
  const [reason, details] = f.logged[0];
  assert.equal(reason, "tab-strip-mismatch");
  assert.deepEqual(details, {mask: 5, shownTabs: 2, shownGroups: 1, shownLayout: true, shownSelected: true, diffTabCount: true, diffSelected: true, expectedTabs: 3, expectedGroups: 1, expectedSelected: true, tabRevisionLag: 0, stripRevisionLag: 0});
  assert.deepEqual([f.check.counts.suspects, f.check.counts.reports, f.check.counts.repeats], [1, 1, 1]);
});

test("a lagging revision is logged as stale with its lag", () => {
  const f = fixture();
  f.check.check();
  f.check.receive({check: 1, outcome: "report", mask: 32, tabs: 3, groups: 1, hasLayout: true, hasSelected: true, tabRevision: 3, stripRevision: 7});
  assert.equal(f.logged[0][0], "tab-strip-stale");
  assert.equal(f.logged[0][1].tabRevisionLag, 1);
  assert.equal(f.logged[0][1].diffTabRevision, true);
});

test("malformed answers, busy answers and refused checks change nothing else", () => {
  const f = fixture();
  assert.equal(f.check.receive({check: 1, outcome: "match", mask: 0}), false);
  assert.equal(f.check.receive({check: "1", outcome: "report", mask: 1}), false);
  assert.equal(f.check.receive({check: 1, outcome: "busy", mask: 0}), true);
  assert.equal(f.check.counts.busy, 1);
  assert.equal(f.logged.length, 0);
  const g = new WinUIDivergenceCheck({expected: () => ({tabs: 0}), send: () => { throw new Error("refused"); }, log: () => {}, timers: timers()});
  assert.equal(g.check(), false);
  assert.equal(g.counts.refused, 1);
  g.refused();
  assert.equal(g.counts.refused, 2);
});

test("an interval of zero never arms a check", () => {
  const clock = timers();
  const check = new WinUIDivergenceCheck({expected: () => null, send: () => {}, log: () => {}, intervalMs: 0, timers: clock});
  check.start();
  assert.equal(clock.queue.size, 0);
  check.stop();
});
