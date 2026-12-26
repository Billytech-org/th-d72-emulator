// app.js -- the page: start screen, worker, sound, settings in IndexedDB. Our own code. Nothing leaves this computer.
(()=>{
const $=i=>document.getElementById(i);
// --- IndexedDB: the imported firmware image and the radio's settings stay in this browser only
const db=new Promise((ok,no)=>{ try { const r=indexedDB.open('th-d72-emulator',1); r.onupgradeneeded=()=>r.result.createObjectStore('kv'); r.onsuccess=()=>ok(r.result); r.onerror=()=>no(r.error); } catch(e){ no(e); } });
const kv=async(k,v,del)=>{ try { const d=await db; return await new Promise((ok,no)=>{ const t=d.transaction('kv',v===undefined&&!del?'readonly':'readwrite').objectStore('kv'), r=del?t.delete(k):v===undefined?t.get(k):t.put(v,k); r.onsuccess=()=>ok(r.result); r.onerror=()=>no(r.error); }); } catch { return undefined; } };
// --- worker
const W=new Worker(URL.createObjectURL(new Blob([$('worker-src').textContent],{type:'text/javascript'})));
let face=null, ac=null, at=0, speakerOn=false, st={};
const send=(m,tr)=>W.postMessage(m,tr||[]);
W.onmessage=({data:d})=>{
  if(d.t==='audio') window.D72_AUDIO=(window.D72_AUDIO||0)+d.pcm.length;     // samples received (tests)
  if(d.t==='frame') face&&face.lcd(d.bits);
  else if(d.t==='stat'){ st=d; window.D72_STAT=d; face&&face.stat(d); $('s').textContent=(d.off?'Switched off: hold the power key':d.tx?'Transmitting':d.a||d.b?'Receiving':'Listening')+(d.speed&&d.speed<0.95&&!d.off?'\nThis computer is too slow for real time ('+Math.round(d.speed*100)+' %)':''); }
  else if(d.t==='audio'&&speakerOn&&ac){ const b=ac.createBuffer(1,d.pcm.length,d.rate),c=b.getChannelData(0); for(let i=0;i<d.pcm.length;i++) c[i]=d.pcm[i]/32768; const n=ac.createBufferSource(); n.buffer=b; n.connect(ac.destination); if(at<ac.currentTime+.03||at>ac.currentTime+1) at=ac.currentTime+.12; n.start(at); at+=b.duration; }
  else if(d.t==='saved'){ kv('settings',d.settings); if(!d.auto) $('s').textContent='Settings saved in this browser.'; }
  else if(d.t==='ready'){ $('start').classList.add('hide'); window.D72_READY=true; }
  else if(d.t==='error'){ $('err').textContent=d.text; $('s').textContent='Error: '+d.text; }
};
// --- start screen
async function start(image,note){ $('note').textContent=note||''; const s=await kv('settings'); send({t:'load',image,settings:s||undefined}); }
async function pick(file){ $('err').textContent=''; try { const r=await importUpdater(file); $('note').textContent=r.note; await kv('image',r.image); await kv('note',r.note); start(r.image.slice().buffer,r.note); } catch(e){ $('err').textContent=e.message; } }
$('upd').onchange=e=>e.target.files[0]&&pick(e.target.files[0]);
const dz=$('drop'); dz.ondragover=e=>{ e.preventDefault(); dz.classList.add('over'); }; dz.ondragleave=()=>dz.classList.remove('over'); dz.ondrop=e=>{ e.preventDefault(); dz.classList.remove('over'); e.dataTransfer.files[0]&&pick(e.dataTransfer.files[0]); };
(async()=>{ const img=await kv('image'); if(img){ $('note').textContent='Starting with the firmware loaded before…'; start(img.slice().buffer,await kv('note')); } })();
window.D72_PICK=pick;    // used by the UI test
// --- the radio
face=D72Face.mount($('face'),{ key:(k,d)=>send({t:'key',k,down:d}), dial:n=>send({t:'encoder',steps:n}), volume:dv=>{ $('vol').value=+$('vol').value+dv; send({t:'volume',v:+$('vol').value}); } });
$('vol').oninput=()=>send({t:'volume',v:+$('vol').value});
$('pwr').onpointerdown=()=>send({t:'power',down:true}); $('pwr').onpointerup=$('pwr').onpointerleave=()=>send({t:'power',down:false});
$('spk').onclick=()=>{ speakerOn=!speakerOn; if(speakerOn&&!ac) ac=new AudioContext(); if(ac) speakerOn?ac.resume():ac.suspend(); $('spk').textContent='Speaker: '+(speakerOn?'on':'off'); $('spk').className=speakerOn?'on':''; };
$('sig').onchange=()=>send({t:'signals',on:$('sig').checked}); $('max').onchange=()=>send({t:'speed',max:$('max').checked});
$('save').onclick=()=>send({t:'save'}); $('forget').onclick=async()=>{ await kv('image',undefined,true); await kv('settings',undefined,true); location.reload(); };
$('theme').onchange=()=>{ document.body.className='theme-'+$('theme').value; kv('theme',$('theme').value); }; kv('theme').then(t=>{ if(t){ $('theme').value=t; document.body.className='theme-'+t; } });
document.addEventListener('visibilitychange',()=>send({t:document.hidden?'pause':'resume'}));
// --- receiver audio: a file, or the microphone / line input, as 48 kHz mono into band A
const s16=f=>{ const o=new Int16Array(f.length); for(let i=0;i<f.length;i++) o[i]=Math.max(-1,Math.min(1,f[i]))*32767; return o; }; let feed=0;
$('stop').onclick=()=>feed++;
$('f').onchange=async e=>{ const me=++feed, x=new OfflineAudioContext(1,1,48000), b=await x.decodeAudioData(await e.target.files[0].arrayBuffer());
  const r=new OfflineAudioContext(1,Math.ceil(b.duration*48000),48000), n=r.createBufferSource(); n.buffer=b; n.connect(r.destination); n.start(); const d=(await r.startRendering()).getChannelData(0), t0=performance.now();
  for(let i=0;i<d.length&&me==feed;i+=4800){ const p=s16(d.subarray(i,i+4800)); send({t:'rx',pcm:p},[p.buffer]); const w=(i+4800)/48-300-(performance.now()-t0); if(w>0) await new Promise(r=>setTimeout(r,w)); } };
$('mic').onclick=async()=>{ if(!navigator.mediaDevices){ alert('The browser allows the microphone only on https or from a local file.'); return; } const me=++feed, m=await navigator.mediaDevices.getUserMedia({audio:{echoCancellation:false,noiseSuppression:false,autoGainControl:false}}), a=new AudioContext({sampleRate:48000}), p=a.createScriptProcessor(4096,1,1);
  a.createMediaStreamSource(m).connect(p); p.connect(a.destination); p.onaudioprocess=e=>{ if(me!=feed){ a.close(); m.getTracks().forEach(t=>t.stop()); return; } const q=s16(e.inputBuffer.getChannelData(0)); send({t:'rx',pcm:q},[q.buffer]); }; };
})();
