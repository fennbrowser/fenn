import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import test from "node:test";
import vm from "node:vm";

function fixture(options={}) {
  // The real Home lists module, in the same script, over a stubbed Places.
  const lists=readFileSync(new URL("../upstream/firefox/browser/base/content/WinUIHomeLists.sys.mjs",import.meta.url),"utf8")
    .replace(/^export (const|function|class) /gm,"$1 ");
  const source=lists+"\n"+readFileSync(new URL("../upstream/firefox/browser/base/content/WinUINewTabPage.sys.mjs",import.meta.url),"utf8")
    .replace(/^import\b[^;]*;$/gm,"")
    .replace("export class WinUINewTabPage","this.WinUINewTabPage = class WinUINewTabPage")
    .replace(/^export (async function|function) /gm,"$1 ");
  const attributes=new Set(),prefs=new Map([["fenn.winui.newtab.enabled",true]]),opened=[],windowTimers=[],organizer=[];
  const loadFlags={STATE_START:1,STATE_IS_NETWORK:2,STATE_STOP:4};
  const element={setAttribute:k=>attributes.add(k),removeAttribute:k=>attributes.delete(k)};
  const browser={currentURI:{spec:"about:newtab"},webProgress:{isLoadingDocument:false},
    browsingContext:{currentWindowGlobal:{innerWindowId:1}},closest:()=>element,getAttribute:()=>"2"};
  const sites=options.sites||[
    {url:"https://example.com/",title:"Example"},{url:"https://ad.example/",sponsored_position:1},
    {url:"javascript:alert(1)",title:"Bad"}];
  const dispatched=[];
  const about={newTabURL:"about:newtab",newTabURLOverridden:false,getTopSites:()=>sites,
    ...(options.store?{activityStream:{store:{getState:()=>({TopSites:{initialized:true}}),dispatch:a=>dispatched.push(a)}}}:{})};
  // Firefox's New Tab strings: the ID, or `ID.attribute`, as the text.
  const missing=new Set(options.missingStrings||[]);
  class Localization {
    formatMessagesSync(keys){return keys.map(({id})=>missing.has(id)?null:{value:id,
      attributes:[{name:"aria-label",value:id+".aria-label"},{name:"placeholder",value:id+".placeholder"}]});}
  }
  const window={document:{documentElement:element},PrivateBrowsingUtils:{isWindowPrivate:()=>false},
    addEventListener(){},removeEventListener(){},MutationObserver:class {observe(){}disconnect(){}},
    gDialogBox:{isOpen:false},gBrowser:{selectedBrowser:browser,browsers:[browser],selectedTab:{label:"New Tab"},getIcon:()=>options.icon||"",
      tabContainer:{addEventListener(){},removeEventListener(){}},addTabsProgressListener(){},removeTabsProgressListener(){}},
    openTrustedLinkIn:(...args)=>opened.push(args),
    setTimeout:callback=>{windowTimers.push(callback);return windowTimers.length;},clearTimeout(){},
    PlacesCommandHook:{showPlacesOrganizer:view=>organizer.push(view)}};
  const published=[];
  const owner={addressToolbar:{active:true},publishMenu:payload=>published.push(JSON.parse(JSON.stringify(payload))),addressSession:{sessionId:"session-1"},invalidateAddress(){},
    faviconCache:new Map(options.favicons||[]),
    localization:()=>({formatValueSync:(id,args)=>args?`${id}:${JSON.stringify(args)}`:id})};
  const files=new Map(Object.entries(options.files||{})),timers=[];let uuid=0;
  const history=options.history||[],bookmarks=options.bookmarks||[],placesListeners=[];
  const places={observers:{addListener:(types,listener)=>placesListeners.push(listener),removeListener(){}},
    history:{getNewQuery:()=>({}),getNewQueryOptions:()=>({}),executeQuery:()=>({root:{containerOpen:false,
      get childCount(){return history.length;},getChild:i=>history[i]}})},
    bookmarks:{getRecent:async count=>bookmarks.slice(0,count),fetch:async guid=>bookmarks.find(b=>b.guid===guid)||null},
    // moz_places.preview_image_url by page URL.
    promiseDBConnection:async()=>({executeCached:async(sql,{url})=>
      options.previews?.[url]?[{getResultByName:()=>options.previews[url]}]:[]})};
  const context=vm.createContext({URL,Localization,authorizeNewTabWindow(){},ChromeUtils:{registerWindowActor(){},importESModule:()=>({PlacesUtils:places,AboutNewTab:about,
      actionTypes:{TOP_SITES_PIN:"TOP_SITES_PIN",TOP_SITES_UNPIN:"TOP_SITES_UNPIN",BLOCK_URL:"BLOCK_URL"},BrowserUtils:{whereToOpenLink:e=>e.ctrlKey?"tab":"current"},NewTabPagePreloading:{removePreloadedBrowser(){}},
      PrivateBrowsingUtils:{permanentPrivateBrowsing:false},setTimeout:callback=>timers.push(callback)})},
    Services:{prefs:{getBoolPref:(key,fallback)=>prefs.get(key)??fallback,setBoolPref:(key,value)=>prefs.set(key,value),getIntPref:(key,fallback)=>prefs.get(key)??fallback,addObserver(){},removeObserver(){}},
      obs:{addObserver(){},removeObserver(){}},env:{get:()=>""},locale:{appLocaleAsBCP47:"en-US",appLocalesAsBCP47:["en-US"]},uuid:{generateUUID:()=>`{0000000${++uuid}-0000-4000-8000-000000000000}`}},
    Ci:{nsIWebProgressListener:loadFlags,nsINavHistoryQueryOptions:{QUERY_TYPE_HISTORY:0,SORT_BY_DATE_DESCENDING:4,RESULTS_AS_URI:0}},console,
    ...(options.io?{IOUtils:{
      readJSON:async path=>{if(!files.has(path))throw new Error("missing");return JSON.parse(files.get(path));},
      writeJSON:async(path,data)=>{files.set(path,JSON.stringify(data));}},
      PathUtils:{profileDir:"P",join:(...parts)=>parts.join("/")}}:{})});
  vm.runInContext(source,context);
  const model=new context.WinUINewTabPage(window,owner);model.loadImage=()=>{};
  const action=id=>({version:1,command:"newtab-shortcut",id,session:"session-1",modifiers:0});
  return {model,window,browser,about,owner,prefs,attributes,opened,action,loadFlags,context,files,timers,dispatched,sites,
    history,bookmarks,placesListeners,windowTimers,organizer,published};
}

