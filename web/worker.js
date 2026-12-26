// worker.js -- runs the TH-D72 engine (WebAssembly) in real time, off the page's thread. Our own code.
// In : {t:'load', image, settings?, wasm?} {t:'key', k, down} {t:'encoder', steps} {t:'volume', v:0..200} {t:'ptt', down} {t:'power', down}
//      {t:'rx', pcm:Int16Array 48k} {t:'mic', pcm} {t:'pause'} {t:'resume'} {t:'save'} {t:'speed', max} {t:'signals', on}
// Out: {t:'ready'} {t:'frame', w:120, h:48, bits} {t:'audio', rate:16000, pcm} {t:'stat', lamp,a,b,tx,off,sq,speed} {t:'saved', settings} {t:'error', text}
/*WASI*/
/*SIGNALS*/
let E=null, held={}, ups=[], autoOn=0, mem=null, timer=0, paused=false, max=false, t0=0, r0=0, lastLcd='', lastStat='', statAt=0, speed=0, wasOff=0, sig=null, sigOn=true, log=[];
const WASM=typeof D72_WASM!=='undefined'?D72_WASM:null;
const INSN_10MS=36864;                     // 3.6864 M instructions = 1 s of radio time (f1 11.0592 MHz, 3 cycles each)
const u8=()=>new Uint8Array(E.memory.buffer);
const text=s=>{ const b=new TextEncoder().encode(s+'\0'); u8().set(b,E.e_text()); };
function feed(pcm,put){ for(let i=0;i<pcm.length;i+=8192){ const c=pcm.subarray(i,i+8192); new Int16Array(E.memory.buffer,E.e_inbuf(),c.length).set(c); put(c.length); } }
function settings(){ const m=u8(), r=new Uint8Array(65536+0x100000); r.set(m.subarray(E.e_ee(0),E.e_ee(0)+65536)); r.set(m.subarray(E.e_ee(1),E.e_ee(1)+0x100000),65536); return r; }
// a tap shorter than the firmware's key scan would be lost: every press lasts at least 120 ms of radio time
function key(k,down){ const t=E.e_radio_s(); if(down){ ups=ups.filter(u=>u[0]!==k); held[k]=t; text(k); E.e_key(1); } else { const at=(held[k]??t)+0.12; if(at<=t){ text(k); E.e_key(0); } else ups.push([k,at]); } }
function pending(){ const t=E.e_radio_s(); ups=ups.filter(([k,at])=>{ if(at>t) return true; text(k); E.e_key(0); return false; });
  // like a real radio after a battery change, a radio that was switched off stays off: switch it on once at start (hold 1.5 s)
  if(autoOn===1&&t>2.5){ if(E.e_stopped()){ E.e_pin(1,5,0); autoOn=2; } else autoOn=3; } else if(autoOn===2&&t>4.1){ E.e_pin(1,5,1); autoOn=3; } }
