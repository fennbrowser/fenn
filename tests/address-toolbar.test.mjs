import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import test from "node:test";
import vm from "node:vm";
import {readActionStamp,actionStampMatches} from "../upstream/firefox/browser/base/content/WinUIActionStamp.sys.mjs";

const source = readFileSync(new URL("../upstream/firefox/browser/base/content/WinUIAddressToolbar.sys.mjs", import.meta.url), "utf8")
  .replace("export class WinUIAddressToolbar", "this.WinUIAddressToolbar = class WinUIAddressToolbar");

function fixture() {
  const calls = [];
  const elements = new Map();
  const listeners = new Map();
  function element() {
    const attributes = new Map();
    return {
      attributes, setAttribute(k,v) { attributes.set(k,v); calls.push(["attribute",k,v]); },
      hasAttribute(k) { return attributes.has(k); },
      toggleAttribute(k, force) {
        if (force) attributes.set(k, "");
        else attributes.delete(k);
      },
      style:{},
      removeAttribute(k) { attributes.delete(k); }, getAttribute(k) { return attributes.get(k); },
      append() {}, after() {}, remove() { this.removed = true; }, focus() {calls.push(["proxy-focus"]);}, addEventListener(k,fn) { listeners.set(k,fn); }, removeEventListener() {},
      getBoundingClientRect() { return {x:100,y:40,width:600,height:32}; },
    };
  }
  const slot = element(), input = element(), switcher = element(), root = element();
  input.closest = () => slot;
  input.setAttribute("placeholder", "Localized address");
  const prefs = new Map([["fenn.winui.navigation.toolbar.enabled",true]]);
  const owner = {attached:true,element:element(),schedule() {},invalidateAddress() {},
    addressSession:{releaseNativePresentation() {calls.push(["release"]);}},
    addressAvailable() {
      return !window.PrivateBrowsingUtils.isWindowPrivate(window) || prefs.get("fenn.winui.address.private") !== false;
    },
    recordAddressFallback(reason,{surface="address"}={}) {calls.push(["fallback-reason",reason]);calls.push(["fallback-surface",surface]);},
    logFallback(surface,reason,state) {calls.push(["fallback-log",surface,reason,state]);},
    addressFallback(reason) {calls.push(["fallback"]); this.recordAddressFallback(reason); toolbar.restore();}};
  const window = {document:{documentElement:root,querySelectorAll:()=>[...elements.values()],createElementNS:element,getElementById:id=>elements.get(id)},
    docShell:{outerWindowID:1},
    clearTimeout,
    gURLBar:{inputField:input,querySelector:()=>switcher,focus() {calls.push(["firefox-focus"]);}},
    commandListeners:[],
    addEventListener(type,listener,capture) {this.commandListeners.push({type,listener,capture});},
    removeEventListener(type,listener) {this.commandListeners=this.commandListeners.filter(e=>e.listener!==listener);},
    gBrowser:{addTabsProgressListener() {},removeTabsProgressListener() {}},
    windowUtils:{updateWinUIAddress(...args) {calls.push(["host",...args]); return window.acceptHost;}},
    acceptHost:true,requestAnimationFrame(callback) {callback(); return 0;},cancelAnimationFrame() {},
    PrivateBrowsingUtils:{isWindowPrivate:()=>false},ResizeObserver:class {constructor(callback) {this.callback=callback;} observe() {} unobserve() {} disconnect() {}},
    MutationObserver:class {observe() {} disconnect() {}},
    MouseEvent:class {constructor(type, args) {this.type=type;Object.assign(this,args);}}};
  root.hasAttribute = k => root.attributes.has(k);
  const context = vm.createContext({Services:{obs:{addObserver(){},removeObserver(){}},prefs:{getBoolPref:(k,fallback)=>prefs.get(k) ?? fallback,getCharPref:(k,fallback)=>prefs.get(k) ?? fallback,addObserver(){},removeObserver(){}}},console});
  Object.assign(context,{readActionStamp,actionStampMatches});
  vm.runInContext(readFileSync(new URL("../upstream/firefox/browser/base/content/WinUIHistoryMenu.sys.mjs",import.meta.url),"utf8").replace(/^import\b[^;]*;$/m,"").replace("export class WinUIHistoryMenu","this.WinUIHistoryMenu=class WinUIHistoryMenu"),context);
  vm.runInContext(readFileSync(new URL("../upstream/firefox/browser/base/content/WinUINavigationState.sys.mjs",import.meta.url),"utf8").replace(/^export /gm,"")+";this.WinUINavigationState=WinUINavigationState;this.NAVIGATION_COMMANDS=NAVIGATION_COMMANDS;",context);
  vm.runInContext(readFileSync(new URL("../upstream/firefox/browser/base/content/WinUIProductMenu.sys.mjs",import.meta.url),"utf8").replace(/^export /gm,"")+";this.WinUIProductMenu=WinUIProductMenu;",context);
  const bookmarksSource = readFileSync(new URL("../upstream/firefox/browser/base/content/WinUIBookmarksToolbar.sys.mjs", import.meta.url), "utf8")
    .replace(/^import\b[^;]*;$/gm, "")
    .replace("export class WinUIBookmarksToolbar", "this.WinUIBookmarksToolbar = class WinUIBookmarksToolbar");
  context.PrivateBrowsingUtils = window.PrivateBrowsingUtils;
  vm.runInContext(bookmarksSource, context);
  context.ChromeUtils={importESModule:()=>({WinUIBackForwardMenu:class {snapshot(){return {enabled:false};}dismiss(){}close(){}},WinUIPageContextMenu:class {snapshot(){return {enabled:false};}dismiss(){}close(){}},WinUISelectedTranslationsPanel:class {snapshot(){return {enabled:false};}dismiss(){}close(){}},WinUITranslationsPanel:class {snapshot(){return {enabled:false};}dismiss(){}close(){}},WinUIConnectionPanel:class {snapshot(){return {enabled:false};}dismiss(){}close(){}},WinUINotificationPanel:class {snapshot(){return {enabled:false};}dismiss(){}close(){}},WinUISitePermissionsPanel:class {snapshot(){return {enabled:false};}dismiss(){}close(){}},WinUIBookmarkPanel:class {snapshot(){return {enabled:false};}dismiss(){}retire(){}close(){}},WinUIProfilerPanel:class {snapshot(){return {enabled:false};}dismiss(){}close(){}},WinUIPrivacyPanels:class {snapshot(){return {forgetPanel:{enabled:false},clearPrivatePanel:{enabled:false}};}dismissAll(){}close(){}},WinUITabGroupsMenu:class {snapshot(){return {enabled:false};}close(){}},WinUIDeveloperMenu:class {snapshot(){return {enabled:false};}close(){}},WinUIOverflowMenu:class {snapshot(){return {enabled:true};}close(){}},WinUIProfileMenu:class {snapshot(){return {enabled:true};}close(){}},WinUIDownloadsPanel:class {snapshot(){return {enabled:true};}close(){}},WinUIHistoryMenu:context.WinUIHistoryMenu,WinUIProductMenu:context.WinUIProductMenu,
    FennAdblockService:{active:false,preparing:false,controls:()=>({enabled:false,site:false,excepted:false,canEnable:true,status:"off"}),updateControls:()=>({lastSuccess:0,canCheck:false,status:"paused"})},
    WinUIBookmarksToolbar:context.WinUIBookmarksToolbar,
    WinUINavigationState:context.WinUINavigationState,NAVIGATION_COMMANDS:context.NAVIGATION_COMMANDS})};
  vm.runInContext(source, context);
  const toolbar = new context.WinUIAddressToolbar(window, owner);
  toolbar.row.getBoundingClientRect = () => ({x:0,y:40,width:800,height:40});
  calls.length = 0;
  return {toolbar,window,owner,prefs,calls,listeners,input,root,switcher,elements,element};
}