function openPending(f) {
  f.browser.currentURI.spec="about:blank";
  f.browser.browsingContext.currentWindowGlobal=null;
  f.window.gBrowser.selectedTab.linkedBrowser=f.browser;
  f.model.tabsChanged({type:"TabOpen",target:f.window.gBrowser.selectedTab,detail:{nativeNewTab:true}});
  f.model.changed({type:"TabSelect",target:f.window.gBrowser.selectedTab});
}

test("new-tab intent presents before any document exists and throughout backing-document loading",()=>{
  const f=fixture();openPending(f);
  const first=f.model.snapshot();
  assert.equal(first.enabled,true);assert.equal(first.animate,true);
  assert.equal(first.shortcuts.length,1);
  assert.equal(f.model.execute(f.action(first.shortcuts[0].id)),2);
  f.browser.webProgress.isLoadingDocument=true;
  const request={QueryInterface:()=>({originalURI:{spec:"about:newtab"}})};
  f.model.progress.onStateChange(f.browser,{isTopLevel:true},request,3);
  assert.equal(f.model.snapshot().enabled,true);
  f.browser.currentURI.spec="about:newtab";
  f.browser.browsingContext.currentWindowGlobal={innerWindowId:2};
  f.model.progress.onLocationChange(f.browser);
  const loading=f.model.snapshot();
  assert.equal(loading.enabled,true);
  assert.equal(f.model.execute(f.action(loading.shortcuts[0].id)),2);
  f.browser.webProgress.isLoadingDocument=false;
  f.model.progress.onStateChange(f.browser,{isTopLevel:true},request,6);
  const ready=f.model.snapshot();
  assert.equal(ready.enabled,true);
  // One ID per destination: the loading row keeps its button, but only the
  // document-bound row is actionable.
  assert.equal(ready.shortcuts[0].id,loading.shortcuts[0].id);
  assert.equal(f.model.execute(f.action(ready.shortcuts[0].id)),1);
});

test("focus entering a new tab places the editor without entry motion",()=>{
  const f=fixture();openPending(f);
  f.model.focusEntered();
  assert.equal(f.model.snapshot().animate,false);
});

test("content focus refused by the hidden page is given once the page withdraws",()=>{
  const f=fixture();
  const proxy={},focused=[];
  // Gecko refuses focus inside the hidden stack.
  Object.setPrototypeOf(f.browser,{focus(){focused.push(f.attributes.has("winui-native-newtab")?"refused":"page");
    if(!f.attributes.has("winui-native-newtab"))f.window.document.activeElement=f.browser;}});
  f.browser.isConnected=true;
  f.owner.addressToolbar.proxy=proxy;f.window.document.activeElement=proxy;
  assert.equal(f.model.snapshot().enabled,true);
  f.browser.focus();
  assert.deepEqual(focused,["refused"]);
  assert.equal(f.model.snapshot().enabled,true,"focus waits while the page is shown");
  assert.deepEqual(focused,["refused"]);
  f.browser.currentURI.spec="https://example.com/";
  assert.equal(f.model.snapshot().enabled,false);
  assert.deepEqual(focused,["refused","page"]);
  assert.equal(f.window.document.activeElement,f.browser);
  assert.ok(!Object.hasOwn(f.browser,"focus"));
});

test("the load's session replacement does not cancel the deferred page focus",()=>{
  const f=fixture();const proxy={},focused=[];
  Object.setPrototypeOf(f.browser,{focus(){focused.push("focus");}});
  f.browser.isConnected=true;f.owner.addressSession.editId=7;
  f.owner.addressToolbar.proxy=proxy;f.window.document.activeElement=proxy;
  f.model.snapshot();
  f.browser.focus();
  f.owner.addressSession={sessionId:"session-2",editId:0};
  focused.length=0;
  f.browser.currentURI.spec="https://example.com/";
  f.model.snapshot();
  assert.deepEqual(focused,["focus"]);
  assert.ok(!Object.hasOwn(f.browser,"focus"),"the focus hook is removed with the page");
});

test("a newer edit or address entry supersedes the hidden page's focus request",()=>{
  for(const supersede of [f=>{f.owner.addressSession.editId=8;},f=>f.model.focusEntered()]){
    const f=fixture();const proxy={},focused=[];
    Object.setPrototypeOf(f.browser,{focus(){focused.push("focus");}});
    f.browser.isConnected=true;f.owner.addressSession.editId=7;
    f.owner.addressToolbar.proxy=proxy;f.window.document.activeElement=proxy;
    f.model.snapshot();
    f.browser.focus();
    supersede(f);
    focused.length=0;
    f.browser.currentURI.spec="https://example.com/";
    f.model.snapshot();
    assert.deepEqual(focused,[]);
  }
});

test("withdrawal leaves focus alone when it moved or no content focus was asked",()=>{
  for(const moved of [true,false]){
    const f=fixture();const proxy={},focused=[];
    Object.setPrototypeOf(f.browser,{focus(){focused.push("focus");}});
    f.browser.isConnected=true;
    f.owner.addressToolbar.proxy=proxy;f.window.document.activeElement=proxy;
    f.model.snapshot();
    if(moved){f.browser.focus();f.window.document.activeElement={};}
    focused.length=0;
    f.browser.currentURI.spec="https://example.com/";
    f.model.snapshot();
    assert.deepEqual(focused,[]);
  }
});

test("early presentation cancels on other navigation, failed load or tab closure",()=>{
  for(const cancel of [
    f=>f.model.progress.onStateChange(f.browser,{isTopLevel:true},{QueryInterface:()=>({originalURI:{spec:"https://example.com/"}})},3),
    f=>{f.browser.currentURI.spec="https://example.com/";f.model.progress.onLocationChange(f.browser);},
    f=>f.model.progress.onStateChange(f.browser,{isTopLevel:true},null,6),
    f=>f.model.tabsChanged({type:"TabClose",target:f.window.gBrowser.selectedTab}),
  ]) {
    const f=fixture();openPending(f);assert.equal(f.model.snapshot().enabled,true);
    cancel(f);assert.equal(f.model.snapshot().enabled,false);
    assert.equal(f.attributes.size,0);
  }
});

