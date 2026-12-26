// Smallest WASI the engine needs: no files, no clock, no environment. stdout/stderr lines go to log(). Our own code.
function makeWasi(getMem, log){
  let line='';
  const dv=()=>new DataView(getMem().buffer);
  const w={
    fd_write(fd,iov,n,nw){ const d=dv(),m=new Uint8Array(getMem().buffer); let t=0; for(let i=0;i<n;i++){ const p=d.getUint32(iov+8*i,true),l=d.getUint32(iov+8*i+4,true); for(let k=0;k<l;k++){ const c=m[p+k]; if(c===10){ if(log) log(line); line=''; } else if(line.length<400) line+=String.fromCharCode(c); } t+=l; } d.setUint32(nw,t,true); return 0; },
    environ_sizes_get(a,b){ const d=dv(); d.setUint32(a,0,true); d.setUint32(b,0,true); return 0; },
    args_sizes_get(a,b){ const d=dv(); d.setUint32(a,0,true); d.setUint32(b,0,true); return 0; },
    environ_get(){ return 0; }, args_get(){ return 0; },
    clock_time_get(id,prec,out){ dv().setBigUint64(out,0n,true); return 0; },
    random_get(p,n){ new Uint8Array(getMem().buffer,p,n).fill(0); return 0; },
    proc_exit(c){ throw Error('engine exit '+c); },
    fd_close(){ return 0; }, fd_seek(){ return 70; }, fd_fdstat_get(){ return 8; }, fd_prestat_get(){ return 8; }, fd_prestat_dir_name(){ return 8; },
  };
  return new Proxy(w,{ get:(t,k)=>k in t?t[k]:()=>52 });   // anything else: ENOSYS
}
if(typeof module!=='undefined') module.exports={makeWasi};
