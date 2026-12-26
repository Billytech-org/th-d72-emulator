// face.js -- the default TH-D72 face: an original vector drawing of the radio's front (no maker logo). Our own code.
// Colours come from CSS variables (see style.css, .theme-*), so a theme recolours body, keys, legends, LCD and lamp.
// D72Face.mount(parent, {key(name,down), dial(steps), volume(delta)}) -> {lcd(bits120x48), stat({lamp,a,b,tx,off})}
const D72Face=(()=>{
const SVG=`<svg id="radio" viewBox="110 -330 1290 2690" role="group" aria-label="TH-D72 front panel">
<defs>
<linearGradient id="body" x1="0" x2="1"><stop offset="0" style="stop-color:var(--body-edge)"/><stop offset=".06" style="stop-color:var(--body-hi)"/><stop offset=".16" style="stop-color:var(--body-mid)"/><stop offset=".5" style="stop-color:var(--body)"/><stop offset=".84" style="stop-color:var(--body-mid)"/><stop offset=".94" style="stop-color:var(--body-hi)"/><stop offset="1" style="stop-color:var(--body-edge)"/></linearGradient>
<linearGradient id="topl" y1="0" y2="1" x2="0"><stop offset="0" stop-color="#fff" stop-opacity=".22"/><stop offset="1" stop-color="#fff" stop-opacity="0"/></linearGradient>
<linearGradient id="face" y1="0" y2="1" x2="0"><stop offset="0" style="stop-color:var(--face-hi)"/><stop offset=".12" style="stop-color:var(--face)"/><stop offset="1" style="stop-color:var(--face)"/></linearGradient>
<linearGradient id="gloss" y1="0" y2="1" x2="0"><stop offset="0" stop-color="#2d3032"/><stop offset=".05" stop-color="#0b0c0d"/><stop offset="1" stop-color="#050506"/></linearGradient>
<linearGradient id="chrome" y1="0" y2="1" x2="0"><stop offset="0" stop-color="#fff"/><stop offset=".5" stop-color="#c9cfd2"/><stop offset="1" stop-color="#7d868b"/></linearGradient>
<linearGradient id="cap" y1="0" y2="1" x2="0"><stop offset="0" style="stop-color:var(--key-hi)"/><stop offset=".2" style="stop-color:var(--key)"/><stop offset="1" style="stop-color:var(--key-lo)"/></linearGradient>
<linearGradient id="ant" x1="0" x2="1"><stop offset="0" stop-color="#0b0c0d"/><stop offset=".3" stop-color="#474c50"/><stop offset=".55" stop-color="#24282a"/><stop offset="1" stop-color="#08090a"/></linearGradient>
<radialGradient id="pad" cx=".42" cy=".3" r=".8"><stop offset="0" stop-color="#3a3e41"/><stop offset=".45" stop-color="#121415"/><stop offset="1" stop-color="#020303"/></radialGradient>
<radialGradient id="amber" cx=".5" cy=".45" r=".75"><stop offset="0" style="stop-color:var(--lcd-lit-hi)"/><stop offset=".7" style="stop-color:var(--lcd-lit)"/><stop offset="1" style="stop-color:var(--lcd-lit-lo)"/></radialGradient>
<filter id="grain"><feTurbulence type="fractalNoise" baseFrequency=".9" numOctaves="2" seed="4"/><feColorMatrix values="0 0 0 0 1 0 0 0 0 1 0 0 0 0 1 0 0 0 .5 -.18"/><feComposite in2="SourceGraphic" operator="in"/></filter>
<filter id="soft"><feGaussianBlur stdDeviation="26"/></filter>
<pattern id="rib" width="17" height="10" patternUnits="userSpaceOnUse"><rect width="17" height="10" fill="#1a1c1e"/><rect width="6" height="10" fill="#3d4245"/></pattern>
</defs>
<!-- antenna, knob -->
<path d="M306-330h244v440H290z" fill="url(#ant)"/><path d="M290 96h274v36H290z" fill="#0d0e0f"/>
<g id="knob" class="hit" tabindex="0" role="slider" aria-label="Tuning knob" aria-valuenow="0"><title>Tuning knob: scroll, or drag up and down</title><path d="M1000-262q6-34 95-34t95 34l12 180h-214z" fill="#232628"/><rect id="ribs" x="990" y="-236" width="210" height="150" rx="10" fill="url(#rib)"/><path d="M1000-262q6-34 95-34t95 34l2 28h-194z" fill="#34393c"/><path d="M990-236h210v150H990z" fill="url(#ant)" opacity=".45"/></g>
<g id="volk" class="hit"><title>Volume: scroll here, or use the slider</title><rect x="966" y="-86" width="258" height="104" rx="14" fill="url(#rib)"/><rect x="966" y="-86" width="258" height="104" rx="14" fill="url(#ant)" opacity=".5"/><path d="M982 18h226v130H982z" fill="#101213"/></g>
<!-- body -->
<path id="shell" d="M250 126Q420 108 560 112L640 66Q767 34 894 66L974 100Q1130 104 1284 126Q1338 146 1342 206L1360 480L1372 1000L1360 1500L1336 2280Q1330 2336 1270 2342Q767 2362 264 2342Q204 2336 198 2280L174 1500L162 1000L174 480L192 206Q196 146 250 126z" fill="url(#body)" stroke="#0a0b0c" stroke-width="5"/>
<use href="#shell" filter="url(#grain)" opacity=".10"/><path d="M250 128Q420 110 560 114L640 68Q767 36 894 68L974 102Q1130 106 1284 128Q1300 134 1310 150Q767 96 224 150Q234 134 250 128z" fill="url(#topl)"/>
<!-- side keys -->
<g class="key" data-k="PTT" tabindex="0" role="button" aria-label="PTT"><title>PTT (hold)</title><rect x="120" y="490" width="130" height="550" opacity="0"/><path class="cap" d="M178 500h-22q-20 6-20 46v436q0 40 22 46h20l-8-60V560z" style="fill:var(--key-side)" stroke="#000" stroke-width="3"/><path d="M147 600v330" stroke="#4b5356" stroke-width="8" stroke-dasharray="8 26" stroke-linecap="round"/></g>
<g class="key" data-k="LAMP" tabindex="0" role="button" aria-label="LAMP"><title>LAMP</title><rect x="120" y="1130" width="130" height="190" opacity="0"/><path class="cap" d="M168 1146h-10q-18 4-18 30v104q0 28 18 32h14z" style="fill:var(--key-side)" stroke="#000" stroke-width="3"/></g>
<g class="key" data-k="MONI" tabindex="0" role="button" aria-label="MONI"><title>MONI</title><rect x="120" y="1345" width="130" height="190" opacity="0"/><path class="cap" d="M174 1362h-10q-18 4-18 30v98q0 28 18 32h16z" style="fill:var(--key-side)" stroke="#000" stroke-width="3"/></g>
<text x="767" y="118" class="g" style="font-size:44px;letter-spacing:22px;fill:#171a1b;stroke:#4d5558;stroke-width:1.2">GPS</text>
<g><ellipse cx="424" cy="140" rx="26" ry="13" fill="#0c0d0e"/><ellipse id="ledA" class="led" cx="424" cy="138" rx="19" ry="8"/><ellipse cx="540" cy="134" rx="26" ry="13" fill="#0c0d0e"/><ellipse id="ledB" class="led" cx="540" cy="132" rx="19" ry="8"/><text x="400" y="182" class="g" style="font-size:25px;fill:#15181a">A</text><text x="512" y="176" class="g" style="font-size:25px;fill:#15181a">B</text></g>
<path d="M306 292Q312 268 342 264Q767 214 1192 264Q1222 268 1228 292L1240 1000L1236 2230Q1232 2282 1180 2288Q767 2306 354 2288Q302 2282 298 2230L294 1000z" fill="url(#face)" stroke="#0b0c0d" stroke-width="4"/>
<!-- display window -->
<path d="M312 300Q316 278 346 274Q767 226 1188 274Q1218 278 1222 300L1232 996Q767 1086 302 996z" fill="url(#gloss)" stroke="#444b4e" stroke-width="3"/>

<path d="M374 418h786q8 0 8 10l-12 494Q767 992 378 922L366 428q0-10 8-10z" fill="#17191b"/>
<rect id="glow" x="392" y="478" width="750" height="340" rx="16" style="fill:var(--lamp)" filter="url(#soft)"/>
<rect id="glass" x="400" y="486" width="734" height="324" rx="7"/><path d="M400 493q0-7 7-7h720q7 0 7 7v5H400z" fill="#000" opacity=".28"/>
<g transform="translate(424 509) scale(5.717 5.79)"><path id="inkS" transform="translate(.35 .45)"/><path id="ink"/></g>
<path d="M400 486h460L560 810H400z" fill="#fff" opacity=".045" pointer-events="none"/>
<g><rect x="319" y="632" width="33" height="33" rx="6" fill="#c3cad3"/><text x="335.500" y="658" class="t" style="font-size:27px">A</text><rect x="319" y="716" width="33" height="33" rx="6" fill="#c3cad3"/><text x="335.500" y="742" class="t" style="font-size:27px">B</text></g>
<text x="767" y="906" class="g" style="font-size:62px;fill:#d6dbe0;font-weight:900" textLength="214" lengthAdjust="spacingAndGlyphs">DATA</text><text x="767" y="934" class="g" style="font-size:22px;fill:#c3cad3" textLength="226" lengthAdjust="spacingAndGlyphs">AX.25 PROTOCOL</text>
<path id="arc" d="M368 980Q767 1050 1166 980" fill="none"/><text class="g" style="font-size:30px;fill:#c3cad3;text-anchor:middle"><textPath href="#arc" startOffset="50%" textLength="760">FM DUAL BANDER with TNC</textPath></text>
<path d="M300 986Q767 1078 1234 986L1233 1010Q767 1110 301 1010z" fill="url(#chrome)" stroke="#2b2f31" stroke-width="2"/>
<!-- power, pad, grille -->
<g class="key" data-k="PWR" tabindex="0" role="button" aria-label="Power"><title>Power (hold 1.5 seconds)</title><rect class="cap" x="346" y="1108" width="134" height="94" rx="24" fill="url(#cap)" stroke="#000" stroke-width="5"/><path d="M400 1142a19 19 0 1 0 25 0M412.500 1130v24" fill="none" stroke="#e6ebef" stroke-width="6.500" stroke-linecap="round"/></g>
<text x="382" y="1259" class="g" style="font-size:29px;fill:#b8c1c9">ESC ◄</text><text x="528" y="1259" class="g" style="font-size:29px;fill:#b8c1c9">► OK</text>
<circle cx="464" cy="1443" r="174" fill="#08090a"/><circle cx="464" cy="1443" r="164" fill="url(#pad)" stroke="#4e5559" stroke-width="6"/><circle cx="464" cy="1443" r="122" fill="#050606" opacity=".75"/>
<g id="padk"></g><g id="holes"></g>
<g id="keys"></g>
<text x="767" y="2262" class="g" style="font-size:32px;fill:#aab4bb">TH-D72</text>
</svg>`;
function mount(parent,cb){
  parent.insertAdjacentHTML('beforeend',SVG); const root=parent.querySelector('#radio'), q=i=>root.querySelector('#'+i);
  const NS='http://www.w3.org/2000/svg',el=(n,a,p,t)=>{const e=document.createElementNS(NS,n);for(const k in a)e.setAttribute(k,a[k]);if(t!=null)e.textContent=t;p&&p.append(e);return e};
  // keypad: x, y, legend, key, left label, label above ('!' = teal F-function), right label
const X=[437,652,869,1097],Y=[1739,1876,2013,2150];
const KEYS=[[X[0],Y[0],'MARK','1','1','!GPS'],[X[1],Y[0],'TNC','2','2','ABC'],[X[2],Y[0],'POS','3','3','DEF'],[X[3],Y[0],'','F','','⚿','A'],
[X[0],Y[1],'MSG','4','4','GHI'],[X[1],Y[1],'LIST','5','5','JKL'],[X[2],Y[1],'BCON','6','6','MNO'],[X[3],Y[1],'VFO','VFO','','!M►V','B'],
[X[0],Y[2],'REV','7','7','PQRS'],[X[1],Y[2],'TONE','8','8','TUV'],[X[2],Y[2],'PF','9','9','WXYZ'],[X[3],Y[2],'MR','MR','','!M.IN','C'],
[X[0],Y[3],'MHz','MHZ','✱','!SHIFT'],[X[1],Y[3],'DUAL','0','0','!DUP'],[X[2],Y[3],'ENT','ENT','#','!STEP'],[X[3],Y[3],'CALL','CALL','','!C.IN','D'],
[768,1600,'A/B','AB','','!BAND'],[1097,1600,'MENU','MENU','','!LOW']];
for(const[x,y,t,k,l,up,rt]of KEYS){const g=el('g',{class:'key','data-k':k,tabindex:0,role:'button','aria-label':t||'F'},q('keys')),W=k=='AB'||k=='MENU'?172:150;
el('rect',{x:x-W/2-5,y:y-49,width:W+10,height:100,rx:42,fill:'#070808'},g);el('rect',{class:'cap',x:x-W/2,y:y-45,width:W,height:88,rx:38,fill:'url(#cap)',stroke:'#2d3235','stroke-width':2.5},g);
if(k=='F')el('circle',{cx:x,cy:y,r:17,style:'fill:var(--fkey)'},g);else el('text',{x,y:y+13,class:'w',style:'font-size:37px'},g,t);
if(l)el('text',{x:x-W/2-24,y:y+7,class:'g',style:'font-size:42px;font-weight:400'},q('keys'),l);if(rt)el('text',{x:x+W/2+24,y:y+10,class:'g',style:'font-size:34px;font-weight:400'},q('keys'),rt);
if(up&&up[0]=='!'){el('rect',{x:x-60,y:y-91,width:120,height:37,rx:5,style:'fill:var(--fkey)'},q('keys'));el('text',{x,y:y-62,class:'t',style:'font-size:29px;font-weight:400'},q('keys'),up.slice(1))}else if(up)el('text',{x,y:y-60,class:'g',style:'font-size:33px;font-weight:400'},q('keys'),up);
if(k=='1')el('text',{x:x-91,y:y-60,class:'g',style:'font-size:36px;font-weight:400'},q('keys'),'@')}
el('text',{x:900,y:1610,class:'g',style:'font-size:31px;fill:#a9b4bc'},q('keys'),'-CLR');
for(const[k,a]of[['UP',0],['OK',90],['DOWN',180],['ESC',270]]){const g=el('g',{class:'key','data-k':k,tabindex:0,role:'button','aria-label':k},q('padk'));el('title',{},g,k);
el('path',{d:'M464 1443L348 1327A164 164 0 0 1 580 1327z',transform:`rotate(${a} 464 1443)`,fill:'#fff',opacity:0},g);el('path',{class:'cap',d:'M464 1338q13 22 13 34q0 8-13 8t-13-8q0-12 13-34z',transform:`rotate(${a} 464 1443)`,style:'fill:var(--pad-arrow)',stroke:'#000','stroke-width':2},g)}
for(let r=0;r<6;r++)for(let c=0;c<11;c++){const x=682+c*50+(r%2?-25:0),y=1176+r*43.6,edge=c<(r<4?1:2)||c>9||(r%2&&c>9);if(x>1205)continue;el('circle',{cx:x,cy:y,r:18.5,fill:edge?'#191c1d':'#030404',stroke:'#2c3033','stroke-width':2.5},q('holes'))}

  const down=new Set(),press=(k,d)=>{ if(d==down.has(k)) return; d?down.add(k):down.delete(k); root.querySelectorAll(`[data-k="${k}"]`).forEach(e=>e.classList.toggle('dn',d)); cb.key(k,d); };
  root.querySelectorAll('.key').forEach(g=>{ const k=g.dataset.k; g.onpointerdown=e=>{ e.preventDefault(); g.setPointerCapture(e.pointerId); press(k,true); }; g.onpointerup=g.onpointercancel=()=>press(k,false); });
  const MAP={ArrowUp:'UP',ArrowDown:'DOWN',ArrowLeft:'ESC',ArrowRight:'OK',Enter:'ENT','*':'MHZ',m:'MENU',f:'F',v:'VFO',r:'MR',c:'CALL',b:'AB',l:'LAMP',o:'MONI',' ':'PTT'}; for(let i=0;i<10;i++) MAP[i]=''+i;
  let turn=0; const dial=n=>{ cb.dial(n); turn+=n*5; q('ribs').setAttribute('transform',`translate(${((turn%17)+17)%17} 0)`); };
  const keyOf=e=>(e.key==' '||e.key=='Enter')&&e.target.dataset&&e.target.dataset.k||MAP[e.key.length==1?e.key.toLowerCase():e.key];
  addEventListener('keydown',e=>{ if(/INPUT|BUTTON|SELECT/.test(e.target.tagName)) return; if(e.key=='['||e.key==']'){ dial(e.key==']'?1:-1); return; } const k=keyOf(e); if(k&&!e.repeat&&!e.ctrlKey&&!e.metaKey){ e.preventDefault(); press(k,true); } else if(k) e.preventDefault(); });
  addEventListener('keyup',e=>{ const k=keyOf(e); if(k) press(k,false); }); addEventListener('blur',()=>[...down].forEach(k=>press(k,false)));
  q('knob').onwheel=e=>{ e.preventDefault(); dial(e.deltaY<0?1:-1); }; let ky=null; q('knob').onpointerdown=e=>{ ky=e.clientY; q('knob').setPointerCapture(e.pointerId); }; q('knob').onpointermove=e=>{ if(ky!=null&&Math.abs(e.clientY-ky)>=9){ dial(e.clientY<ky?1:-1); ky=e.clientY; } }; q('knob').onpointerup=()=>ky=null;
  q('volk').onwheel=e=>{ e.preventDefault(); cb.volume(e.deltaY<0?10:-10); };
  let mark=0; const led=(i,c)=>q(i).setAttribute('class','led '+c);
  return {
    lcd(bits){ let d='',a=0,b=0; for(let y=0;y<48;y++) for(let x=0;x<120;x++) if(bits[y*120+x]){ d+=`M${x} ${y}h.93v.93h-.93z`; if(x<4&&y>15) y<32?a++:b++; } q('ink').setAttribute('d',d); q('inkS').setAttribute('d',d); if(a!=b) mark=b>a?1:0; },
    stat(v){ root.classList.toggle('lit',!!v.lamp&&!v.off); const tb=v.tx?(v.tx==1?mark:v.tx-2):-1; led('ledA',v.off?'':tb==0?'tx':v.a?'rx':''); led('ledB',v.off?'':tb==1?'tx':v.b?'rx':''); },
    press, root };
}
return {mount}; })();
