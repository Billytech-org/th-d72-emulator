// Loads engine/engine.wasm in node (tests only). Our own code.
const fs=require('fs'),path=require('path'),{makeWasi}=require('../web/wasi.js');
async function load(opts={}){
  const R=path.join(__dirname,'..'); let mem; const logs=[];
  const m=await WebAssembly.compile(fs.readFileSync(path.join(R,'engine/engine.wasm')));
  const inst=await WebAssembly.instantiate(m,{wasi_snapshot_preview1:makeWasi(()=>mem,l=>{ logs.push(l); if(opts.verbose) console.error('engine:',l); })});
  const E=inst.exports; mem=E.memory; E._initialize&&E._initialize();
  const u8=()=>new Uint8Array(E.memory.buffer);
  const setText=s=>{ const b=Buffer.from(s+'\0'); u8().set(b,E.e_text()); };
  return {E,u8,setText,logs,
    boot(image,settings,live=0){ E.e_prep(); u8().set(image,E.e_mem()+0x40000); if(settings){ u8().set(settings.subarray(0,65536),E.e_ee(0)); if(settings.length>65536) u8().set(settings.subarray(65536,65536+0x100000),E.e_ee(1)); } E.e_start(live); },
    lcd(){ return u8().slice(E.e_lcd(),E.e_lcd()+120*48); },
    settings(){ const r=new Uint8Array(65536+0x100000); r.set(u8().subarray(E.e_ee(0),E.e_ee(0)+65536)); r.set(u8().subarray(E.e_ee(1),E.e_ee(1)+0x100000),65536); return r; },
  };
}
module.exports={load};