test("replacement starts only after host and publication acceptance", () => {
  const f=fixture();
  assert.equal(f.toolbar.update(),true);
  assert.equal(f.toolbar.active,undefined);
  assert.equal(f.input.attributes.has("aria-hidden"),false);
  f.toolbar.activate();
  assert.equal(f.input.attributes.get("aria-hidden"),"true");
  assert.equal(f.switcher.inert,true,"the replaced search button must leave the tab order");
  const count=f.calls.length;
  f.toolbar.activate();
  assert.equal(f.calls.length,count,"unchanged activation must not schedule another mutation");
});

test("a cancelled startup frame cannot hide the restored Firefox editor", () => {
  const f=fixture(); let frame, cancelled;
  f.window.requestAnimationFrame = callback => {frame=callback; return 17;};
  f.window.cancelAnimationFrame = id => {cancelled=id;};
  f.toolbar.update(); f.toolbar.activate();
  assert.equal(f.input.attributes.has("aria-hidden"),false);
  f.prefs.set("fenn.winui.navigation.toolbar.enabled",false);
  f.toolbar.restore();
  assert.equal(cancelled,17);
  frame();
  assert.equal(f.toolbar.active,false);
  assert.equal(f.input.attributes.has("aria-hidden"),false);
  assert.equal(f.owner.attached,true);
});

test("host refusal preserves original editable presentation", () => {
  const f=fixture(); f.window.acceptHost=false;
  assert.equal(f.toolbar.update(),false);
  assert.equal(f.toolbar.failed,true);
  assert.equal(f.input.attributes.has("aria-hidden"),false);
  assert.equal(f.toolbar.active,false);
  assert.deepEqual(f.calls.filter(c=>c[0]==="fallback-reason"),[["fallback-reason","toolbar-host-refused"]]);
  f.toolbar.update();
  assert.equal(f.calls.filter(c=>c[0]==="fallback-reason").length,1);
});

test("undersized layout records one handoff until native hosting succeeds again",()=>{
  const f=fixture(),bounds=f.toolbar.bounds.bind(f.toolbar);
  f.toolbar.bounds=()=>({x:0,y:0,width:100,height:32});
  f.toolbar.update();f.toolbar.update();
  assert.deepEqual(f.calls.filter(c=>c[0]==="fallback-reason"),[["fallback-reason","toolbar-insufficient-space"]]);
  f.toolbar.bounds=bounds;assert.equal(f.toolbar.update(),true);
  f.toolbar.bounds=()=>({x:0,y:0,width:100,height:32});f.toolbar.update();
  assert.equal(f.calls.filter(c=>c[0]==="fallback-reason").length,2);
  assert.deepEqual(f.calls.filter(c=>c[0]==="fallback-surface").map(c=>c[1]),["navigation-toolbar","navigation-toolbar"]);
  assert.deepEqual(f.calls.filter(c=>c[0]==="fallback-log"),[["fallback-log","navigation-toolbar","toolbar-insufficient-space","restored"]]);
});