test("early presentation retains private, override, layout and selection boundaries",()=>{
  for(const change of [f=>f.window.PrivateBrowsingUtils.isWindowPrivate=()=>true,
    f=>f.about.newTabURLOverridden=true,f=>f.window.fullScreen=true,
    f=>f.window.SidebarController={isOpen:true},f=>f.owner.addressToolbar.active=false,
    f=>f.window.gBrowser.selectedTab.splitview=true,
    f=>f.window.gBrowser.selectedBrowser={...f.browser},
    f=>f.prefs.set("fenn.winui.newtab.enabled",false)]) {
    const f=fixture();openPending(f);change(f);
    assert.equal(f.model.snapshot().enabled,false);
  }
  const f=fixture();f.browser.currentURI.spec="about:blank";
  f.model.tabsChanged({type:"TabOpen",target:{linkedBrowser:f.browser},detail:{}});
  assert.equal(f.model.snapshot().enabled,false);
});
test("Firefox's ordinary home and new-tab pages respect private/custom/fullscreen/loading fallback",()=>{
  for(const url of ["about:home","about:newtab"]) {
    for(const change of [f=>f.prefs.set("fenn.winui.newtab.enabled",false),f=>f.prefs.set("browser.newtabpage.enabled",false),
      f=>f.window.PrivateBrowsingUtils.isWindowPrivate=()=>true,f=>f.about.newTabURLOverridden=true,
      f=>f.about.newTabURL="moz-extension://override/",f=>f.browser.currentURI.spec="https://example.com/",
      f=>f.window.fullScreen=true,f=>f.window.gDialogBox.isOpen=true,
      f=>f.browser.webProgress.isLoadingDocument=true,f=>f.owner.addressToolbar.active=false]) {
      const f=fixture();f.browser.currentURI.spec=url;
      assert.equal(f.model.snapshot().enabled,true);change(f);
      assert.equal(f.model.snapshot().enabled,false);assert.equal(f.attributes.size,0);
    }
  }
});
test("the existing-profile startup page publishes native presentation once its load finishes",()=>{
  const f=fixture();
  f.browser.currentURI.spec="about:home";
  f.browser.webProgress.isLoadingDocument=true;
  let publications=0;
  f.owner.invalidateAddress=()=>{
    publications++;
    assert.equal(f.model.snapshot().enabled,true);
  };
  assert.equal(f.model.snapshot().enabled,false);
  f.browser.webProgress.isLoadingDocument=false;
  const {STATE_STOP,STATE_IS_NETWORK}=f.loadFlags;
  f.model.progress.onStateChange(f.browser,{isTopLevel:true},null,STATE_STOP|STATE_IS_NETWORK);
  assert.equal(publications,1);
  assert.ok(f.attributes.has("winui-native-newtab"));
});
test("shortcuts exclude sponsorship and unsafe destinations; stable snapshots retain IDs",()=>{
  const f=fixture(),first=f.model.snapshot(),second=f.model.snapshot();
  assert.equal(first.shortcuts.length,1);assert.equal(first.shortcuts[0].label,"Example");
  assert.equal(first.shortcuts[0].id,second.shortcuts[0].id);
  assert.equal("url" in first.shortcuts[0],false);
  const action=f.action(first.shortcuts[0].id);action.modifiers=1;
  assert.equal(f.model.execute(action),1);assert.equal(f.opened[0][1],"tab");
});
test("shortcut activation revalidates session, document, selection and eligibility",()=>{
  for(const change of [f=>f.owner.addressSession.sessionId="new",f=>f.browser.browsingContext.currentWindowGlobal.innerWindowId++,
    f=>f.browser.currentURI.spec="https://other.example/",f=>f.model.restore(),
    f=>f.window.gBrowser.selectedBrowser={...f.browser},f=>f.model.close()]) {
    const f=fixture(),id=f.model.snapshot().shortcuts[0].id;change(f);
    assert.equal(f.model.execute(f.action(id)),2);assert.equal(f.opened.length,0);
  }
});
test("shortcut removal revokes earlier IDs and turning shortcuts off publishes none",()=>{
  const f=fixture(),id=f.model.snapshot().shortcuts[0].id;
  f.about.getTopSites=()=>[];assert.equal(f.model.snapshot().shortcuts.length,0);
  assert.equal(f.model.execute(f.action(id)),2);
  f.prefs.set("browser.newtabpage.activity-stream.feeds.topsites",false);
  assert.equal(f.model.snapshot().shortcuts.length,0);
});

test("bundled shortcut artwork replaces history misses without replacing actions",()=>{
  const f=fixture(),calls=[];
  const site={url:"https://example.com/",title:"Example",tippyTopIcon:"chrome://activity-stream/content/data/example.png"};
  f.about.getTopSites=()=>[site];f.model.loadImage=(...args)=>calls.push(args);
  const first=f.model.snapshot();
  assert.equal(calls[0][1],site.tippyTopIcon);
  // Shortcut icons are decoded at 48 pixels.
  assert.equal(calls[0][2],48);
  assert.equal(calls.length,1);
  assert.equal(first.image,undefined);
  assert.equal(JSON.stringify(first.greetings),JSON.stringify({morning:"winui-newtab-greeting-morning",
    afternoon:"winui-newtab-greeting-afternoon",evening:"winui-newtab-greeting-evening"}));
  const pixels={width:32,height:32,pixels:"00"};f.model.images.set("48 "+site.tippyTopIcon,pixels);
  const second=f.model.snapshot();
  assert.equal(second.shortcuts[0].id,first.shortcuts[0].id);
  assert.equal(f.model.imagePixels.get(second.shortcuts[0].imageId),pixels);
  site.tippyTopIcon="https://unrequested.example/icon.png";
  assert.equal(f.model.snapshot().shortcuts[0].imageId,undefined);
  assert.equal(calls.at(-1)[1],"");
});


