// Same firmware, same key script: the native build and the WebAssembly build must show the same LCD and keep the
// same EEPROM. Needs engine/d72emu (make -C engine) and engine/engine.wasm (make -C engine wasm) and YOUR image:
//   D72_IMAGE=local/v107.bin node tests/native_vs_wasm.cjs        (tools/import.cjs makes the image from your updater)
const fs=require('fs'),os=require('os'),path=require('path'),cp=require('child_process'),{load}=require('./engine.cjs');
const R=path.join(__dirname,'..'), IMG=process.env.D72_IMAGE||path.join(R,'local/v107.bin');
if(!fs.existsSync(IMG)){ console.log('SKIP: no firmware image (set D72_IMAGE)'); process.exit(0); }
const INSN_PER_MS=7373;
const scripts={
  boot:['wait 8000'],
  menu:['wait 8000','key MENU','wait 800','key DOWN','wait 400','key OK','wait 800'],
  freq:['wait 8000','key VFO','wait 300','key 1','wait 200','key 4','wait 200','key 7','wait 200','key 5','wait 200','key 5','wait 200','key 0','wait 1500','key AB','wait 600','enc 3','wait 800'],
  power:['wait 8000','pin 1 5 0','wait 1500','pin 1 5 1','wait 3000','pin 1 5 0','wait 1500','pin 1 5 1','wait 6000','key LAMP','wait 300'],
  off:['wait 8000','pin 1 5 0','wait 1500','pin 1 5 1','wait 2000'],
  restore:['wait 3000','pin 1 5 0','wait 1500','pin 1 5 1','wait 6000'],   // starts from the settings 'off' left behind
};
const ms=s=>s.reduce((t,l)=>{ const p=l.split(' '); return t+(p[0]==='wait'?+p[1]:p[0]==='key'?250:0); },0)+500;
(async()=>{
  const img=fs.readFileSync(IMG), tmp=fs.mkdtempSync(path.join(os.tmpdir(),'d72cmp')); let fail=0;
  for(const [name,s] of Object.entries(scripts)){
    const n=Math.round(ms(s)*INSN_PER_MS), sf=path.join(tmp,name+'.txt'), st=path.join(tmp,name+'.ee'), lt=path.join(tmp,name+'.lcd');
    fs.writeFileSync(sf,s.join('\n')+'\n'); let pre=null;
    if(name==='restore'){ for(const x of ['','.sflash']) fs.copyFileSync(path.join(tmp,'off.ee'+x),st+x); pre=new Uint8Array(65536+0x100000); pre.set(fs.readFileSync(st)); pre.set(fs.readFileSync(st+'.sflash'),65536); }
    let t=Date.now(); cp.execFileSync(path.join(R,'engine/d72emu'),['-n',String(n/1e6),'-k',sf,'-e',st,IMG],{env:{...process.env,D72_LCDTXT:lt},stdio:['ignore','ignore','pipe']}); const tn=Date.now()-t;
    const rows=fs.readFileSync(lt,'utf8').split('\n'), nat=new Uint8Array(120*48);
    for(let y=0;y<48;y++) for(let x=0;x<120;x++) nat[y*120+x]=rows[y][x+12]==='#'?1:0;
    const eng=await load(); t=Date.now(); eng.boot(img,pre,0); eng.setText(s.join('\n')+'\n'); eng.E.e_script();
    let left=n; while(left>0){ const k=Math.min(left,4e6); const r=eng.E.e_run(k); if(r){ console.log(name,'wasm stopped',r); break; } left-=k; } const tw=Date.now()-t;
    const w=eng.lcd(), off=eng.E.e_stopped(); let d=0,on=0; for(let i=0;i<w.length;i++){ if(off?0:w[i]!==nat[i]) d++; on+=nat[i]; }
    const ee=fs.readFileSync(st), wee=eng.settings().subarray(0,65536); let de=0; for(let i=0;i<65536;i++) if(ee[i]!==wee[i]) de++;
    const ok=d===0&&de===0&&(on>50||name==='off'); if(!ok) fail++;
    console.log(`${ok?'PASS':'FAIL'} ${name}: ${(n/1e6).toFixed(1)} M insns, lit pixels ${on}, LCD diff ${d}, EEPROM diff ${de} bytes, native ${tn} ms, wasm ${tw} ms (${(n/tw/1e3).toFixed(1)} M insn/s)`);
  }
  fs.rmSync(tmp,{recursive:true}); process.exit(fail?1:0);
})();