test("layout and preference fallback detach only the address host", () => {
  for (const unsupported of [f=>f.window.fullScreen=true,
    f=>f.root.setAttribute("customizing",""),
    f=>{f.window.PrivateBrowsingUtils.isWindowPrivate=()=>true;f.prefs.set("fenn.winui.address.private",false);},
    f=>f.prefs.set("sidebar.verticalTabs",true),
    f=>f.prefs.set("fenn.winui.navigation.toolbar.enabled",false)]) {
    const f=fixture(); f.toolbar.update(); f.toolbar.activate(); unsupported(f);
    assert.equal(f.toolbar.update(),false);
    assert.equal(f.owner.attached,true);
    assert.equal(f.input.attributes.has("aria-hidden"),false);
    assert.equal(f.switcher.inert,false);
    assert.ok(f.calls.some(c=>c[0]==="host" && c[5]===false));
  }
});

test("a private window is native only when the private preference selects the independent engine", () => {
  const off=fixture(); off.window.PrivateBrowsingUtils.isWindowPrivate=()=>true;
  off.prefs.set("fenn.winui.address.private",false);
  assert.equal(off.toolbar.supported(),false);
  const on=fixture(); on.window.PrivateBrowsingUtils.isWindowPrivate=()=>true;
  on.prefs.set("fenn.winui.address.private",true);
  assert.equal(on.toolbar.supported(),true);
  const normal=fixture(); normal.prefs.set("fenn.winui.address.private",true);
  assert.equal(normal.toolbar.supported(),true);
});

test("failed focus hands the same interaction to Firefox", () => {
  const f=fixture(); f.toolbar.update(); f.toolbar.activate(); f.window.acceptHost=false;
  let prevented=false;
  f.listeners.get("beforeselect")({type:"beforeselect",preventDefault() {prevented=true;}});
  assert.equal(prevented,false);
  assert.equal(f.toolbar.active,false);
  assert.ok(f.calls.some(c=>c[0]==="fallback"));
});

test("an undersized toolbar keeps the original field", () => {
  const f=fixture();
  f.toolbar.row.getBoundingClientRect = () => ({x:0,y:40,width:1000,height:24});
  assert.equal(f.toolbar.update(),false);
  assert.equal(f.input.attributes.has("aria-hidden"),false);
});

test("toolbar geometry does not depend on the retained input slot", () => {
  const f=fixture();
  f.toolbar.slot.getBoundingClientRect = () => { throw new Error("retired input-slot geometry"); };
  assert.equal(f.toolbar.update(),true);
  assert.equal(f.toolbar.bounds().height,40);
  assert.equal(f.toolbar.bounds().width,800);
});

test("focus restoration is independent of suggestion visibility", () => {
  const f=fixture(); f.toolbar.update(); f.toolbar.activate();
  f.toolbar.focusOwned=true;
  f.window.document.activeElement=f.toolbar.proxy;
  f.owner.addressSession.nativeOpen=false;
  f.toolbar.restore();
  assert.ok(f.calls.some(c=>c[0]==="firefox-focus"));
});

test("focus publishes pending new-tab placement before the editor takes focus", () => {
  const f=fixture(); f.toolbar.update(); f.toolbar.activate();
  f.owner.addressDirty=true;
  f.owner.newTabPage={focusEntered() {f.calls.push(["focus-entered"]);}};
  f.owner.publish=() => {f.owner.addressDirty=false; f.calls.push(["publish"]);};
  f.calls.length=0;
  f.toolbar.focus(false);
  const order=f.calls.map(c=>c[0]==="host" && c[6]===true ? "focus" : c[0]).filter(k=>["focus-entered","publish","focus"].includes(k));
  assert.deepEqual(order,["focus-entered","publish","focus"]);
  f.calls.length=0;
  f.toolbar.focus(false);
  assert.ok(!f.calls.some(c=>c[0]==="publish"),"a clean address is not republished");
});

test("restoring Gecko widget focus does not reenter an already owned native field", () => {
  const f=fixture(); f.toolbar.update(); f.toolbar.activate(); f.toolbar.focus(false);
  f.calls.length=0;
  f.listeners.get("focus")();
  assert.equal(f.calls.length,0,"the retained Gecko focus stop must not steal an outside click back into WinUI");
  f.toolbar.focusOwned=false;
  f.listeners.get("focus")();
  assert.ok(f.calls.some(c=>c[0]==="host" && c[6]===true),"keyboard entry after a real blur still enters WinUI");
});

test("native mouse focus establishes the Gecko proxy without selecting text or looping", () => {
  const f=fixture(); f.toolbar.update(); f.toolbar.activate();
  assert.equal(f.toolbar.proxy.attributes.get('aria-hidden'),'true');
  assert.equal(f.toolbar.proxy.tabIndex,0,'the service proxy still participates in Gecko keyboard routing');
  f.window.document.activeElement={id:'browser'};
  f.toolbar.proxy.focus=()=>{f.calls.push(['proxy-focus']); f.window.document.activeElement=f.toolbar.proxy;};
  f.calls.length=0;
  assert.equal(f.toolbar.adoptNativeFocus(),true);
  assert.equal(f.window.document.activeElement,f.toolbar.proxy);
  assert.equal(f.toolbar.focusOwned,true);
  assert.equal(f.calls.filter(c=>c[0]==='host').length,0,'adoption must not refocus the native editor during a control gesture');
  f.calls.length=0;
  assert.equal(f.toolbar.adoptNativeFocus(),true);
  assert.equal(f.calls.length,0,'repeated native focus observations do not refocus the island');
  f.toolbar.active=false;
  assert.equal(f.toolbar.adoptNativeFocus(),false);
});