test("internal stock restoration preserves current typing once without changing navigation policy",()=>{
  for (const [change,expected] of [[()=>{},1],[f=>f.browser.currentURI.spec="https://example.com/",0],
    [f=>f.browser.isNavigating=true,0],[f=>f.browser.browsingContext.currentWindowGlobal={innerWindowId:2},0],
    [f=>f.target="https://example.com/",0]]) {
    const f=fixture();f.target="about:newtab";
    let value="latest edit",retained=0;
    Object.defineProperty(f.browser,"userTypedValue",{get:()=>value,set:v=>{value=v;retained++;}});
    f.model.stockReloads.set(f.browser,f.browser.browsingContext.currentWindowGlobal);
    change(f);
    const request={QueryInterface:()=>({originalURI:{spec:f.target}})};
    f.model.progress.onStateChange(f.browser,{isTopLevel:true},request,3);
    assert.equal(retained,expected);
    const once=retained;
    f.model.progress.onStateChange(f.browser,{isTopLevel:true},request,3);
    assert.equal(retained,once);assert.equal(value,"latest edit");
  }
});

test("startup offers the cached page only for a plain default-page launch",()=>{
  const f=fixture();const expected=initial=>f.context.startupNewTabExpected(initial);
  assert.equal(expected("about:home"),true);assert.equal(expected("about:newtab"),true);
  for(const initial of ["about:blank","about:welcome|about:home","https://example.com/",""])
    assert.equal(expected(initial),false,initial);
  for(const [key,value] of [["browser.startup.page",3],["browser.sessionstore.resume_session_once",true],
    ["fenn.winui.newtab.enabled",false],["browser.newtabpage.enabled",false],["fenn.winui.navigation.toolbar.enabled",false]]){
    const g=fixture();g.prefs.set(key,value);assert.equal(g.context.startupNewTabExpected("about:home"),false,key);
  }
  const g=fixture();g.about.newTabURLOverridden=true;assert.equal(g.context.startupNewTabExpected("about:home"),false);
});

test("the startup cache keeps destinations in Firefox's file and resolves queued shortcuts",async()=>{
  const f=fixture({io:true,files:{"P/fenn-startup-newtab-targets.json":JSON.stringify({version:1,targets:{
    abc:"https://example.com/",bad:"javascript:alert(1)","Upper":"https://example.org/"}})}});
  assert.equal(f.context.offerStartupNewTab("about:home"),true);
  assert.equal(f.context.offerStartupNewTab("about:home"),false);
  assert.equal(await f.context.resolveStartupShortcut("abc"),"https://example.com/");
  assert.equal(await f.context.resolveStartupShortcut("bad"),null);
  assert.equal(await f.context.resolveStartupShortcut("Upper"),null);
  assert.equal(await f.context.resolveStartupShortcut("missing"),null);
  f.about.getTopSites=()=>[{url:"https://example.com/",title:"Example"},{url:"https://new.example/",title:"New"}];
  const live=f.model.snapshot();assert.equal(live.enabled,true);
  assert.equal(f.timers.length,1);f.timers.shift()();
  await new Promise(resolve=>setTimeout(resolve,10));
  const presentation=JSON.parse(f.files.get("P/fenn-startup-newtab.json"));
  const targets=JSON.parse(f.files.get("P/fenn-startup-newtab-targets.json")).targets;
  assert.equal(JSON.stringify(presentation).includes("https:"),false);
  assert.equal(presentation.locale,"en-US");
  assert.deepEqual(presentation.shortcuts.map(s=>s.label),["Example","New"]);
  assert.equal(presentation.shortcuts[0].id,"abc");
  assert.match(presentation.shortcuts[1].id,/^[0-9a-f]{32}$/);
  assert.deepEqual(Object.values(targets),["https://example.com/","https://new.example/"]);
  assert.equal(await f.context.resolveStartupShortcut(presentation.shortcuts[1].id),"https://new.example/");
});

test("the first startup window keeps its initial default page presented while it loads",()=>{
  const f=fixture({io:true});f.window.gBrowser.tabs=[{}];
  f.browser.currentURI.spec="about:blank";f.browser.browsingContext.currentWindowGlobal=null;
  f.context.offerStartupNewTab("about:home");
  const model=new f.context.WinUINewTabPage(f.window,f.owner);model.loadImage=()=>{};
  assert.equal(model.snapshot().enabled,true);
  const request={QueryInterface:()=>({originalURI:{spec:"about:home"}})};
  f.browser.webProgress.isLoadingDocument=true;
  model.progress.onStateChange(f.browser,{isTopLevel:true},request,3);
  f.browser.currentURI.spec="about:home";model.progress.onLocationChange(f.browser);
  assert.equal(model.snapshot().enabled,true);
  const other=new f.context.WinUINewTabPage(f.window,f.owner);
  assert.equal(other.pendingNewTabs.has(f.browser),false);
});

test("startup handoff keeps the cached page through toolbar activation and feed loading",async()=>{
  const image={width:1,height:1,pixels:"00000000"};
  const f=fixture({io:true,files:{
    "P/fenn-startup-newtab-targets.json":JSON.stringify({version:1,targets:{abc:"https://example.com/",def:"https://example.org/"}}),
    "P/fenn-startup-newtab.json":JSON.stringify({version:1,shortcuts:[{id:"abc",label:"Cached A",image},{id:"def",label:"Cached B",image:null}]})}});
  f.window.gBrowser.tabs=[{}];
  f.browser.currentURI.spec="about:blank";f.browser.browsingContext.currentWindowGlobal=null;
  f.context.offerStartupNewTab("about:home");
  await new Promise(resolve=>setTimeout(resolve,10));
  f.owner.addressToolbar={active:false};
  const model=new f.context.WinUINewTabPage(f.window,f.owner);model.loadImage=()=>{};
  // First publication precedes toolbar activation; the feed has not loaded.
  const first=model.snapshot();
  assert.equal(first.enabled,true);
  assert.deepEqual(first.shortcuts.map(s=>[s.id,s.label]),[["abc","Cached A"],["def","Cached B"]]);
  assert.equal(JSON.stringify(model.imagePixels.get(first.shortcuts[0].imageId)),JSON.stringify(image));
  f.owner.addressToolbar.active=true;
  f.about.activityStream={store:{getState:()=>({TopSites:{initialized:true}})}};
  f.about.getTopSites=()=>[{url:"https://example.org/",title:"Live B"},{url:"https://example.com/",title:"Live A"},{url:"https://new.example/",title:"New"}];
  const live=model.snapshot();
  assert.deepEqual(live.shortcuts.map(s=>s.id).slice(0,2),["def","abc"]);
  assert.match(live.shortcuts[2].id,/^[0-9a-f]{32}$/);
  // Another window's ordinary tab still waits for its own toolbar activation.
  const other=fixture();other.owner.addressToolbar={active:false};
  assert.equal(other.model.snapshot().enabled,false);
});

