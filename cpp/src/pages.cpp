// The browser's own pages (feather://settings and so on) and the orders they send back.
#include "app.h"

#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>

// People see feather://settings. The engine is given https://feather.internal/settings instead: an ordinary
// secure address, which every engine version handles the same way. ".internal" is reserved for private use,
// and the app answers these requests itself, so nothing is looked up or sent.
static const std::wstring kOwn = L"https://feather.internal/";
bool IsOwnPage(const std::wstring& url) { return Starts(url, L"feather://"); }
std::wstring ToEngine(const std::wstring& u) { return IsOwnPage(u) ? kOwn + u.substr(10) : u; }
std::wstring FromEngine(const std::wstring& u) {
  if (!Starts(u, kOwn)) return u;
  std::wstring r = L"feather://" + u.substr(kOwn.size());
  while (r.size() > 10 && r.back() == L'/') r.pop_back();
  return r;
}

static const char kPage[] = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8"><title>Feather</title>
<style>
:root{--bg:#fff;--side:#f0f4f3;--card:#fff;--text:#1f2424;--dim:#5d6766;--line:#dee4e2;--acc:#0b7a6c;--on:#fff;--hover:#e6ecea;--bad:#c53929;color-scheme:light}
@media (prefers-color-scheme:dark){:root{--bg:#1f2225;--side:#272b2e;--card:#272b2e;--text:#e8ebed;--dim:#9ea6ab;--line:#3e4347;--acc:#5ec8b4;--on:#0f1e1c;--hover:#33383c;--bad:#f28b82;color-scheme:dark}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);font:14px/1.5 "Segoe UI",system-ui,sans-serif;display:flex;min-height:100vh}
nav{width:216px;flex:none;background:var(--side);padding:22px 12px;position:sticky;top:0;height:100vh;overflow:auto}
nav b{display:block;font-size:19px;font-weight:600;padding:0 12px 14px}nav a{display:block;padding:8px 12px;border-radius:8px;color:var(--text);text-decoration:none;margin:2px 0}
nav a:hover{background:var(--hover)}nav a.on{background:var(--acc);color:var(--on);font-weight:600}
main{flex:1;min-width:0;padding:30px 36px 60px;max-width:900px}h1{font-size:25px;font-weight:600;margin:0 0 18px}h2{font-size:15px;font-weight:600;margin:28px 0 6px}
.row{display:flex;align-items:center;gap:14px;padding:12px 2px;border-bottom:1px solid var(--line)}.row>div:first-child{flex:1;min-width:0}.row small,.dim{color:var(--dim);font-size:12.5px}.row small{display:block}
button,select,input[type=text],input[type=search],input[type=number]{font:inherit;color:inherit;background:var(--card);border:1px solid var(--line);border-radius:8px;padding:6px 12px;min-height:34px}
button{cursor:pointer}button:hover{background:var(--hover)}button.main{background:var(--acc);border-color:var(--acc);color:var(--on);font-weight:600}button.main:hover{filter:brightness(1.08)}button:disabled{opacity:.5;cursor:default}
button.x{border:0;background:none;padding:4px 9px;min-height:28px;color:var(--dim)}button.x:hover{background:var(--hover);color:var(--text)}
input[type=checkbox]{accent-color:var(--acc);width:17px;height:17px;flex:none}:focus-visible{outline:2px solid var(--acc);outline-offset:2px}
input[type=search]{width:100%;max-width:440px;margin-bottom:12px}.item{display:flex;align-items:center;gap:12px;padding:6px 8px;border-radius:8px}.item:hover{background:var(--hover)}
.item a{color:var(--text);text-decoration:none;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.item a:hover{text-decoration:underline}.item .host{color:var(--dim);white-space:nowrap;overflow:hidden;text-overflow:ellipsis;flex:1;min-width:0;font-size:13px}
.item time{color:var(--dim);width:66px;flex:none;font-size:12.5px}.day{font-weight:600;margin:18px 0 4px}.kids{margin-left:22px;border-left:1px solid var(--line);padding-left:8px}
.bar{display:flex;gap:10px;flex-wrap:wrap;align-items:center;margin:0 0 14px}.note{background:var(--side);border-radius:10px;padding:12px 16px;margin:12px 0}.bad{color:var(--bad)}
.big{display:flex;gap:30px;flex-wrap:wrap;margin:6px 0 16px}.big div{font-size:34px;font-weight:600;line-height:1.2;font-variant-numeric:tabular-nums}.big span{display:block;font-size:13px;font-weight:400;color:var(--dim)}
table{border-collapse:collapse;width:100%}td{padding:7px 8px 7px 2px;border-bottom:1px solid var(--line);vertical-align:top}td:first-child{white-space:nowrap;width:215px}kbd{font:12.5px "Segoe UI",sans-serif;border:1px solid var(--line);border-bottom-width:2px;border-radius:5px;padding:1px 6px;background:var(--side)}
.ellip{white-space:nowrap;overflow:hidden;text-overflow:ellipsis}@media(max-width:640px){body{display:block}nav{width:auto;height:auto;position:static;padding:12px}nav a{display:inline-block}main{padding:20px 16px 50px}}
</style></head><body><nav aria-label="Pages"><b>Feather</b></nav><main></main><script>
'use strict';
const P=location.pathname.slice(1)||'settings',W=window.chrome.webview,M=document.querySelector('main'),N=document.querySelector('nav');
const send=(c,o)=>W.postMessage(Object.assign({c},o||{}));
const el=(t,a,...k)=>{const e=document.createElement(t);for(const[n,v]of Object.entries(a||{})){if(v==null||v===false)continue;if(n.startsWith('on'))e.addEventListener(n.slice(2),v);else if(n==='value'||n==='checked')e[n]=v;else e.setAttribute(n,v===true?'':v)}e.append(...k.flat().filter(x=>x!=null));return e};
const NAV=[['settings','Settings'],['profiles','Profiles'],['memory','Memory'],['extensions','Extensions'],['import','Import from Chrome'],['bookmarks','Bookmarks'],['history','History'],['clear','Clear browsing data'],['help','Help and shortcuts']];
for(const[k,v]of NAV)N.append(el('a',{href:'/'+k,class:k===P?'on':null},v));
document.title=(NAV.find(x=>x[0]===P)||['','Feather'])[1];
const H=t=>el('h1',{},t);const on={};W.addEventListener('message',e=>{const f=on[e.data.c];if(f)f(e.data)});
const row=(t,s,...c)=>el('div',{class:'row'},el('div',{},t,s?el('small',{},s):null),...c);
let S={};const set=(k,v)=>{S[k]=v;send('settings.set',{v:{[k]:v}})};
const tick=(k,t,s)=>{const i=el('input',{type:'checkbox',id:k,checked:!!S[k],onchange:e=>set(k,e.target.checked)});return row(el('label',{for:k},t),s,i)};
const pick=(k,t,s,o)=>{const i=el('select',{id:k,onchange:e=>set(k,typeof o[0][0]==='number'?+e.target.value:e.target.value)},o.map(([v,l])=>el('option',{value:v},l)));if(!o.some(x=>x[0]===S[k]))i.append(el('option',{value:S[k]},String(S[k])));i.value=S[k];return row(el('label',{for:k},t),s,i)};
const pages={
settings(){on['settings']=m=>{S=m.v;const eng={'https://www.google.com/search?q=%s':'Google','https://www.bing.com/search?q=%s':'Bing','https://duckduckgo.com/?q=%s':'DuckDuckGo','https://search.brave.com/search?q=%s':'Brave Search'};
 const home=el('input',{type:'text',value:S.home,placeholder:'New tab page','aria-label':'Home page',onchange:e=>set('home',e.target.value)});
 const never=el('input',{type:'text',style:'width:260px',value:(S.neverSleep||[]).join(', '),placeholder:'example.com, mail.google.com','aria-label':'Sites to keep awake',onchange:e=>set('neverSleep',e.target.value.split(/[,\s]+/).filter(Boolean))});
 M.replaceChildren(H('Settings'),
 el('h2',{},'Memory'),
 pick('sleepAfter','Put background tabs to sleep after','A sleeping tab uses no processor time and gives most of its memory back. It wakes the moment you pick it.',[[15,'15 seconds'],[60,'1 minute'],[300,'5 minutes'],[900,'15 minutes']]),
 pick('discardAfter','Free a background tab completely after','It loads again, at the same place, when you pick it. Tabs playing sound, on a call or with something typed in them are left alone.',[[5,'5 minutes'],[15,'15 minutes'],[30,'30 minutes'],[60,'1 hour'],[180,'3 hours'],[0,'Never']]),
 pick('budgetMb','Start freeing tabs sooner above','Automatic is a fifth of this PC\u2019s memory, up to 2 GB.',[[0,'Automatic'],[500,'500 MB'],[750,'750 MB'],[1000,'1 GB'],[1500,'1.5 GB'],[2000,'2 GB'],[4000,'4 GB']]),
 row('Always keep these sites awake','For chat or music sites that must keep running.',never),
 tick('showMemory','Show memory use in the toolbar'),
 el('h2',{},'Start'),
 tick('restore','Open the tabs from last time','Only the tab in front loads. The others wait until you pick them.'),
 row('Home page','Opened by the home button and Alt+Home.',home),tick('homeButton','Show the home button'),tick('bookmarksBar','Always show the bookmarks bar'),
 row('Default browser','Windows asks you to confirm this in its own settings.',el('button',{onclick:()=>send('default')},'Make default')),
 el('h2',{},'Search and privacy'),
 row(el('label',{for:'se'},'Search engine'),null,el('select',{id:'se',onchange:e=>{set('searchName',eng[e.target.value]);set('search',e.target.value)}},Object.entries(eng).map(([u,n])=>el('option',{value:u,selected:u===S.search},n)))),
 tick('suggest','Suggest searches as I type','What you type in the address bar is sent to Google for suggestions. Never from incognito windows.'),
 pick('tracking','Tracking prevention','Strict blocks the most trackers and saves the most memory, but some sites may not work properly.',[[1,'Basic'],[2,'Balanced'],[3,'Strict']]),
 tick('passwords','Offer to save passwords','They\u2019re stored on this PC, protected by your Windows account.'),
 row('Browsing data',null,el('button',{onclick:()=>location.href='/clear'},'Clear\u2026')),
 el('h2',{},'Appearance'),pick('theme','Theme',null,[[0,'Same as Windows'],[1,'Light'],[2,'Dark']]),
 el('p',{class:'dim'},'Feather '+m.version+' with engine '+(m.engine||'not started')+'. Windows keeps the engine up to date.'))};send('settings.get')},
profiles(){on['profiles']=m=>{const nm=el('input',{type:'text',placeholder:'Name','aria-label':'New profile name',maxlength:40});const add=()=>nm.value.trim()&&send('profiles.add',{name:nm.value.trim()});nm.addEventListener('keydown',e=>e.key==='Enter'&&add());
 M.replaceChildren(H('Profiles'),el('p',{},'Each profile has its own sign-ins, passwords, history, bookmarks and extensions. Use one for work and one for home, or one for each person.'),
 ...m.v.map(p=>row(el('input',{type:'text',value:p.name,maxlength:40,'aria-label':'Profile name',onchange:e=>send('profiles.rename',{id:p.id,name:e.target.value})}),null,el('button',{onclick:()=>send('profiles.open',{id:p.id})},'Open'),el('button',{disabled:m.v.length<2||p.current,title:p.current?'This is the profile you\u2019re using':null,onclick:()=>confirm('Delete '+p.name+'? Its history, bookmarks, passwords and extensions are deleted from this PC.')&&send('profiles.remove',{id:p.id})},'Delete'))),
 el('div',{class:'bar',style:'margin-top:18px'},nm,el('button',{class:'main',onclick:add},'Add profile')),
 el('div',{class:'note'},el('b',{},'Signing in to Google. '),'You sign in on Google\u2019s own page, like on any website, and stay signed in to Gmail, YouTube and the rest. Google keeps Chrome\u2019s own sync (bookmarks, passwords and tabs across devices) for Chrome alone, so use Import from Chrome to bring those over.'))};send('profiles.get')},
memory(){on['memory']=m=>{const c=m.chrome;const st={Empty:'New tab, no memory',Loading:'Loading',Live:'Open',Asleep:'Asleep',Freed:'Freed, no memory'};
 const n=k=>m.tabs.filter(t=>t.state===k).length;
 M.replaceChildren(H('Memory'),el('div',{class:'big'},el('div',{},m.mb+' MB',el('span',{},'Feather, all of it')),c.n?el('div',{},c.mb+' MB',el('span',{},'Google Chrome, running now')):null,el('div',{},String(m.tabs.length),el('span',{},m.tabs.length===1?'tab':'tabs')),el('div',{},String(n('Asleep')+n('Freed')),el('span',{},'asleep or freed'))),
 el('p',{class:'dim'},'This is the private memory that Task Manager also shows. '+(c.n?'':'Open Google Chrome with the same tabs to compare the two here.')),
 el('div',{class:'bar'},el('button',{class:'main',onclick:()=>send('memory.free')},'Free background tabs now')),
 ...m.tabs.map(t=>el('div',{class:'item'},el('div',{class:'ellip',style:'flex:1'},t.title||'New tab',' ',el('span',{class:'dim'},t.host)),el('span',{class:'dim'},(t.front?'In front':st[t.state])+(t.audible?', playing sound':'')+(t.dirty?', has typed text':'')))))};send('memory.get');setInterval(()=>document.visibilityState==='visible'&&send('memory.get'),2500)},
extensions(){let msg=el('p',{role:'status'});on['say']=m=>{msg.textContent=m.t;msg.className=m.bad?'bad':'dim'};on['exts']=m=>M.replaceChildren(H('Extensions'),el('div',{class:'bar'},el('button',{class:'main',onclick:()=>location.href='/import'},'Import from Chrome'),el('button',{onclick:()=>send('open',{url:'https://chromewebstore.google.com/'})},'Chrome Web Store'),el('button',{onclick:()=>send('ext.folder')},'Load unpacked\u2026'),el('button',{onclick:()=>send('ext.file')},'Add a .crx file\u2026'),el('button',{onclick:()=>{msg.textContent='Checking for updates\u2026';send('ext.update')}},'Update all')),msg,
 m.v.length?null:el('p',{},'No extensions yet. Import the ones you have in Chrome, or open the Chrome Web Store: pages there get an \u201cAdd to Feather\u201d button in the address bar.'),
 ...m.v.map(x=>row(el('b',{},x.name),(x.version+'  '+x.description).slice(0,220),el('label',{class:'dim'},'Pin '),el('input',{type:'checkbox','aria-label':'Pin '+x.name,checked:x.pinned,onchange:e=>send('ext.pin',{id:x.id,on:e.target.checked})}),el('label',{class:'dim'},'On '),el('input',{type:'checkbox','aria-label':'Turn on '+x.name,checked:x.enabled,onchange:e=>send('ext.enable',{id:x.id,on:e.target.checked})}),x.options?el('button',{onclick:()=>send('ext.options',{id:x.id})},'Options'):null,el('button',{onclick:()=>confirm('Remove '+x.name+'?')&&send('ext.remove',{id:x.id})},'Remove'))));send('ext.get')},
import(){on['chrome']=m=>{if(!m.v.length){M.replaceChildren(H('Import from Chrome'),el('p',{},'Google Chrome wasn\u2019t found for this Windows user.'));return}
 const parts=m.v.map(p=>{const b=el('input',{type:'checkbox',id:'b'+p.dir,checked:p.bookmarks>0,disabled:!p.bookmarks}),h=el('input',{type:'checkbox',id:'h'+p.dir,checked:p.history,disabled:!p.history});const xs=p.extensions.map(x=>[x,el('input',{type:'checkbox',id:p.dir+x.id,checked:!x.problem&&x.enabled,disabled:!!x.problem})]);
 const go=el('button',{class:'main',onclick:()=>{go.disabled=true;go.textContent='Importing\u2026';send('import.run',{dir:p.dir,bookmarks:b.checked,history:h.checked,extensions:xs.filter(([x,i])=>i.checked).map(([x])=>x.id)})}},'Import');
 return el('section',{},el('h2',{},p.name),row(el('label',{for:'b'+p.dir},'Bookmarks'),p.bookmarks+' saved',b),row(el('label',{for:'h'+p.dir},'History'),null,h),...xs.map(([x,i])=>row(el('label',{for:p.dir+x.id},x.name),x.problem||('Extension, version '+x.version+(x.enabled?'':', turned off in Chrome')),i)),el('p',{},go))});
 M.replaceChildren(H('Import from Chrome'),el('p',{},'Copies from Chrome on this PC into the profile you\u2019re using. Chrome itself isn\u2019t changed.'),...parts,el('div',{class:'note'},'Windows locks Chrome\u2019s saved passwords and sign-ins so that only Chrome can read them. You\u2019ll sign in to each site once here, and Feather can save the password then.'))};
 on['imported']=m=>{const r=m.v,l=[];if('bookmarks'in r)l.push(r.bookmarks<0?'Bookmarks couldn\u2019t be read.':r.bookmarks+' bookmarks added.');if('history'in r)l.push(r.history<0?'History couldn\u2019t be read.':r.history+' history entries added.');for(const e of r.extensions||[])l.push(e.error?e.error:e.name+' added.');
 M.replaceChildren(H('Import from Chrome'),...l.map(t=>el('p',{},t)),el('div',{class:'bar'},el('button',{class:'main',onclick:()=>location.href='/extensions'},'See extensions'),el('button',{onclick:()=>location.reload()},'Import more')))};send('import.scan')},
bookmarks(){let q='';const link=b=>el('div',{class:'item'},el('a',{href:b.url,onclick:e=>{e.preventDefault();send('open',{url:b.url,bg:e.ctrlKey})}},b.title||b.url),el('span',{class:'host'},b.url),el('button',{class:'x','aria-label':'Edit '+b.title,onclick:()=>edit(b)},'Edit'),el('button',{class:'x','aria-label':'Remove '+b.title,onclick:()=>send('bm.remove',{id:b.id})},'Remove'));
 const edit=b=>{const t=el('input',{type:'text',value:b.title,'aria-label':'Name',style:'flex:1'}),u=b.children?null:el('input',{type:'text',value:b.url,'aria-label':'Address',style:'flex:2'});const f=[];const walk=(x,d)=>{if(x.id===b.id||!x.children)return;f.push(el('option',{value:x.id,selected:(x.children||[]).some(k=>k.id===b.id)},'\u00a0\u00a0'.repeat(d)+x.title));x.children.forEach(k=>walk(k,d+1))};walk(D.bar,0);walk(D.other,0);const s=el('select',{'aria-label':'Folder'},f);
 const d=el('div',{class:'note bar'},t,u,s,el('button',{class:'main',onclick:()=>send('bm.edit',{id:b.id,title:t.value,url:u?u.value:'',to:+s.value})},'Save'),el('button',{onclick:show},'Cancel'));document.querySelector('[data-id="'+b.id+'"]').replaceWith(d);t.focus()};
 const node=b=>{const w=el('div',{'data-id':b.id});if(b.children)w.append(el('div',{class:'item'},el('b',{},b.title),el('span',{class:'host'}),b.id>2?el('button',{class:'x',onclick:()=>edit(b)},'Rename'):null,b.id>2?el('button',{class:'x',onclick:()=>(!b.children.length||confirm('Remove this folder and everything in it?'))&&send('bm.remove',{id:b.id})},'Remove'):null,el('button',{class:'x',onclick:()=>{const n=prompt('Folder name','New folder');if(n)send('bm.folder',{to:b.id,title:n})}},'Add folder')),el('div',{class:'kids'},b.children.map(node)));else w.append(link(b));return w};
 let D;const list=el('div');const show=()=>{if(!q){list.replaceChildren(node(D.bar),node(D.other));return}const r=[];const walk=b=>{if(b.children)b.children.forEach(walk);else if((b.title+' '+b.url).toLowerCase().includes(q))r.push(el('div',{'data-id':b.id},link(b)))};walk(D.bar);walk(D.other);list.replaceChildren(...(r.length?r:[el('p',{class:'dim'},'Nothing found.')]))};
 on['bm']=m=>{D=m.v;show()};M.replaceChildren(H('Bookmarks'),el('input',{type:'search',placeholder:'Search bookmarks','aria-label':'Search bookmarks',oninput:e=>{q=e.target.value.toLowerCase();show()}}),list);send('bm.get')},
history(){let q='',n=0,day='';const list=el('div'),more=el('button',{hidden:true,onclick:()=>ask()},'Show more');const ask=()=>send('history.get',{q,from:n});
 on['history']=m=>{if(m.q!==q)return;if(!m.from){list.replaceChildren();n=0;day=''}for(const v of m.v){const d=new Date(v.t*1000),k=d.toLocaleDateString(undefined,{weekday:'long',day:'numeric',month:'long',year:'numeric'});if(k!==day){day=k;list.append(el('div',{class:'day'},k))}const i=el('div',{class:'item'},el('time',{},d.toLocaleTimeString(undefined,{hour:'2-digit',minute:'2-digit'})),el('a',{href:v.url,onclick:e=>{e.preventDefault();send('open',{url:v.url,bg:e.ctrlKey})}},v.title||v.url),el('span',{class:'host'},v.host),el('button',{class:'x','aria-label':'Remove from history',onclick:()=>{send('history.remove',{url:v.url});i.remove()}},'Remove'));list.append(i)}n+=m.v.length;more.hidden=!m.more;if(!n)list.replaceChildren(el('p',{class:'dim'},q?'Nothing found.':'Pages you visit appear here.'))};
 M.replaceChildren(H('History'),el('input',{type:'search',placeholder:'Search history','aria-label':'Search history',oninput:e=>{q=e.target.value.trim();n=0;ask()}}),el('div',{class:'bar'},el('button',{onclick:()=>location.href='/clear'},'Clear browsing data\u2026')),list,more);ask()},
clear(){const kinds=[['history','Browsing and download history',1],['cookies','Cookies and site data','You\u2019ll be signed out of most sites'],['cache','Cached images and files',1],['passwords','Saved passwords',0],['autofill','Autofill form data',0]];const range=el('select',{'aria-label':'Time range'},[[3600,'Last hour'],[86400,'Last 24 hours'],[604800,'Last 7 days'],[2419200,'Last 4 weeks'],[0,'All time']].map(([v,t])=>el('option',{value:v},t)));
 const box=kinds.map(([k,t,d])=>[k,el('input',{type:'checkbox',id:k,checked:!!d}),t,typeof d==='string'?d:null]);const st=el('p',{role:'status'});on['cleared']=()=>{st.textContent='Done.';go.disabled=false};const go=el('button',{class:'main',onclick:()=>{go.disabled=true;st.textContent='Clearing\u2026';send('clear',{since:+range.value,kinds:box.filter(b=>b[1].checked).map(b=>b[0])})}},'Clear data');
 M.replaceChildren(H('Clear browsing data'),row('Time range',null,range),...box.map(([k,i,t,d])=>row(el('label',{for:k},t),d,i)),el('p',{},go),st)},
help(){const K=[['Tabs and windows',[['Ctrl+T','New tab'],['Ctrl+N','New window'],['Ctrl+Shift+N','New incognito window'],['Ctrl+Shift+T','Reopen the last closed tab or window'],['Ctrl+W or Ctrl+F4','Close the tab'],['Ctrl+Shift+W','Close the window'],['Ctrl+Tab or Ctrl+PgDn','Next tab'],['Ctrl+Shift+Tab or Ctrl+PgUp','Previous tab'],['Ctrl+1 to Ctrl+8','Go to that tab'],['Ctrl+9','Last tab'],['Ctrl+Shift+PgUp or PgDn','Move the tab left or right']]],
 ['Address bar',[['Ctrl+L, Alt+D or F6','Go to the address bar'],['Ctrl+K or Ctrl+E','Search'],['Ctrl+Enter','Add www. and .com'],['Alt+Enter','Open in a new tab'],['Shift+Enter','Open in a new window'],['Shift+Delete','Forget the picked suggestion']]],
 ['Pages',[['Alt+Left or Right','Back or forward'],['Ctrl+R or F5','Reload'],['Ctrl+Shift+R or Shift+F5','Reload everything, without the cache'],['Esc','Stop loading'],['Alt+Home','Home page'],['Ctrl+F, F3 or Ctrl+G','Find in the page'],['Ctrl+P','Print'],['Ctrl+S','Save the page'],['Ctrl+O','Open a file'],['Ctrl+Plus, Minus or 0','Zoom in, out or back'],['F11','Full screen'],['F7','Move through text with a cursor'],['Ctrl+click or middle-click','Open a link in a background tab'],['Shift+click','Open a link in a new window']]],
 ['Browser',[['Ctrl+D','Bookmark the page'],['Ctrl+Shift+D','Bookmark all tabs'],['Ctrl+Shift+B','Show or hide the bookmarks bar'],['Ctrl+Shift+O','Bookmark manager'],['Ctrl+H','History'],['Ctrl+J','Downloads'],['Ctrl+Shift+Delete','Clear browsing data'],['Ctrl+Shift+M','Switch profile'],['Shift+Esc','Task manager'],['F12 or Ctrl+Shift+I','Developer tools'],['Ctrl+Shift+J','Developer tools'],['Ctrl+U','Page source'],['Alt+F, Alt+E or F10','Menu']]]];
 M.replaceChildren(H('Help and shortcuts'),el('p',{},'The shortcuts are the same as Chrome\u2019s on Windows.'),...K.flatMap(([t,r])=>[el('h2',{},t),el('table',{},el('tbody',{},r.map(([k,d])=>el('tr',{},el('td',{},el('kbd',{},k)),el('td',{},d)))))]))}
};(pages[P]||pages.settings)();
</script></body></html>)HTML";

std::string PageFor(const std::wstring& url, std::wstring& type) {
  std::wstring h = UrlHost(url);
  type = L"text/html; charset=utf-8";
  for (auto k : {L"settings", L"profiles", L"memory", L"extensions", L"import", L"bookmarks", L"history", L"clear", L"help"})
    if (h == k) return kPage;
  type = L"text/plain";
  return "";
}

void OpenOwn(Window* w, const std::wstring& name) {
  std::wstring url = L"feather://" + name;
  if (w->incognito) {  // the browser's own pages belong to the ordinary window
    Window* o = nullptr;
    for (auto& x : g.windows) if (!x->incognito && !x->popup && x->profile == w->profile) o = x.get();
    w = o ? o : NewWindow(w->profile, false);
    SetForegroundWindow(w->hwnd);
  }
  for (auto& t : w->tabs) if (Starts(t->url, url)) { Activate(w, t.get()); return; }
  if (w->active && w->active->state == TabState::Empty) Go(w->active, url, false);
  else NewTab(w, url, true);
}

// ---------------------------------------------------------------- orders from our pages

static void Reply(int tab, const Json& j) {
  Tab* t = TabById(tab);
  if (t && t->web && IsOwnPage(t->url)) t->web->PostWebMessageAsJson(j.Dump().c_str());
}
static Json Msg(const wchar_t* c) { Json j = Json::Obj(); j.Set(L"c", c); return j; }
static void Say(int tab, const std::wstring& text, bool bad) { Json j = Msg(L"say"); j.Set(L"t", text); j.Set(L"bad", bad); Reply(tab, j); }
static void AllWindows() { for (auto& w : g.windows) { w->Layout(); w->Redraw(true); } }

static void SendSettings(int tab) {
  Json j = Msg(L"settings");
  j.Set(L"v", g.set.ToJson());
  j.Set(L"version", APP_VERSION);
  j.Set(L"engine", g.engineVersion);
  Reply(tab, j);
}
static void SendProfiles(int tab, Profile* me) {
  Json j = Msg(L"profiles"), a = Json::Arr();
  for (auto& p : g.profiles) {
    Json k = Json::Obj();
    k.Set(L"id", p->id);
    k.Set(L"name", p->name);
    k.Set(L"current", p.get() == me);
    a.Push(k);
  }
  j.Set(L"v", a);
  Reply(tab, j);
}
static void SendExts(int tab, Profile* p) {
  Json j = Msg(L"exts"), a = Json::Arr();
  for (auto& e : p->exts) {
    Json k = Json::Obj();
    k.Set(L"id", e.id);
    k.Set(L"name", e.name);
    k.Set(L"version", e.version);
    k.Set(L"description", e.description);
    k.Set(L"enabled", e.enabled);
    k.Set(L"pinned", e.pinned);
    k.Set(L"options", !e.options.empty());
    a.Push(k);
  }
  j.Set(L"v", a);
  Reply(tab, j);
}
static void SendMemory(int tab) {
  Json j = Msg(L"memory"), a = Json::Arr(), c = Json::Obj();
  int n = 0;
  g.memoryMb = MeasureMb();
  size_t mb = ChromeMb(&n);
  c.Set(L"n", n);
  c.Set(L"mb", mb);
  j.Set(L"mb", g.memoryMb);
  j.Set(L"chrome", c);
  static const wchar_t* st[] = {L"Empty", L"Loading", L"Live", L"Asleep", L"Freed"};
  for (auto& w : g.windows) for (auto& t : w->tabs) {
    if (w->incognito) continue;  // not listed in an ordinary window
    Json k = Json::Obj();
    k.Set(L"title", t->title.empty() ? PrettyUrl(t->url) : t->title);
    k.Set(L"host", UrlHost(t->url));
    k.Set(L"state", st[(int)t->state]);
    k.Set(L"front", w->active == t.get());
    k.Set(L"audible", t->audible);
    k.Set(L"dirty", t->checked && t->dirty);
    a.Push(k);
  }
  j.Set(L"tabs", a);
  Reply(tab, j);
}
static void SendHistory(int tab, Profile* p, const std::wstring& q, int from) {
  Json j = Msg(L"history"), a = Json::Arr();
  std::vector<const Visit*> v;
  if (q.empty()) for (auto& x : p->history.All()) v.push_back(&x);
  else v = p->history.Search(q, 2000);
  std::sort(v.begin(), v.end(), [](auto* a, auto* b) { return a->last > b->last; });
  const int page = 150;
  for (int i = from; i < (int)v.size() && i < from + page; ++i) {
    Json k = Json::Obj();
    k.Set(L"url", v[i]->url);
    k.Set(L"title", v[i]->title);
    k.Set(L"host", UrlHost(v[i]->url));
    k.Set(L"t", v[i]->last);
    a.Push(k);
  }
  j.Set(L"q", q);
  j.Set(L"from", from);
  j.Set(L"more", (int)v.size() > from + page);
  j.Set(L"v", a);
  Reply(tab, j);
}
static void SendBookmarks(int tab, Profile* p) { Json j = Msg(L"bm"); j.Set(L"v", p->bookmarks.ToJson()); Reply(tab, j); }

static void Clear(int tab, Profile* p, const Json& m) {
  int since = m[L"since"].Int(3600), kinds = 0;
  double from = since ? Now() - since : 0;
  for (auto& k : m[L"kinds"].a) {
    std::wstring s = k.Str();
    if (s == L"history") {
      p->history.Clear(from);
      g.closed.erase(std::remove_if(g.closed.begin(), g.closed.end(), [&](const ClosedTab& c) { return c.profile == p->id; }), g.closed.end());
      kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_BROWSING_HISTORY | COREWEBVIEW2_BROWSING_DATA_KINDS_DOWNLOAD_HISTORY;
      if (!since) { RemoveTree(Join(p->dir, L"Icons")); for (auto& i : p->icons) if (i.second) DeleteObject(i.second); p->icons.clear(); }
    }
    if (s == L"cookies") kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_ALL_SITE;
    if (s == L"cache") kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_DISK_CACHE;
    if (s == L"passwords") kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_PASSWORD_AUTOSAVE;
    if (s == L"autofill") kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_GENERAL_AUTOFILL;
  }
  if (!kinds) { Reply(tab, Msg(L"cleared")); return; }
  WithProfile(p, [=](ICoreWebView2Profile* e) {
    auto done = Cb<ICoreWebView2ClearBrowsingDataCompletedHandler>([tab](HRESULT) { Reply(tab, Msg(L"cleared")); });
    ComPtr<ICoreWebView2Profile2> p2;
    HRESULT hr = E_FAIL;
    if (e && SUCCEEDED(e->QueryInterface(IID_PPV_ARGS(&p2))))
      hr = since ? p2->ClearBrowsingDataInTimeRange((COREWEBVIEW2_BROWSING_DATA_KINDS)kinds, from, Now() + 60, done.Get())
                 : p2->ClearBrowsingData((COREWEBVIEW2_BROWSING_DATA_KINDS)kinds, done.Get());
    if (FAILED(hr)) Reply(tab, Msg(L"cleared"));
  });
  AllWindows();
}

static std::wstring PickFolder(HWND w) {
  ComPtr<IFileOpenDialog> d;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return L"";
  d->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
  d->SetTitle(L"Pick the folder that has the extension's manifest.json");
  ComPtr<IShellItem> i;
  LPWSTR s = nullptr;
  if (FAILED(d->Show(w)) || FAILED(d->GetResult(&i)) || FAILED(i->GetDisplayName(SIGDN_FILESYSPATH, &s))) return L"";
  return Take(s);
}

void PageMessage(Tab* t, const Json& m) {
  if (!IsOwnPage(t->url)) return;
  const std::wstring c = m[L"c"].Str();
  const int id = t->id;
  Window* w = t->win;
  Profile* p = w->profile;
  const std::wstring pid = p->id;
  auto after = [id, pid](std::wstring err, std::wstring name) {
    if (Profile* p = FindProfile(pid)) SendExts(id, p);
    Say(id, err.empty() ? name + L" was added." : err, !err.empty());
  };
  if (c == L"settings.get") SendSettings(id);
  else if (c == L"settings.set") {
    const int theme = g.set.theme, track = g.set.tracking;
    Json v = m[L"v"];
    if (Json* h = v.Find(L"home")) if (!Trim(h->s).empty()) { std::wstring u = FixUrl(h->s); if (!u.empty()) h->s = u; }
    g.set.FromJson(v);
    g.set.Save();
    if (theme != g.set.theme || track != g.set.tracking) ApplyProfileSettings();
    for (auto& x : g.windows) {
      x->Colors();
      for (auto& k : x->tabs) {
        ComPtr<ICoreWebView2Settings> s;
        ComPtr<ICoreWebView2Settings4> s4;
        if (k->web && SUCCEEDED(k->web->get_Settings(&s)) && SUCCEEDED(s.As(&s4))) s4->put_IsPasswordAutosaveEnabled(g.set.passwords && !x->incognito);
      }
    }
    AllWindows();
  }
  else if (c == L"default") ShellExecuteW(w->hwnd, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
  else if (c == L"open") {
    std::wstring u = m[L"url"].Str(), s = UrlScheme(u);
    if (s == L"http" || s == L"https" || s == L"file") NewTab(w, u, !m[L"bg"].Truth(), -1, t);
  }
  else if (c == L"profiles.get") SendProfiles(id, p);
  else if (c == L"profiles.add") {
    std::wstring n = Trim(m[L"name"].Str()).substr(0, 40);
    if (n.empty() || g.profiles.size() >= 30) return;
    int k = 1;
    while (FindProfile(Fmt(L"Profile%d", k)) || IsDir(Join(Join(g.dataDir, L"Profiles"), Fmt(L"Profile%d", k)))) ++k;
    Profile* q = AddProfile(Fmt(L"Profile%d", k), n, (int)g.profiles.size());
    SaveProfiles();
    SendProfiles(id, p);
    NewTab(NewWindow(q, false), L"", true);
  }
  else if (c == L"profiles.rename") { Profile* q = FindProfile(m[L"id"].Str()); std::wstring n = Trim(m[L"name"].Str()).substr(0, 40); if (q && !n.empty()) { q->name = n; SaveProfiles(); AllWindows(); } SendProfiles(id, p); }
  else if (c == L"profiles.open") {
    if (Profile* q = FindProfile(m[L"id"].Str())) {
      for (auto& x : g.windows) if (x->profile == q && !x->incognito && !x->popup) { SetForegroundWindow(x->hwnd); return; }
      NewTab(NewWindow(q, false), L"", true);
    }
  }
  else if (c == L"profiles.remove") {
    Profile* q = FindProfile(m[L"id"].Str());
    if (!q || q == p || g.profiles.size() < 2) return;
    std::vector<HWND> hs;
    for (auto& x : g.windows) if (x->profile == q) hs.push_back(x->hwnd);
    for (HWND h : hs) DestroyWindow(h);
    std::wstring gone = Join(Join(Join(g.dataDir, L"Engine"), L"EBWebView"), q->id);
    WithProfile(q, [gone](ICoreWebView2Profile* e) {  // the engine deletes its own folder for the profile
      ComPtr<ICoreWebView2Profile8> p8;
      if (!e || FAILED(e->QueryInterface(IID_PPV_ARGS(&p8))) || FAILED(p8->Delete())) RemoveTree(gone);
    });
    RemoveTree(q->dir);
    g.closed.erase(std::remove_if(g.closed.begin(), g.closed.end(), [&](const ClosedTab& k) { return k.profile == q->id; }), g.closed.end());
    for (size_t i = 0; i < g.profiles.size(); ++i) if (g.profiles[i].get() == q) { g.profiles.erase(g.profiles.begin() + i); break; }
    SaveProfiles();
    SendProfiles(id, p);
  }
  else if (c == L"memory.get") SendMemory(id);
  else if (c == L"memory.free") { for (auto& x : g.windows) for (auto& k : x->tabs) if (k->web && k.get() != x->active) FreeTab(k.get()); }
  else if (c == L"history.get") SendHistory(id, p, m[L"q"].Str(), std::max(0, m[L"from"].Int()));
  else if (c == L"history.remove") p->history.Remove(m[L"url"].Str());
  else if (c == L"clear") Clear(id, p, m);
  else if (c == L"bm.get") SendBookmarks(id, p);
  else if (c == L"bm.remove") { if (m[L"id"].Int() > 2) { p->bookmarks.Remove(m[L"id"].Int()); p->bookmarks.Save(); } SendBookmarks(id, p); AllWindows(); }
  else if (c == L"bm.folder") {
    if (Bookmark* to = p->bookmarks.Find(m[L"to"].Int()); to && to->folder) { Bookmark f; f.folder = true; f.id = p->bookmarks.NewId(); f.title = m[L"title"].Str(); to->kids.push_back(f); p->bookmarks.Save(); }
    SendBookmarks(id, p);
    AllWindows();
  }
  else if (c == L"bm.edit") {
    const int bid = m[L"id"].Int(), to = m[L"to"].Int();
    Bookmark* b = bid > 2 ? p->bookmarks.Find(bid) : nullptr;
    if (b) {
      b->title = Trim(m[L"title"].Str());
      std::wstring u = FixUrl(m[L"url"].Str());
      if (!b->folder && !u.empty()) b->url = u;
      bool inside = false;  // a folder can't go into itself
      std::function<void(const Bookmark&)> walk = [&](const Bookmark& k) { inside = inside || k.id == to; for (auto& x : k.kids) walk(x); };
      walk(*b);
      Bookmark* dest = p->bookmarks.Find(to);
      bool there = false;
      if (dest) for (auto& k : dest->kids) there = there || k.id == bid;
      if (dest && dest->folder && !inside && !there) { Bookmark mv; p->bookmarks.Remove(bid, &mv); p->bookmarks.Find(to)->kids.push_back(std::move(mv)); }
      p->bookmarks.Save();
    }
    SendBookmarks(id, p);
    AllWindows();
  }
  else if (c == L"ext.get") SendExts(id, p);
  else if (c == L"ext.enable") { EnableExtension(p, m[L"id"].Str(), m[L"on"].Truth()); SendExts(id, p); }
  else if (c == L"ext.pin") { if (ExtInfo* e = p->Ext(m[L"id"].Str())) { e->pinned = m[L"on"].Truth(); p->SaveExts(); AllWindows(); } }
  else if (c == L"ext.remove") { RemoveExtension(p, m[L"id"].Str()); SendExts(id, p); }
  else if (c == L"ext.options") { if (ExtInfo* e = p->Ext(m[L"id"].Str())) NewTab(w, L"chrome-extension://" + e->id + L"/" + e->options, true, -1, t); }
  else if (c == L"ext.folder") { std::wstring d = PickFolder(w->hwnd); if (!d.empty() && FindProfile(pid)) { Say(id, L"Adding\x2026", false); InstallFolder(p, d, false, after); } }
  else if (c == L"ext.file") {
    wchar_t f[2048] = {};
    OPENFILENAMEW o = {};
    o.lStructSize = sizeof o;
    o.hwndOwner = w->hwnd;
    o.lpstrFile = f;
    o.nMaxFile = 2048;
    o.lpstrFilter = L"Chrome extensions (*.crx)\0*.crx\0";
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    std::string data;
    if (GetOpenFileNameW(&o)) {
      if (ReadAll(f, data)) { Say(id, L"Adding\x2026", false); InstallCrx(p, data, "", false, after); }
      else Say(id, L"That file can't be read.", true);
    }
  }
  else if (c == L"ext.update") UpdateExtensions(p, [id, pid](int n, std::wstring err) {
      if (Profile* p = FindProfile(pid)) SendExts(id, p);
      Say(id, !err.empty() ? err : n ? Fmt(L"%d updated.", n) : L"Everything is up to date.", !err.empty());
    });
  else if (c == L"import.scan") { Background([id] { Json v = ScanChrome(); Post([id, v] { Json j = Msg(L"chrome"); j.Set(L"v", v); Reply(id, j); }); }); }
  else if (c == L"import.run") ImportChrome(p, m, [id](Json r) { Json j = Msg(L"imported"); j.Set(L"v", r); Reply(id, j); });
}