test("Firefox's Customize Toolbar command requests the native editor only while the native toolbar is active", () => {
  const f = fixture();
  const event = () => {
    const e = {target: {id: "cmd_CustomizeToolbars"}, stopped: false, prevented: false,
      stopImmediatePropagation() { this.stopped = true; }, preventDefault() { this.prevented = true; }};
    return e;
  };
  const listener = f.window.commandListeners.find(entry => entry.type === "command").listener;
  const before = event();
  listener(before);
  assert.equal(f.toolbar.editorRequests, 0, "inactive toolbar leaves Firefox's own mode alone");
  assert.equal(before.stopped, false);
  assert.equal(f.toolbar.update(), true);
  f.toolbar.navigation = true;
  f.toolbar.active = true;
  const active = event();
  listener(active);
  assert.equal(f.toolbar.editorRequests, 1);
  assert.equal(active.stopped && active.prevented, true);
  const other = {target: {id: "cmd_other"}, stopImmediatePropagation() { assert.fail(); }, preventDefault() { assert.fail(); }};
  listener(other);
  assert.equal(f.toolbar.editorRequests, 1);
});

function navigationFixture() {
  const f = fixture();
  f.prefs.set("fenn.winui.navigation.toolbar.enabled", true);
  f.toolbar.row.getBoundingClientRect = () => ({x:0,y:40,width:1000,height:40});
  return f;
}

test("navigation toolbar reserves a full row independently of the original input slot", () => {
  const f = navigationFixture();
  assert.equal(f.toolbar.update(), true);
  assert.equal(f.toolbar.row.hidden, false);
  assert.equal(f.toolbar.bounds().width, 1000);
  assert.equal(f.toolbar.bounds().height, 40);
  assert.equal(f.input.attributes.has("aria-hidden"), false);
  f.toolbar.activate();
  assert.equal(f.input.attributes.has("aria-hidden"), true);
  f.toolbar.close();
  assert.equal(f.toolbar.row.hidden, true);
  assert.equal(f.toolbar.row.removed, true);
  assert.equal(f.input.attributes.has("aria-hidden"), false);
});

test("navigation refusal and unsupported contexts release reserved space", () => {
  for (const reject of [f=>f.window.acceptHost=false, f=>f.window.fullScreen=true,
    f=>f.root.setAttribute("customizing", ""),
    f=>{f.window.PrivateBrowsingUtils.isWindowPrivate=()=>true;f.prefs.set("fenn.winui.address.private",false);},
    f=>f.toolbar.row.getBoundingClientRect=()=>({x:0,y:40,width:240,height:40})]) {
    const f = navigationFixture();
    reject(f);
    assert.equal(f.toolbar.update(), false);
    assert.equal(f.toolbar.row.hidden, true);
    assert.equal(f.input.attributes.has("aria-hidden"), false);
  }
});

test("disabling navigation restores Firefox even with a stale address-only preference", () => {
  const f = navigationFixture();
  f.toolbar.update(); f.toolbar.activate();
  f.prefs.set("fenn.winui.navigation.toolbar.enabled", false);
  f.prefs.set("fenn.winui.address.toolbar.enabled", true);
  assert.equal(f.toolbar.update(), false);
  assert.equal(f.toolbar.row.hidden, true);
  assert.equal(f.toolbar.active, false);
  assert.equal(f.input.attributes.has("aria-hidden"), false);
  assert.equal(f.owner.attached, true);
  f.prefs.set("fenn.winui.navigation.toolbar.enabled", true);
  assert.equal(f.toolbar.update(), true);
  f.toolbar.activate();
  assert.equal(f.toolbar.active, true);
  assert.equal(f.toolbar.bounds().width, 1000);
});

function navigationCommandsFixture() {
  const f = navigationFixture();
  f.toolbar.update(); f.toolbar.activate();
  f.owner.addressSession.sessionId = "current";
  f.owner.addressTab = f.window.gBrowser.selectedTab = {};
  f.owner.addressDocument = 42;
  f.window.gBrowser.selectedBrowser = {browsingContext:{currentWindowGlobal:{innerWindowId:42}}};
  f.window.BrowserCommands = {};
  for (const item of f.toolbar.navigationCommands) {
    f.elements.set(item.command, f.element());
    const button = f.element(); button.setAttribute("label", `Localized ${item.id}`);
    f.elements.set(item.element, button);
    f.window.BrowserCommands[item.method] = event => f.calls.push(["command",item.method,event]);
  }
  f.action = {version:1,kind:"navigation",session:"current",command:"back",modifiers:0};
  f.elements.get("Browser:Stop").setAttribute("disabled", "true");
  return f;
}

test("navigation uses Firefox labels, live command eligibility and original modifier handlers", () => {
  const f = navigationCommandsFixture();
  assert.equal(f.toolbar.navigationState().back.label, "Localized back");
  f.elements.get("Browser:Back").setAttribute("disabled", "true");
  assert.equal(f.toolbar.navigationState().back.enabled, false);
  assert.equal(f.toolbar.executeNavigation(f.action), 2);
  f.elements.get("Browser:Back").removeAttribute("disabled");
  assert.equal(f.toolbar.executeNavigation(f.action), 1);
  assert.equal(f.toolbar.executeNavigation({...f.action,command:"forward",modifiers:1}), 1);
  assert.equal(f.toolbar.executeNavigation({...f.action,command:"reload",modifiers:4}), 1);
  const commands=f.calls.filter(c=>c[0]==="command");
  assert.deepEqual(commands.map(c=>c[1]),["back","forward","reloadOrDuplicate"]);
  assert.equal(commands[1][2].ctrlKey,true);
  assert.equal(commands[2][2].shiftKey,true);
});