test("change notifications keep Gecko's markers until the next snapshot decides",()=>{
  const f=fixture();
  assert.equal(f.model.snapshot().enabled,true);
  assert.equal(f.attributes.has("winui-native-newtab"),true);
  const id=f.model.snapshot().shortcuts[0].id;
  f.model.changed({type:"newtab-top-sites-changed"});
  // Removing the markers here would expose Gecko's opaque tab panel until the
  // asynchronous publication; actions are still revoked at once.
  assert.equal(f.attributes.has("winui-native-newtab"),true);
  assert.equal(f.model.execute(f.action(id)),2);
  assert.equal(f.model.snapshot().enabled,true);
  assert.equal(f.attributes.has("winui-native-newtab"),true);
  f.prefs.set("fenn.winui.newtab.enabled",false);f.model.changed();
  assert.equal(f.attributes.has("winui-native-newtab"),true);
  assert.equal(f.model.snapshot().enabled,false);
  assert.equal(f.attributes.has("winui-native-newtab"),false);
});

test("the cache carries the default tab face and empty-field address for the shell",async()=>{
  const icon={width:1,height:1,pixels:"00000000"},engine={width:1,height:1,pixels:"ffffffff"};
  const f=fixture({io:true,icon:"chrome://branding/content/icon32.png",favicons:[["chrome://branding/content/icon32.png",icon]]});
  const snapshot=f.model.snapshot();assert.equal(snapshot.enabled,true);
  f.model.noteAddress({newTab:snapshot,text:"",placeholder:"Search with Engine",modes:{image:engine,buttonLabel:"Engine"}});
  f.model.noteAddress({newTab:snapshot,text:"typed",placeholder:"ignored"});
  f.timers.shift()();await new Promise(resolve=>setTimeout(resolve,10));
  const presentation=JSON.parse(f.files.get("P/fenn-startup-newtab.json"));
  const targets=JSON.parse(f.files.get("P/fenn-startup-newtab-targets.json"));
  assert.deepEqual(presentation.tab,{title:"New Tab",image:icon});
  assert.deepEqual(presentation.address,{placeholder:"Search with Engine",mode:{image:engine,label:"Engine"}});
  assert.equal(JSON.stringify(presentation).includes("chrome:"),false);
  assert.equal(presentation.greetings.afternoon,"winui-newtab-greeting-afternoon");
  assert.equal(presentation.subline,"winui-newtab-subline");
  assert.equal(presentation.shortcutsEdit,"winui-newtab-shortcuts-edit");
  assert.equal("image" in presentation,false);
  assert.equal(targets.tabIcon,"chrome://branding/content/icon32.png");
  // A fresh session uses that face for its claimed startup tab until Firefox decodes its own.
  const g=fixture({io:true,files:{"P/fenn-startup-newtab.json":JSON.stringify(presentation),
    "P/fenn-startup-newtab-targets.json":JSON.stringify(targets)}});
  g.context.offerStartupNewTab("about:home");await new Promise(resolve=>setTimeout(resolve,10));
  const tab={linkedBrowser:{currentURI:{spec:"about:home"}}};
  assert.deepEqual(g.context.startupTabImage(tab,"",1),icon);
  assert.deepEqual(g.context.startupTabImage(tab,"chrome://branding/content/icon32.png",1),icon);
  assert.equal(g.context.startupTabImage(tab,"https://other/icon.png",1),null);
  assert.equal(g.context.startupTabImage(tab,"",2),null);
  tab.linkedBrowser.currentURI.spec="https://example.com/";
  assert.equal(g.context.startupTabImage(tab,"",1),null);
  // Until Firefox decodes the engine icon, the same engine keeps the cached one.
  const pending={text:"typed",modes:{buttonLabel:"Engine"}};
  g.model.noteAddress(pending);
  assert.equal(JSON.stringify(pending.modes),JSON.stringify({buttonLabel:"Engine",image:engine}));
  const other={text:"typed",modes:{buttonLabel:"Other"}};
  g.model.noteAddress(other);
  assert.equal(other.modes.image,undefined);
});

const settle=()=>new Promise(resolve=>setTimeout(resolve,10));
const visit=(uri,title,minutesAgo)=>({uri,title,time:(Date.now()-minutesAgo*60000)*1000});
const mark=(guid,url,title)=>({guid,url:new URL(url),title,dateAdded:new Date(Date.now()-3600000)});

test("Home lists publish recent http(s) history and bookmarks as opaque rows",async()=>{
  const f=fixture({history:[visit("https://www.example.com/a","A",5),visit("about:config","Config",6),
      visit("https://www.example.com/a","A again",7),visit("https://b.example/","",8)],
    bookmarks:[mark("g1","https://saved.example/x","Saved X"),mark("g2","javascript:void(0)","Script")]});
  const first=f.model.snapshot();
  assert.equal(first.lists.length,2);
  assert.equal(first.lists[0].loading,true);
  assert.equal(first.lists[0].menu,"history");assert.equal(first.lists[1].menu,"bookmarks");
  await settle();
  const ready=f.model.snapshot();
  const [recent,saved]=ready.lists;
  assert.equal(recent.loading,false);
  assert.equal(JSON.stringify(recent.rows.map(r=>[r.label,r.detail])),JSON.stringify([["A","example.com"],["https://b.example/","b.example"]]));
  assert.equal(recent.rows[0].caption,"5 min. ago");
  assert.equal(JSON.stringify(saved.rows.map(r=>r.label)),JSON.stringify(["Saved X"]));
  for (const row of [...recent.rows,...saved.rows]) {
    assert.match(row.id,/^[rs][0-9a-f]{32}$/);
    assert.equal("url" in row || "guid" in row,false);
  }
});