function out(){
  const n=E.e_nspk(); if(n) { const p=new Int16Array(E.memory.buffer,E.e_spk(),n).slice(); postMessage({t:'audio',rate:16000,pcm:p},[p.buffer]); }
  const l=u8().slice(E.e_lcd(),E.e_lcd()+5760), k=l.join(''); if(k!==lastLcd){ lastLcd=k; postMessage({t:'frame',w:120,h:48,bits:l},[l.buffer]); }
  const s={lamp:E.e_stat(0),a:E.e_stat(1),b:E.e_stat(2),tx:E.e_stat(3),off:E.e_stat(4),sq:E.e_stat(5)}, j=JSON.stringify(s), now=performance.now();
  // lamp, band A/B LEDs (receive), tx: 0 none / 1 voice / 2-3 packet on band A-B, off: switched off, sq: receiver audio squelch open; speed: radio s per wall s
  if(j!==lastStat||now-statAt>1000){ lastStat=j; statAt=now; postMessage({t:'stat',...s,leds:{a:s.a,b:s.b},speed:+speed.toFixed(2)}); }
  if(s.off&&!wasOff) postMessage({t:'saved',settings:settings(),auto:true});   // the firmware writes its settings at power-off
  wasOff=s.off;
}
function tick(){
  if(paused||!E) return;
  const now=performance.now(), start=now; let due=(now-t0)/1000+r0;      // radio seconds the wall clock asks for
  let ran=0;
  while(performance.now()-start<(max?60:35)){
    const rs=E.e_radio_s(); if(!max&&rs>=due) break;
    if(!max&&due-rs>0.25){ t0=now; r0=rs; due=rs; }                      // too slow: give the time up instead of rushing
    if(sig&&sigOn) sig.step(E.e_radio_s());
    pending(); const r=E.e_run(INSN_10MS); ran+=0.01; if(r){ postMessage({t:'error',text:r===100?'The emulated CPU met an instruction it cannot run.':'The firmware stopped (fixed vector '+(r-1)+').'}); clearInterval(timer); timer=0; out(); return; }
  }
  const dt=(performance.now()-start)/1000; if(dt>0.002) speed=speed?speed*0.9+0.1*(ran/dt):ran/dt;
  out();
}
async function load(d){
  const bytes=d.wasm||(WASM&&Uint8Array.from(atob(WASM),c=>c.charCodeAt(0)));
  const m=await WebAssembly.compile(bytes);
  const inst=await WebAssembly.instantiate(m,{wasi_snapshot_preview1:makeWasi(()=>E.memory,l=>{ log.push(l); if(log.length>50) log.shift(); })});
  E=inst.exports; E._initialize&&E._initialize();
  const img=new Uint8Array(d.image); if(img.length!==0xB0000) throw Error('The firmware image has the wrong size.');
  E.e_prep(); u8().set(img,E.e_mem()+0x40000);
  if(d.settings){ const s=new Uint8Array(d.settings); u8().set(s.subarray(0,65536),E.e_ee(0)); if(s.length>=65536+0x100000) u8().set(s.subarray(65536,65536+0x100000),E.e_ee(1)); }
  E.e_start(1); E.e_vol(100); autoOn=1; held={}; ups=[];
  sig=typeof D72Signals!=='undefined'?new D72Signals((hex)=>{ text('rxhex '+hex); E.e_line(); },pcm=>feed(pcm,E.e_rxput)):null;
  t0=performance.now(); r0=0; paused=false; clearInterval(timer); timer=setInterval(tick,10); postMessage({t:'ready',fresh:!d.settings});
}
onmessage=async({data:d})=>{ try {
  if(d.t==='load') return await load(d);
  if(!E) return;
  switch(d.t){
    case 'key': if(d.k==='PTT') E.e_pin(0,1,d.down?0:1); else if(d.k==='PWR') E.e_pin(1,5,d.down?0:1); else key(d.k,d.down); break;
    case 'encoder': E.e_enc(d.steps|0); break;
    case 'volume': E.e_vol(Math.max(0,Math.min(200,d.v|0))); break;
    case 'ptt': E.e_pin(0,1,d.down?0:1); break;
    case 'power': E.e_pin(1,5,d.down?0:1); break;
    case 'rx': if(sig) sig.hold=E.e_radio_s()+3; feed(new Int16Array(d.pcm),E.e_rxput); break;
    case 'mic': feed(new Int16Array(d.pcm),E.e_micput); break;
    case 'pause': paused=true; break;
    case 'resume': paused=false; t0=performance.now(); r0=E.e_radio_s(); break;
    case 'speed': max=!!d.max; t0=performance.now(); r0=E.e_radio_s(); break;
    case 'signals': sigOn=!!d.on; break;
    case 'save': postMessage({t:'saved',settings:settings()}); break;
  }
} catch(e){ postMessage({t:'error',text:String(e&&e.message||e)}); } };