test("navigation rejects stale tabs/documents/sessions, unavailable surfaces and malformed commands", () => {
  for (const alter of [
    f=>f.owner.addressSession.sessionId="new", f=>f.window.gBrowser.selectedTab={},
    f=>f.window.gBrowser.selectedBrowser.browsingContext.currentWindowGlobal.innerWindowId=43,
    f=>f.toolbar.active=false, f=>f.toolbar.navigation=false, f=>f.window.fullScreen=true,
    f=>f.action.command="stop", f=>f.action.modifiers=16, f=>f.action.version=2,
  ]) {
    const f=navigationCommandsFixture(); alter(f);
    assert.equal(f.toolbar.executeNavigation(f.action),2);
    assert.equal(f.calls.filter(c=>c[0]==="command").length,0);
  }
});

test("reload becomes localized Stop while Firefox allows stopping, and stale intents cannot reload", () => {
  const f = navigationCommandsFixture();
  assert.equal(f.toolbar.navigationState().reload.stopping, false);
  f.elements.get("Browser:Stop").removeAttribute("disabled");
  const state = f.toolbar.navigationState().reload;
  assert.equal(state.stopping, true);
  assert.equal(state.label, "Localized stop");
  assert.equal(state.enabled, true);
  assert.equal(f.toolbar.executeNavigation({...f.action,command:"reload"}), 2);
  assert.equal(f.toolbar.executeNavigation({...f.action,command:"stop"}), 1);
  assert.equal(f.calls.filter(c=>c[0]==="command").at(-1)[1], "stop");
  f.elements.get("Browser:Stop").setAttribute("disabled", "true");
  assert.equal(f.toolbar.navigationState().reload.stopping, false);
  assert.equal(f.toolbar.executeNavigation({...f.action,command:"stop"}), 2);
  assert.equal(f.toolbar.executeNavigation({...f.action,command:"reload"}), 1);
});

test("native trailing buttons open Firefox controllers at validated screen anchors", () => {
  const f = navigationCommandsFixture();
  f.window.devicePixelRatio=2;
  f.window.mozInnerScreenX=100; f.window.mozInnerScreenY=50;
  const opened=[];
  f.window.gSync={toggleAccountPanel:(anchor,event)=>{opened.push(["profile",anchor,event]);return Promise.resolve();}};
  f.window.gUnifiedExtensions={panel:{state:"closed"},togglePanel:(event,reason,anchor)=>{opened.push(["extensions",anchor,event]);return Promise.resolve();}};
  f.window.PanelUI={panel:{state:"closed"},show:(event,anchor)=>opened.push(["appmenu",anchor,event])};
  for (const command of ["profile","extensions","appmenu"]) {
    const action={...f.action,command,x:800,y:200,width:64,height:64};
    assert.equal(f.toolbar.executeNavigation({...action,width:-1}),2);
    assert.equal(f.toolbar.executeNavigation({...action,x:Infinity}),2);
    assert.equal(f.toolbar.executeNavigation(action),1);
    assert.equal(opened.at(-1)[0],command);
    assert.equal(opened.at(-1)[1].style.left,"300px");
    assert.equal(opened.at(-1)[1].style.top,"50px");
    assert.equal(opened.at(-1)[1].style.width,"32px");
  }
  f.window.gDialogBox={isOpen:true};
  assert.equal(f.toolbar.executeNavigation({...f.action,command:"appmenu",x:1,y:1,width:32,height:32}),2);
  assert.equal(opened.length,3);
});

test("Back/Forward history routes to the native adapter within the address-session boundary", () => {
  const f=navigationCommandsFixture(), opened=[],actions=[];
  f.elements.set("backForwardMenu",{openPopup(...args){opened.push(args);}});
  f.toolbar.backForwardMenu.execute=action=>{actions.push(action);return 1;};
  const action={...f.action,command:"back-forward-menu:open:1:back",x:20,y:40,width:32,height:32};
  assert.equal(f.toolbar.executeNavigation({...action,session:"stale"}),2);
  assert.equal(actions.length,0);
  assert.equal(f.toolbar.executeNavigation(action),1);
  assert.equal(actions.length,1);
  for(const command of ["back-history","forward-history"])assert.equal(f.toolbar.executeNavigation({...action,command}),2);
  assert.equal(opened.length,0,"native history never opens the retained presenter");
  assert.equal(f.calls.filter(c=>c[0]==="command").length,0,"opening history never navigates");
});

// A queued frame without address dirtiness cannot restore a widened toolbar.
test("address geometry changes invalidate publication", () => {
  const f=fixture(); let invalidated=0;
  f.owner.invalidateAddress=()=>invalidated++;
  f.toolbar.resize.callback();
  assert.equal(invalidated,1);
});


