import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {test} from "node:test";
import {WinUIFallbackLog, WinUIFallbackStates} from "../upstream/firefox/browser/base/content/WinUIFallbackLog.sys.mjs";

function fixture({size = 0} = {}) {
  const files = new Map(), consoleLines = [], rotations = [];
  WinUIFallbackLog.resetForTesting();
  WinUIFallbackLog.persistence = {
    enabled: () => true,
    path: () => "profile/fenn-fallback.log",
    size: async () => size,
    read: async path => files.get(path) ?? "",
    rotate: async (from, to) => {rotations.push([from, to]); files.set(to, files.get(from) ?? ""); files.delete(from);},
    append: async (path, text) => files.set(path, (files.get(path) ?? "") + text),
    now: () => "2026-11-17T00:00:00.000Z",
    log: (line, kind) => consoleLines.push([kind, line]),
  };
  return {files, consoleLines, rotations, lines: () => (files.get("profile/fenn-fallback.log") ?? "").split("\n").filter(Boolean).map(l => l.split("\t"))};
}

test("entries carry their catalog kind, meaning and where to look, in the console and the file", async () => {
  const f = fixture();
  WinUIFallbackLog.record("tab-strip", "unrepresented-tab-controls", {details: {controls: 1, firstControl: "home-button"}});
  WinUIFallbackLog.record("tab-strip", "unrepresented-tab-controls", {state: "restored"});
  await WinUIFallbackLog.flush();
  assert.equal(f.consoleLines[0][0], "failure");
  assert.match(f.consoleLines[0][1], /^\[failure\] tab-strip fallback: unrepresented-tab-controls \(controls=1 firstControl=home-button\) - A visible control .* Look at: gWinUIPane\.hasUnreplacedTabControls$/);
  assert.equal(f.consoleLines[1][1], "[failure] tab-strip restored: unrepresented-tab-controls");
  const [fallback, restored] = f.lines();
  assert.deepEqual(fallback.slice(0, 6), ["2026-11-17T00:00:00.000Z", "tab-strip", "fallback", "unrepresented-tab-controls", "failure", "controls=1 firstControl=home-button"]);
  assert.match(fallback[6], /Look at: gWinUIPane\.hasUnreplacedTabControls$/);
  assert.deepEqual(restored, ["2026-11-17T00:00:00.000Z", "tab-strip", "restored", "unrepresented-tab-controls", "failure", "", ""]);
});

test("unknown surfaces and reasons are labelled and flagged for the catalog", async () => {
  const f = fixture();
  WinUIFallbackLog.record("Address Bar", "https://example.com/", {state: "bogus"});
  await WinUIFallbackLog.flush();
  assert.match(f.consoleLines[0][1], /^\[unknown\] unknown-surface fallback: unspecified - Not in the fallback catalog/);
  assert(!f.files.get("profile/fenn-fallback.log").includes("example"));
});

test("private windows are logged to the console but never written to the profile", async () => {
  const f = fixture();
  WinUIFallbackLog.record("address", "activation-stale", {privateWindow: true});
  await WinUIFallbackLog.flush();
  assert.match(f.consoleLines[0][1], /activation-stale \(private window\) - /);
  assert.equal(f.files.size, 0);
  assert.equal(WinUIFallbackLog.entries.length, 1);
});

test("details keep safe values, convert identifiers and drop text, URLs and objects", () => {
  fixture();
  const entry = WinUIFallbackLog.record("address", "not-activatable", {details: {
    check: "page", provider: "UrlbarProviderHeuristicFallback", pageLoading: true, queryAgeMs: 41.6,
    url: "https://example.com/", "Bad Key": "page", text: "typed words", nested: {a: 1}, nan: NaN,
    host: "youtube.com", errorAt: "https://example.com/a.js:1:2",
  }});
  assert.deepEqual(entry.details, {check: "page", provider: "urlbar-provider-heuristic-fallback", pageLoading: true, queryAgeMs: 42});
});

test("an error becomes its kebab-case name and first chrome frame, never its message", () => {
  fixture();
  const error = new TypeError("can't access https://example.com/secret");
  error.stack = "@https://example.com/page.js:3:1\n" +
    "publish@chrome://browser/content/WinUIPageContextMenu.sys.mjs:212:17\n" +
    "show@chrome://browser/content/browser-winui-pane.js:9:1\n";
  const entry = WinUIFallbackLog.record("page-context-menu", "publication-error", {details: {step: "prepare", error}});
  assert.deepEqual(entry.details, {step: "prepare", errorName: "type-error", errorAt: "publish@WinUIPageContextMenu.sys.mjs:212:17"});
  const withFile = Object.assign(new Error("x"), {fileName: "resource://gre/modules/Foo.sys.mjs", lineNumber: 7, columnNumber: 3, stack: ""});
  assert.equal(WinUIFallbackLog.record("bookmark-panel", "load-error", {details: {error: withFile}}).details.errorAt, "Foo.sys.mjs:7:3");
});

test("an oversized log is rotated once per run before appending", async () => {
  const f = fixture({size: 300 * 1024});
  WinUIFallbackLog.record("all-tabs", "list-too-large");
  await WinUIFallbackLog.flush();
  WinUIFallbackLog.record("all-tabs", "list-too-large");
  await WinUIFallbackLog.flush();
  assert.deepEqual(f.rotations, [["profile/fenn-fallback.log", "profile/fenn-fallback.log.1"]]);
  assert.equal(f.lines().length, 2);
});

test("logging failures never reach the surface that is falling back", async () => {
  fixture();
  WinUIFallbackLog.persistence.log = () => {throw new Error("no console");};
  WinUIFallbackLog.persistence.append = async () => {throw new Error("read-only profile");};
  assert.equal(WinUIFallbackLog.record("bookmark-panel", "load-error").reason, "load-error");
  await WinUIFallbackLog.flush();
});

