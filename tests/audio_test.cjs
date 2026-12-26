// Audio checks of the WebAssembly engine (ported from the native audio self-test where it makes sense). Our own code.
// Every signal is synthetic. Receiver audio goes in the way the page sends it (48 kHz into band A, squelch from the
// audio's own noise), the speaker comes out at 16 kHz.   D72_IMAGE=local/v107.bin node tests/audio_test.cjs
const fs=require('fs'),path=require('path'),{load}=require('./engine.cjs'),Sig=require('../web/signals.js');
const IMG=process.env.D72_IMAGE||path.join(__dirname,'../local/v107.bin');
if(!fs.existsSync(IMG)){ console.log('SKIP: no firmware image (set D72_IMAGE)'); process.exit(0); }
const img=fs.readFileSync(IMG), S=36864, res=[];
const ok=(c,t)=>{ res.push(!!c); console.log((c?'PASS ':'FAIL ')+t); };
const FO=(t,ct)=>`uart 6 FO_0,0146520000,0,0,0,${t},${ct},0,0,08,08,000,0,00600000,0`;
const tone=(hz,s,a,ph=0)=>Float64Array.from({length:Math.round(s*48000)},(_,i)=>a*Math.sin(2*Math.PI*hz*i/48000+ph));
const add=(a,b)=>a.map((x,i)=>x+(b[i]||0));
function level(x,hz,rate){ if(x.length<rate/10) return 0; let re=0,im=0,ws=0; for(let i=0;i<x.length;i++){ const w=0.5-0.5*Math.cos(2*Math.PI*i/(x.length-1)); re+=x[i]*w*Math.cos(2*Math.PI*hz*i/rate); im+=x[i]*w*Math.sin(2*Math.PI*hz*i/rate); ws+=w; } return 2*Math.hypot(re,im)/ws; }
async function radio(){ const e=await load(); e.boot(img,null,1); e.E.e_run(S*1200); e.E.e_nspk(); return e; }      // 12 s: a blank radio sets itself up (RESETTING), then listens
function line(e,l){ e.setText(l); e.E.e_line(); }
// run `sec` radio seconds; feed audio (48 kHz floats) while it lasts; return the speaker samples (16 kHz floats)
function run(e,sec,audio){ const spk=[]; let p=0; for(let k=0;k<Math.round(sec*100);k++){ if(audio&&p<audio.length){ const n=k===0?4800:480, c=Int16Array.from(audio.subarray(p,p+n),v=>Math.max(-1,Math.min(1,v))*32767); p+=n; new Int16Array(e.E.memory.buffer,e.E.e_inbuf(),c.length).set(c); e.E.e_rxput(c.length); }
  e.E.e_run(S); const n=e.E.e_nspk(); const v=new Int16Array(e.E.memory.buffer,e.E.e_spk(),n); for(let i=0;i<n;i++) spk.push(v[i]/32768); } return Float64Array.from(spk); }
(async()=>{
  const V=tone(1000,3,.5);
  for(const [name,sig,ct] of [['plain',V,0],['nosub',V,1],['right',add(V,tone(88.5,3,.15)),1],['wrong',add(V,tone(123,3,.15)),1]]){
    const e=await radio(); line(e,FO(0,ct)); run(e,0.3); const s=run(e,3.2,sig), after=run(e,1.5);
    const on=level(s.subarray(16000,40000),1000,16000), off=level(after.subarray(8000),1000,16000);
    if(name==='plain') ok(on>.1&&off<.001,`carrier + 1 kHz: speaker plays it (${on.toFixed(3)}), silent after the carrier drops (${off.toFixed(4)})`);
    if(name==='nosub') ok(on<.001,`tone squelch 88.5 on, no tone in the audio: speaker stays silent (${on.toFixed(4)})`);
    if(name==='right') ok(on>.1,`tone squelch 88.5 on, 88.5 Hz in the audio: speaker opens (${on.toFixed(3)})`);
    if(name==='wrong') ok(on<.001,`tone squelch 88.5 on, 123.0 Hz in the audio: speaker stays silent (${on.toFixed(4)})`);
  }
  { const e=await radio(); const s=run(e,1); let m=0; for(const v of s) m=Math.max(m,Math.abs(v)); ok(s.length>=15500&&s.length<=16500,`speaker stream: ${s.length} samples per radio second (16 kHz)`); ok(m<0.01,`no carrier: speaker quiet (peak ${m.toFixed(4)})`); }
  { const e=await radio(); line(e,'uart 6 CS_N0CALL'); run(e,.2); line(e,'uart 6 TN_1,0'); run(e,3.5); e.logs.length=0;
    const before=e.lcd(); for(const st of Sig.STATIONS.slice(0,2)){ line(e,'rxhex '+Sig.ui(st[0],'APZ001',['WIDE1-1'],Sig.pos(st[1],st[2],st[3],st[4]))); run(e,2); }
    const now=e.lcd(); let d=0; for(let i=0;i<now.length;i++) d+=now[i]!==before[i]; const rx=e.logs.filter(l=>l.includes('RX -> radio')).length; ok(rx===2&&d>20,`2 practice APRS packets reach the firmware with APRS on (${rx} delivered, ${d} LCD pixels changed)`); }
  { const e=await radio(); const g=new Sig(()=>{},pcm=>{ new Int16Array(e.E.memory.buffer,e.E.e_inbuf(),pcm.length).set(pcm); e.E.e_rxput(pcm.length); }); g.voiceAt=0; line(e,FO(0,1)); run(e,.3);
    const spk=[]; for(let k=0;k<350;k++){ g.step(e.E.e_radio_s()); e.E.e_run(S); const n=e.E.e_nspk(), v=new Int16Array(e.E.memory.buffer,e.E.e_spk(),n); for(let i=0;i<n;i++) spk.push(v[i]/32768); }
    let pk=0; for(let i=16000;i<48000;i++) pk=Math.max(pk,Math.abs(spk[i]||0)); ok(pk>.25,`practice voice with 88.5 Hz opens tone squelch 88.5 (speaker peak ${pk.toFixed(3)}; the key beep alone is 0.2)`); }
  { const e=await radio(); run(e,.5); const a0=e.E.e_ad(6); e.E.e_pin(0,1,0); const m=Int16Array.from(tone(700,1,.9),v=>v*32767);
    for(let i=0;i<m.length;i+=480){ const c=m.subarray(i,i+480); new Int16Array(e.E.memory.buffer,e.E.e_inbuf(),c.length).set(c); e.E.e_micput(c.length); e.E.e_run(S); }
    const a1=e.E.e_ad(6), tx=e.E.e_stat(3); e.E.e_pin(0,1,1); ok(a1>850&&a1!==a0&&tx===1,`microphone input: VOX level AN6 ${a0} -> ${a1} while PTT transmits (tx ${tx})`); }
  console.log(`audio test: ${res.filter(x=>x).length}/${res.length} pass`); process.exit(res.every(x=>x)?0:1);
})();