test("overflow requires live contents and uses a validated per-call native anchor",()=>{
 const f=navigationCommandsFixture(),opened=[];
 f.window.devicePixelRatio=1;f.window.mozInnerScreenX=0;f.window.mozInnerScreenY=0;
 f.elements.set('widget-overflow-fixed-list',{children:[{hidden:false}]});
 const panel={state:'closed'};f.elements.set('widget-overflow',panel);
 f.elements.set('nav-bar',{overflowable:{show:(event,anchor)=>{opened.push(anchor);return Promise.resolve();}}});
 f.window.PanelMultiView={hidePopup:p=>{assert.equal(p,panel);panel.state='closed';}};
 const action={...f.action,command:'overflow',x:20,y:40,width:32,height:32};
 assert.equal(f.toolbar.executeNavigation({...action,session:'old'}),2);
 assert.equal(f.toolbar.executeNavigation({...action,width:0}),2);
 assert.equal(f.toolbar.executeNavigation(action),1);assert.equal(opened[0].style.left,'20px');
 panel.state='open';assert.equal(f.toolbar.executeNavigation(action),1);assert.equal(panel.state,'closed');assert.equal(opened.length,1);
 f.elements.get('widget-overflow-fixed-list').children=[];
 assert.equal(f.toolbar.executeNavigation(action),2);
});


test("Home preserves Firefox modifier and middle-button semantics",()=>{
 const f=navigationCommandsFixture();
 for(const [command,modifiers] of [["home",0],["home",4],["home-middle",1]]) assert.equal(f.toolbar.executeNavigation({...f.action,command,modifiers}),1);
 const events=f.calls.filter(c=>c[0]==="command").map(c=>c[2]);
 assert.equal(events[1].shiftKey,true);assert.equal(events[2].button,1);assert.equal(events[2].ctrlKey,true);
});
test("Downloads mirrors Firefox hidden/progress/attention state and rejects hidden activation",()=>{
 const f=navigationCommandsFixture(),button=f.elements.get("downloads-button");
 button.hidden=true;assert.equal(f.toolbar.navigationState().downloads.shown,false);
 assert.equal(f.toolbar.executeNavigation({...f.action,command:"downloads"}),2);
 button.hidden=false;button.setAttribute("progress","true");button.setAttribute("attention","warning");
 f.window.DownloadsIndicatorView={_percentComplete:37};
 const state=f.toolbar.navigationState().downloads;
 assert.equal(state.shown,true);assert.equal(state.progress,37);assert.equal(state.attention,"warning");
 button.removeAttribute("progress");assert.equal(f.toolbar.navigationState().downloads.progress,-1);
});

test("deferred Downloads anchors reject changed documents, sessions and hidden buttons",()=>{
 for(const change of [f=>f.window.gBrowser.selectedBrowser.browsingContext.currentWindowGlobal.innerWindowId++,f=>f.owner.addressSession={},f=>f.elements.get("downloads-button").hidden=true,f=>f.toolbar.active=false]) {
  const f=navigationCommandsFixture();let resolve;
  f.window.devicePixelRatio=1;f.window.mozInnerScreenX=0;f.window.mozInnerScreenY=0;
  f.window.DownloadsPanel={showPanel(manual,keyboard,callback){assert.equal(manual,true);assert.equal(keyboard,true);resolve=callback;}};
  assert.equal(f.toolbar.executeNavigation({...f.action,command:"downloads",keyboard:true,x:20,y:40,width:32,height:32}),1);
  assert.ok(resolve());change(f);assert.equal(resolve(),null);
 }
});

for (const command of ["history","bookmarks"]) test(`${command} uses Firefox's original menu with an activation-scoped anchor`, () => {
 const f=navigationCommandsFixture();let opened;
 f.window.devicePixelRatio=1;f.window.mozInnerScreenX=0;f.window.mozInnerScreenY=0;
 f.window.KeyboardEvent=f.window.MouseEvent;
 f.window.PanelUI={showSubView:(...args)=>opened=args};
 const popup={state:"closed",getAttribute:()=>"bottomright topright",openPopup:(...args)=>opened=args};f.elements.set("BMB_bookmarksPopup",popup);
 const action={...f.action,command,keyboard:true,x:20,y:40,width:32,height:32};
 assert.equal(f.toolbar.executeNavigation(action),1);
 const anchor=f.toolbar.menuAnchors.get(command);
 assert.equal(opened[command==="history"?1:0],anchor);
 assert.equal(anchor.getAttribute("aria-label"),`Localized ${command}`);
 if(command==="history")assert.equal(opened[0],"PanelUI-history");
 if(command==="bookmarks")assert.equal(opened[1],"bottomright topright");
 assert.equal(opened.at(-1).type,"keypress");assert.equal(opened.at(-1).key,"Enter");
 let closed=false;
 if(command==="history") {anchor.open=true;f.elements.set("customizationui-widget-panel",{hidePopup:()=>closed=true});}
 else {popup.state="open";popup.hidePopup=()=>closed=true;}
 assert.equal(f.toolbar.executeNavigation(action),1);assert.equal(closed,true);
 opened=null;f.owner.addressDocument++;
 assert.equal(f.toolbar.executeNavigation(action),2);assert.equal(opened,null);
});


test("window indicators mirror Firefox state and live localized labels", () => {
  const f=navigationCommandsFixture(), label=f.element(), button=f.element(), analysis=f.element();
  label.textContent="Localized private browsing";
  button.setAttribute("tooltiptext","Localized private info");
  analysis.setAttribute("tooltiptext","Company DLP agent");
  f.window.document.querySelector=selector=>selector.includes("content-analysis")?analysis:
    selector.includes("indicator-button")?button:label;
  let state=f.toolbar.indicatorState();
  assert.equal(state.private.shown,false);assert.equal(state.analysis.shown,false);
  f.root.setAttribute("privatebrowsingmode","temporary");f.root.setAttribute("contentanalysisactive","true");
  state=f.toolbar.navigationState().indicators;
  assert.equal(state.private.shown,true);assert.equal(state.private.enabled,false);
  assert.equal(state.private.label,"Localized private browsing");
  assert.equal(state.analysis.label,"Company DLP agent");
  f.prefs.set("browser.nova.enabled",true);
  assert.equal(f.toolbar.indicatorState().private.enabled,true);
  assert.equal(f.toolbar.indicatorState().private.label,"Localized private info");
  analysis.setAttribute("tooltiptext","New agent");
  assert.equal(f.toolbar.indicatorState().analysis.label,"New agent");
  f.root.removeAttribute("contentanalysisactive");
  assert.equal(f.toolbar.indicatorState().analysis.shown,false);
});