test("Home list rows open through Firefox and titles fall back to the Library",async()=>{
  const f=fixture({history:[visit("https://a.example/","A",1)],bookmarks:[mark("g1","https://saved.example/","Saved")]});
  f.model.snapshot();await settle();
  const [recent,saved]=f.model.snapshot().lists;
  assert.equal(f.model.execute(f.action(recent.rows[0].id)),1);
  assert.equal(f.opened.at(-1)[0],"https://a.example/");
  assert.equal(f.model.execute(f.action(saved.rows[0].id)),1);await settle();
  assert.equal(f.opened.at(-1)[0],"https://saved.example/");
  // A bookmark changed since publication is not opened.
  f.bookmarks[0].url=new URL("https://moved.example/");
  const count=f.opened.length;
  assert.equal(f.model.execute(f.action(saved.rows[0].id)),1);await settle();
  assert.equal(f.opened.length,count);
  assert.equal(f.model.execute(f.action("r"+"0".repeat(32))),2);
  assert.equal(f.model.execute(f.action(recent.more)),1);
  assert.equal(f.model.execute(f.action(saved.more)),1);
  assert.equal(JSON.stringify(f.organizer),JSON.stringify(["History","AllBookmarks"]));
});

test("Home lists reload only while presented, except after a removal",async()=>{
  const f=fixture({history:[visit("https://a.example/","A",1)]});
  f.model.snapshot();await settle();
  f.prefs.set("fenn.winui.newtab.enabled",false);f.model.snapshot();
  f.placesListeners[0]([{type:"page-visited"}]);
  assert.equal(f.windowTimers.length,0);
  f.placesListeners[0]([{type:"page-removed"}]);
  assert.equal(f.windowTimers.length,1);
});

test("the startup cache keeps Home rows without times and drops them on removal",async()=>{
  const f=fixture({io:true,history:[visit("https://a.example/","A",1)],bookmarks:[mark("g1","https://saved.example/","Saved")]});
  f.model.snapshot();await settle();f.model.snapshot();
  f.timers.shift()();await settle();
  const presentation=JSON.parse(f.files.get("P/fenn-startup-newtab.json"));
  const targets=JSON.parse(f.files.get("P/fenn-startup-newtab-targets.json")).targets;
  const [recent,saved]=presentation.lists;
  assert.equal(recent.rows.length,1);assert.equal(recent.rows[0].caption,"");assert.equal(recent.loading,false);
  assert.equal(targets[recent.rows[0].id],"https://a.example/");
  assert.equal(targets[saved.rows[0].id],"https://saved.example/");
  assert.equal(JSON.stringify(presentation).includes("https://"),false);
  // The next session presents and opens the cached rows until its own lists load.
  const g=fixture({io:true,files:Object.fromEntries(f.files)});
  await g.context.loadStartupTargets();
  const cached=g.model.snapshot().lists;
  assert.equal(cached[0].rows[0].id,recent.rows[0].id);assert.equal(cached[0].loading,false);
  assert.equal(g.model.execute(g.action(recent.rows[0].id)),1);
  assert.equal(g.opened.at(-1)[0],"https://a.example/");
  // A removal while Home is not presented scrubs both files.
  g.prefs.set("fenn.winui.newtab.enabled",false);g.model.snapshot();
  g.placesListeners[0]([{type:"history-cleared"}]);g.windowTimers.shift()();await settle();await settle();
  assert.equal("lists" in JSON.parse(g.files.get("P/fenn-startup-newtab.json")),false);
  const left=JSON.parse(g.files.get("P/fenn-startup-newtab-targets.json")).targets;
  assert.equal(Object.keys(left).some(id=>/^[rs][0-9a-f]{32}$/.test(id)),false);
});

test("Recent rows are not cached when history is cleared at shutdown",async()=>{
  const f=fixture({io:true,history:[visit("https://a.example/","A",1)],bookmarks:[mark("g1","https://saved.example/","Saved")]});
  f.prefs.set("privacy.sanitize.sanitizeOnShutdown",true);
  f.model.snapshot();await settle();f.model.snapshot();
  f.timers.shift()();await settle();
  const [recent,saved]=JSON.parse(f.files.get("P/fenn-startup-newtab.json")).lists;
  assert.equal(recent.rows.length,0);assert.equal(saved.rows.length,1);
});

test("Home publishes its subline, Edit label and empty states; Edit is no longer an action",async()=>{
  const f=fixture();
  const first=f.model.snapshot();
  assert.equal(first.subline,"winui-newtab-subline");
  assert.equal(first.shortcutsEdit,"winui-newtab-shortcuts-edit");
  assert.equal(first.lists[0].emptyTitle,"winui-newtab-recent-empty-title");
  assert.equal(first.lists[1].empty,"winui-newtab-saved-empty");
  const count=f.opened.length;
  assert.equal(f.model.execute(f.action("shortcutsedit")),2);
  assert.equal(f.opened.length,count);
});

const plain=value=>JSON.parse(JSON.stringify(value));
const editSites=()=>[
  {url:"https://pinned.example/",label:"Mine",hostname:"pinned.example",isPinned:true,customScreenshotURL:"https://img.example/a.png"},
  {url:"https://ad.example/",sponsored_position:1},
  {url:"https://frecent.example/",title:"Frecent page",hostname:"frecent.example"}];
const edit=(op,id,url="",label="")=>({version:1,command:"newtab-shortcut-edit",session:"session-1",op,id,url,label});