test("surface states log transitions only, ignoring unknown states, with details on the fallback", () => {
  const f = fixture();
  const states = new WinUIFallbackStates();
  for (const reason of [undefined, null, "customizing", "customizing", undefined, null, null])
    states.note("tab-strip", reason, {windowAgeMs: 5});
  assert.deepEqual(f.consoleLines.map(([, line]) => line.split(" - ")[0]),
    ["[designed] tab-strip fallback: customizing (windowAgeMs=5)", "[designed] tab-strip restored: customizing (windowAgeMs=5)"]);
  assert.equal(states.get("tab-strip"), null);
});

test("the in-memory log keeps the newest 200 entries", () => {
  fixture();
  for (let i = 0; i < 205; i++) WinUIFallbackLog.record("page-context-menu", i < 5 ? "old" : "publication-error");
  assert.equal(WinUIFallbackLog.entries.length, 200);
  assert.equal(WinUIFallbackLog.entries[0].reason, "publication-error");
});

test("the report groups by reason, failures first, with detail value counts, for this run and the file", async () => {
  const f = fixture();
  WinUIFallbackLog.record("tab-strip", "fullscreen");
  WinUIFallbackLog.record("tab-strip", "fullscreen", {state: "restored"});
  for (const check of ["page", "page", "input"])
    WinUIFallbackLog.record("address", "activation-stale", {details: {check, pageLoading: check === "page"}});
  const [stale, fullscreen] = WinUIFallbackLog.report();
  assert.equal(stale.reason, "activation-stale");
  assert.equal(stale.kind, "failure");
  assert.equal(stale.fallbacks, 3);
  assert.deepEqual(stale.details.check, {page: 2, input: 1});
  assert.deepEqual(stale.details.pageLoading, {true: 2, false: 1});
  assert.match(stale.look, /activateWithReplay/);
  assert.deepEqual([fullscreen.reason, fullscreen.kind, fullscreen.fallbacks, fullscreen.restored], ["fullscreen", "designed", 1, 1]);
  const history = await WinUIFallbackLog.history();
  assert.deepEqual(history.map(g => [g.surface, g.reason, g.fallbacks, g.restored]), [["address", "activation-stale", 3, 0], ["tab-strip", "fullscreen", 1, 1]]);
  assert.deepEqual(history[0].details.check, {page: 2, input: 1});
});

// Every fixed reason the patched sources can record must be explained.
test("every reason recorded in the sources has a catalog entry", () => {
  const read = name => readFileSync(new URL(`../upstream/firefox/browser/base/content/${name}`, import.meta.url), "utf8");
  const known = (surfaces, reason) => surfaces.some(surface => WinUIFallbackLog.describe(surface, reason)[0] !== "unknown");
  const missing = [];
  const check = (surfaces, reasons, where) => {
    for (const reason of reasons) if (!known(surfaces, reason)) missing.push(`${where}: ${reason}`);
  };
  const literals = (source, pattern) => [...source.matchAll(pattern)].map(m => m[1]);
  const session = read("WinUIAddressSession.sys.mjs"), pane = read("browser-winui-pane.js"), toolbar = read("WinUIAddressToolbar.sys.mjs");
  const addressCalls = /(?:#fallback|addressFallback|recordAddressFallback|recordFallback|noteFallback)\(\s*"([a-z0-9-]+)"/g;
  check(["address", "navigation-toolbar"], [session, pane, toolbar].flatMap(s => literals(s, addressCalls)), "address");
  check(["address"], ["activation-stale", "activation-invalid-intent", "activation-rejected", "native-clipboard-handoff", "native-requested-handoff", "unspecified-handoff"], "address dispatcher");
  check(["navigation-toolbar"], literals(toolbar, /[?:] "(toolbar-[a-z-]+)"/g), "toolbar supported");
  check(["navigation-toolbar"], literals(pane.slice(pane.indexOf("toolbarFallbackReason() {"), pane.indexOf("toolbarFallbackDetails(")), /return "([a-z-]+)"/g).filter(r => r !== "native-row-inactive"), "navigation-toolbar");
  check(["tab-strip"], [...literals(pane.slice(pane.indexOf("stripVisibility() {"), pane.indexOf("publishPresentation(")), /reason = "([a-z-]+)"/g), "replacement-disabled"], "tab-strip");
  check(["startup"], literals(read("WinUIAutomaticStartup.sys.mjs"), /return "([a-z-]+)";/g).filter(r => !["about:home", "about:newtab"].includes(r)), "startup");
  check(["native-shell"], [...literals(pane, /logFallback\("native-shell", "([a-z-]+)"/g), ...literals(read("WinUIProcessStartup.sys.mjs"), /fallback\("([a-z-]+)"/g)], "native-shell");
  check(["divergence"], literals(read("WinUIDivergence.sys.mjs"), /"(tab-strip-[a-z-]+)"/g), "divergence");
  for (const [file, surface] of [["WinUIAllTabs.sys.mjs", "all-tabs"], ["WinUIGroupHeader.sys.mjs", "group-header"], ["WinUIPageContextMenu.sys.mjs", "page-context-menu"], ["WinUISelectedTranslationsPanel.sys.mjs", "selected-translations"], ["WinUIBookmarkPanel.sys.mjs", "bookmark-panel"]]) {
    const reasons = literals(read(file), new RegExp(`"${surface}",\\s*"([a-z-]+)"`, "g"));
    assert(reasons.length, `${file} records a ${surface} reason`);
    check([surface], reasons, surface);
  }
  assert.deepEqual(missing, []);
});