test("indicator panels require current window state, session and valid native bounds", () => {
  const f=navigationCommandsFixture(), opened=[];
  f.window.ContentAnalysis={showPanel:anchor=>opened.push(anchor)};
  const panel={state:"closed",openPopup:anchor=>{opened.push(anchor);panel.state="open";},hidePopup:()=>{panel.state="closed";}};
  f.elements.set("private-browsing-info-panel",panel);
  f.window.document.querySelector=()=>null;
  const action={...f.action,command:"indicator:analysis",x:20,y:40,width:32,height:32};
  assert.equal(f.toolbar.executeNavigation(action),2);
  f.root.setAttribute("contentanalysisactive","true");
  assert.equal(f.toolbar.executeNavigation({...action,session:"stale"}),2);
  assert.equal(f.toolbar.executeNavigation({...action,width:0}),2);
  assert.equal(f.toolbar.executeNavigation(action),1);
  assert.equal(opened[0],f.toolbar.menuAnchors.get("indicator:analysis"));
  f.root.removeAttribute("contentanalysisactive");
  assert.equal(f.toolbar.executeNavigation(action),2);
  const privateAction={...action,command:"indicator:private"};
  f.root.setAttribute("privatebrowsingmode","temporary");
  assert.equal(f.toolbar.executeNavigation(privateAction),2,"the legacy label has no action");
  f.prefs.set("browser.nova.enabled",true);
  assert.equal(f.toolbar.executeNavigation(privateAction),1);
  assert.equal(opened.at(-1),f.toolbar.menuAnchors.get("indicator:private"));
  assert.equal(f.toolbar.executeNavigation(privateAction),1);assert.equal(panel.state,"closed");
  f.window.gDialogBox={isOpen:true};
  assert.equal(f.toolbar.executeNavigation(privateAction),2);
});


test("unhosted widget fallback follows actual native coverage and rendered visibility", () => {
  const f=fixture();
  assert.equal(f.toolbar.hasVisibleUnhostedWidgets(),true,"unknown toolbar stays reachable");
  const node=(id,localName="toolbarbutton",visible=true)=>({id,localName,
    getBoundingClientRect:()=>({x:-2000,y:0,width:32,height:32}),querySelectorAll:()=>[],
    checkVisibility(options) {assert.equal(options.visibilityProperty,true);assert.equal(options.opacityProperty,true);return visible;}});
  const target={children:[]};f.elements.set("nav-bar-customization-target",target);
  const navbar={children:[target]};f.elements.set("nav-bar",navbar);
  f.toolbar.customization={hostedWidgets:new Set(["back-button","urlbar-container","native-extension"])};
  target.children=[node("back-button"),node("urlbar-container"),node("native-extension"),node("spring","toolbarspring")];
  assert.equal(f.toolbar.hasVisibleUnhostedWidgets(),false);
  target.children.push(node("find-button"));
  assert.equal(f.toolbar.hasVisibleUnhostedWidgets(),true,"unsupported built-in remains reachable");
  target.children.pop();target.children.push(node("custom-widget","toolbaritem",false));
  assert.equal(f.toolbar.hasVisibleUnhostedWidgets(),false,"hidden, collapsed and transparent widgets do not force fallback");
  target.children.pop();target.children.push(node("unpublished-extension"));
  assert.equal(f.toolbar.hasVisibleUnhostedWidgets(),true,"an extension omitted from the native publication stays reachable");
  target.children=[{...node("zero-sized"),getBoundingClientRect:()=>({width:0,height:32})}];
  assert.equal(f.toolbar.hasVisibleUnhostedWidgets(),false,"zero-sized widget wrappers do not force fallback");
  target.children=[{...node("display-contents","toolbaritem",false),querySelectorAll:()=>[node("visible-child")]}];
  assert.equal(f.toolbar.hasVisibleUnhostedWidgets(),true,"display:contents widgets still need a home for visible descendants");
  target.children=[];
  assert.equal(f.toolbar.hasVisibleUnhostedWidgets(),false);
  assert.equal(f.toolbar.unhostedNodes.size,0,"removed nodes leave observation");
  navbar.children.push({...node("direct-special-control"),matches:()=>false});
  assert.equal(f.toolbar.hasVisibleUnhostedWidgets(),true,"direct toolbar children also need a native home");
  navbar.children.pop();navbar.children.push({...node("native-caption"),matches:()=>true});
  assert.equal(f.toolbar.hasVisibleUnhostedWidgets(),false,"native menu/status/caption infrastructure is already hosted");
});