test("shortcut editing is offered only with a loaded top-sites feed and every label",()=>{
  assert.equal(fixture().model.snapshot().shortcutEditor,null);
  assert.equal("edit" in fixture().model.snapshot().shortcuts[0],false);
  assert.equal(fixture({store:true,missingStrings:["newtab-menu-pin"]}).model.snapshot().shortcutEditor,null);
  const f=fixture({store:true,sites:editSites()});
  const view=f.model.snapshot();
  assert.equal(view.editDone,"winui-newtab-shortcuts-done");
  assert.equal(view.shortcutEditor.addName,"newtab-topsites-add-shortcut-title.aria-label");
  assert.equal(view.shortcutEditor.urlPlaceholder,"newtab-topsites-url-input.placeholder");
  assert.equal(view.shortcutEditor.dismiss,"newtab-menu-dismiss");
  const [mine,frecent]=view.shortcuts;
  assert.equal(mine.pinned,true);assert.equal(frecent.pinned,false);
  assert.deepEqual(plain(mine.edit),{url:"https://pinned.example/",label:"Mine"});
  // Firefox's edit form starts an unlabelled site with its host name.
  assert.deepEqual(plain(frecent.edit),{url:"https://frecent.example/",label:"frecent.example"});
  // Captions follow Firefox's tiles: the custom label, else the short host name.
  assert.equal(mine.label,"Mine");assert.equal(frecent.label,"frecent.example");
  assert.match(frecent.options,/^winui-newtab-shortcut-options:.*frecent\.example/);
});

test("shortcut edits dispatch Firefox's top-sites actions at the feed's own slots",()=>{
  const f=fixture({store:true,sites:editSites()});
  const [mine,frecent]=f.model.snapshot().shortcuts;
  assert.equal(f.model.editShortcut(edit("pin",frecent.id)),1);
  // The sponsored row between them still counts: the feed's index is 2.
  assert.deepEqual(plain(f.dispatched.pop()),{type:"TOP_SITES_PIN",data:{site:{url:"https://frecent.example/"},index:2}});
  assert.equal(f.model.editShortcut(edit("pin",mine.id)),1);
  assert.equal(f.dispatched.length,0);
  assert.equal(f.model.editShortcut(edit("unpin",mine.id)),1);
  assert.deepEqual(plain(f.dispatched.pop()),{type:"TOP_SITES_UNPIN",data:{site:{url:"https://pinned.example/"}}});
  assert.equal(f.model.editShortcut(edit("dismiss",frecent.id)),1);
  assert.deepEqual(plain(f.dispatched.pop()),{type:"BLOCK_URL",data:[{url:"https://frecent.example/"}]});
  // A pinned shortcut is unpinned before it is blocked.
  assert.equal(f.model.editShortcut(edit("dismiss",mine.id)),1);
  assert.deepEqual(plain(f.dispatched.splice(0)),[{type:"TOP_SITES_UNPIN",data:{site:{url:"https://pinned.example/"}}},
    {type:"BLOCK_URL",data:[{url:"https://pinned.example/"}]}]);
  // Editing keeps the custom image; a missing scheme means http, as in Firefox's form.
  assert.equal(f.model.editShortcut(edit("save",mine.id,"  example.org/x "," Renamed ")),1);
  assert.deepEqual(plain(f.dispatched.pop()),{type:"TOP_SITES_PIN",data:{site:{url:"http://example.org/x",label:"Renamed",
    customScreenshotURL:"https://img.example/a.png"},index:0}});
  // Adding pins at -1 (the feed's insert path); an empty title is left out.
  assert.equal(f.model.editShortcut(edit("save","","https://new.example/","")),1);
  assert.deepEqual(plain(f.dispatched.pop()),{type:"TOP_SITES_PIN",data:{site:{url:"https://new.example/"},index:-1}});
});

test("shortcut edits are rejected without a valid session, row, document, URL or operation",()=>{
  const f=fixture({store:true,sites:editSites()});
  const [mine]=f.model.snapshot().shortcuts;
  for (const action of [
    {...edit("pin",mine.id),session:"other"},{...edit("pin",mine.id),version:2},
    edit("rename",mine.id),edit("pin",""),edit("pin","unknown"),
    edit("save",mine.id,"javascript:alert(1)"),edit("save",mine.id,"ftp://example.com/"),
    edit("save","",""),edit("save","","https://x.example/","x".repeat(257)),
    edit("save","","https://x.example/"+"a".repeat(2048))])
    assert.equal(f.model.editShortcut(action),2,JSON.stringify(action).slice(0,80));
  f.browser.browsingContext.currentWindowGlobal={innerWindowId:9};
  assert.equal(f.model.editShortcut(edit("pin",mine.id)),2);
  assert.equal(f.dispatched.length,0);
  assert.equal(fixture({sites:editSites()}).model.editShortcut(edit("save","","https://x.example/")),2);
});

test("shortcut icons prefer the curated icon, then a rich icon the feed holds, then Places",()=>{
  const f=fixture(),calls=[];
  const sites=[
    {url:"https://curated.example/",hostname:"curated",tippyTopIcon:"chrome://x/curated.png",favicon:"data:image/png;base64,AA",faviconSize:96},
    {url:"https://rich.example/",hostname:"rich",favicon:"data:image/png;base64,BB",faviconSize:180},
    {url:"https://small.example/",hostname:"small",favicon:"data:image/png;base64,CC",faviconSize:16}];
  f.about.getTopSites=()=>sites;f.model.loadImage=(...args)=>calls.push(args);
  f.model.snapshot();
  assert.deepEqual(calls.map(c=>[c[1],c[2]]),[["chrome://x/curated.png",48],["data:image/png;base64,BB",48],["",48]]);
});

test("images travel once each by ID on the publish-only channel, and again on request",()=>{
  const f=fixture();
  const pixels={width:48,height:48,pixels:"ab"};
  f.model.images.set("48 https://example.com/",pixels);
  const first=f.model.snapshot();
  const id=first.shortcuts[0].imageId;
  assert.match(id,/^i[0-9a-z]+$/);
  assert.equal("image" in first.shortcuts[0],false);
  assert.equal(f.published.length,1);
  assert.deepEqual(f.published[0],{version:2,publishOnly:true,homeImages:{images:[{id,width:48,height:48,pixels:"ab"}]}});
  // Unchanged images are not sent again, and keep their IDs.
  assert.equal(f.model.snapshot().shortcuts[0].imageId,id);
  assert.equal(f.published.length,1);
  // The shell asks again for what it lacks.
  assert.equal(f.model.resendImages({version:1,command:"newtab-images",ids:[id]}),1);
  f.model.snapshot();
  assert.equal(f.published.length,2);
  for (const ids of [["x"],"i1",Array(65).fill("i1")])
    assert.equal(f.model.resendImages({version:1,command:"newtab-images",ids}),2);
});