test("automatic notification anchors use the live owning row while the retained toolbar is offscreen",()=>{
  const f=fixture();f.toolbar.active=f.toolbar.navigation=true;
  f.root.setAttribute("winui-hides-nav-bar", "true");
  f.window.innerWidth=900;f.window.innerHeight=700;
  f.toolbar.row.hidden=false;f.toolbar.row.checkVisibility=()=>true;
  const node={ownerDocument:f.window.document,closest:()=>({})};
  const anchor=f.toolbar.notificationAnchorFor(node);
  assert.ok(anchor.className.includes("winui-toolbar-notification-anchor"));
  assert.equal(f.toolbar.notificationAnchorFor(node),anchor,"one retained anchor follows row layout");
  f.toolbar.row.getBoundingClientRect=()=>({x:4,y:40,width:700,height:40});
  assert.equal(f.toolbar.notificationAnchorFor(node),anchor,"resizing uses the same row-relative anchor");
  f.toolbar.omnibar={anchorFor:()=>f.input};
  assert.equal(f.toolbar.notificationAnchorFor(node),f.input,"native icon activations keep their exact scoped anchor");
});

test("notification anchoring preserves Firefox fallback, unrelated/foreign anchors and hidden native modes",()=>{
  const f=fixture();f.toolbar.active=f.toolbar.navigation=true;
  f.root.setAttribute("winui-hides-nav-bar","true");
  f.window.innerWidth=900;f.window.innerHeight=700;
  f.toolbar.row.hidden=false;f.toolbar.row.checkVisibility=()=>true;
  const node={ownerDocument:f.window.document,closest:()=>({})};
  assert.equal(f.toolbar.notificationAnchorFor({ownerDocument:{},closest:()=>({})}),null);
  assert.equal(f.toolbar.notificationAnchorFor({ownerDocument:f.window.document,closest:()=>null}),null);
  f.root.removeAttribute("winui-hides-nav-bar");assert.equal(f.toolbar.notificationAnchorFor(node),null);
  f.root.setAttribute("winui-hides-nav-bar","true");
  f.toolbar.active=false;assert.equal(f.toolbar.notificationAnchorFor(node),null);
  f.toolbar.active=true;f.toolbar.row.hidden=true;assert.equal(f.toolbar.notificationAnchorFor(node),null);
  f.toolbar.row.hidden=false;f.toolbar.row.checkVisibility=()=>false;assert.equal(f.toolbar.notificationAnchorFor(node),null);
  f.toolbar.row.checkVisibility=()=>true;
  f.toolbar.row.getBoundingClientRect=()=>({x:-1800,y:40,width:700,height:40});
  assert.equal(f.toolbar.notificationAnchorFor(node),null,"never substitute another offscreen anchor");
});

test("automatic notification anchors are revoked with native presentation",()=>{
  const f=fixture();f.toolbar.active=f.toolbar.navigation=true;
  f.root.setAttribute("winui-hides-nav-bar","true");
  f.window.innerWidth=900;f.window.innerHeight=700;
  f.toolbar.row.hidden=false;f.toolbar.row.checkVisibility=()=>true;
  const anchor=f.toolbar.notificationAnchorFor(null);
  assert.ok(anchor,"a missing Firefox anchor can use the active native surface");
  let closed=false;
  f.elements.set("notification-popup",{anchorNode:anchor,hidePopup:()=>closed=true});
  f.toolbar.restore();
  assert.ok(closed,"native teardown dismisses its anchored Firefox popup");
  assert.equal(f.toolbar.notificationAnchorFor(null),null);
});

test("toolbar fallback revokes an open Downloads subscription before native detachment",()=>{
  const f=fixture();let dismissed=false;
  f.toolbar.downloadsPanel={session:1,dismiss(){dismissed=true;this.session=0;}};
  f.toolbar.restore();assert.equal(dismissed,true);assert.equal(f.toolbar.downloadsPanel.session,0);
});


test("late toolbar stylesheet wakes publication and detaches on close", () => {
  const f = fixture();
  let invalidations = 0;
  f.owner.invalidateAddress = () => invalidations++;
  f.toolbar.link.onload();
  assert.equal(invalidations, 1);
  f.toolbar.close();
  assert.equal(f.toolbar.link.onload, null);
});

test("a new window's unlaid-out row waits for layout instead of handing the address to Firefox", () => {
  const f = fixture();
  let now = 1000;
  const realPerformance = f.window.performance;
  f.window.performance = {now: () => now};
  try {
    const bounds = f.toolbar.bounds.bind(f.toolbar);
    f.toolbar.bounds = () => ({x: 0, y: 0, width: 1087, height: 0});
    assert.equal(f.toolbar.update(), null, "not laid out yet");
    now += 500;
    assert.equal(f.toolbar.update(), null);
    assert.equal(f.calls.filter(c => c[0] === "fallback-reason").length, 0, "no fallback while waiting");
    f.toolbar.bounds = bounds;
    assert.equal(f.toolbar.update(), true, "the laid-out row is hosted");
    f.toolbar.bounds = () => ({x: 0, y: 0, width: 1087, height: 0});
    f.toolbar.active = true;
    assert.equal(f.toolbar.update(), false, "an active row that loses its size still falls back");
    assert.deepEqual(f.calls.filter(c => c[0] === "fallback-reason").map(c => c[1]), ["toolbar-insufficient-space"]);
    f.toolbar.active = false;
    f.toolbar.fallbackReason = null;
    f.toolbar.layoutPendingSince = null;
    assert.equal(f.toolbar.update(), null);
    now += 1000;
    assert.equal(f.toolbar.update(), false, "a row that never lays out falls back after the wait");
    assert.equal(f.calls.filter(c => c[0] === "fallback-reason").length, 2);
  } finally {
    f.window.performance = realPerformance;
  }
});