test("Recent leads with up to two rows that have preview images, and caches only the flag",async()=>{
  const f=fixture({io:true});
  f.model.lists.recent=[
    {id:"r"+"1".repeat(32),url:"https://a.example/",label:"A",time:1},
    {id:"r"+"2".repeat(32),url:"https://b.example/",label:"B",time:1,previewUrl:"https://img.example/b.jpg"},
    {id:"r"+"3".repeat(32),url:"https://c.example/",label:"C",time:1,previewUrl:"https://img.example/c.jpg"},
    {id:"r"+"4".repeat(32),url:"https://d.example/",label:"D",time:1,previewUrl:"https://img.example/d.jpg"}];
  f.model.lists.saved=[];
  const loads=[];f.model.loadPreview=url=>loads.push(url);
  const preview={width:288,height:162,pixels:"cd"};
  f.model.images.set("preview https://img.example/b.jpg",preview);
  const recent=f.model.snapshot().lists[0];
  assert.deepEqual(plain(recent.rows.map(r=>[r.label,!!r.preview])),[["B",true],["C",true],["A",false],["D",false]]);
  assert.equal(f.model.imagePixels.get(recent.rows[0].previewId),preview);
  assert.equal(recent.rows[1].previewId,undefined);
  assert.deepEqual(plain(loads),["https://img.example/b.jpg","https://img.example/c.jpg"]);
  f.timers.shift()();await new Promise(resolve=>setTimeout(resolve,10));
  const cached=JSON.parse(f.files.get("P/fenn-startup-newtab.json")).lists[0].rows;
  assert.deepEqual(cached.map(r=>[r.label,!!r.preview]),[["B",true],["C",true],["A",false],["D",false]]);
  assert.equal(JSON.stringify(cached).includes("cd"),false);
  assert.equal(JSON.stringify(cached).includes("img.example"),false);
});

test("Recent reads Firefox's saved preview image URL and keeps only http(s) ones",async()=>{
  const f=fixture({history:[{uri:"https://a.example/",title:"A",time:1000},{uri:"https://b.example/",title:"B",time:900}],
    previews:{"https://a.example/":"https://img.example/a.png","https://b.example/":"javascript:alert(1)"}});
  const rows=await f.model.lists.loadRecent();
  assert.equal(rows[0].previewUrl,"https://img.example/a.png");
  assert.equal(rows[1].previewUrl,undefined);
});

test("each newly opened tab gets its own arrival number, kept after focus enters",()=>{
  const f=fixture();
  assert.equal(f.model.snapshot().arrival,0);
  const tab={linkedBrowser:f.browser};
  f.model.tabsChanged({type:"TabOpen",target:tab});
  f.model.changed({type:"TabSelect",target:tab});
  assert.equal(f.model.snapshot().arrival,1);
  f.model.focusEntered();
  const after=f.model.snapshot();
  assert.equal(after.animate,false);assert.equal(after.arrival,1);
  // Selecting it again (not newly opened) keeps its number.
  f.model.changed({type:"TabSelect",target:tab});
  assert.equal(f.model.snapshot().arrival,1);
  const second={linkedBrowser:f.browser};
  f.model.tabsChanged({type:"TabOpen",target:second});
  f.model.changed({type:"TabSelect",target:second});
  assert.equal(f.model.snapshot().arrival,2);
});

const card=(name,hidden,extra={})=>({version:1,command:"newtab-home-card",session:"session-1",card:name,hidden,...extra});

test("Home's edit mode hides and shows its cards through their preferences",()=>{
  const f=fixture({history:[{uri:"https://visited.example/",title:"Visited",time:1}]});
  const first=f.model.snapshot();
  assert.equal(first.editDone,"winui-newtab-shortcuts-done");
  assert.equal(first.lists[0].hidden,false);
  assert.match(first.lists[0].hide,/^winui-newtab-card-hide:.*winui-newtab-recent/);
  assert.match(first.lists[1].show,/^winui-newtab-card-show:.*winui-newtab-saved/);
  assert.equal(f.model.setCardHidden(card("recent",true)),1);
  assert.equal(f.prefs.get("fenn.winui.newtab.recent.enabled"),false);
  const hidden=f.model.snapshot().lists[0];
  // A hidden card publishes no rows and is not loading.
  assert.equal(hidden.hidden,true);assert.equal(hidden.rows.length,0);assert.equal(hidden.loading,false);
  assert.equal(f.model.setCardHidden(card("recent",false)),1);
  assert.equal(f.prefs.get("fenn.winui.newtab.recent.enabled"),true);
  for (const action of [card("history",true),card("saved","yes"),card("saved",true,{session:"other"}),card("saved",true,{version:2})])
    assert.equal(f.model.setCardHidden(action),2,JSON.stringify(action));
  assert.equal(f.prefs.has("fenn.winui.newtab.saved.enabled"),false);
});

test("the startup cache leaves out hidden cards and edit labels",async()=>{
  const f=fixture({io:true,bookmarks:[{guid:"b1",url:new URL("https://saved.example/"),title:"Saved page"}]});
  f.prefs.set("fenn.winui.newtab.recent.enabled",false);
  f.model.snapshot();
  f.timers.shift()();await new Promise(resolve=>setTimeout(resolve,10));
  const presentation=JSON.parse(f.files.get("P/fenn-startup-newtab.json"));
  assert.deepEqual(presentation.lists.map(list=>list.id),["saved"]);
  assert.equal("hide" in presentation.lists[0],false);
  assert.equal("editDone" in presentation,false);
});

test("the startup cache never carries edit state or shortcut URLs",async()=>{
  const f=fixture({io:true,store:true,sites:editSites()});
  f.model.snapshot();
  f.timers.shift()();await new Promise(resolve=>setTimeout(resolve,10));
  const presentation=f.files.get("P/fenn-startup-newtab.json");
  assert.equal(presentation.includes("pinned.example"),false);
  assert.equal(presentation.includes("shortcutEditor"),false);
  assert.equal(presentation.includes("\"edit\""),false);
});
