// Takes the TH-D72 main firmware out of the updater file the user picks. Everything happens on the user's own machine:
// nothing is uploaded. Our own code (the deflate decoder is the one of our TS-2000 emulator).
// Accepts Kenwood's updater .zip (TH-D72_Main_V1xxE.zip), the updater program inside it (.exe) or a plain 720,896-byte image.
// importUpdater(ArrayBuffer|Uint8Array|File) -> Promise<{model, version, kind:'stock'|'modified', tested, image, note}>; throws Error(text).
const D72FW=(()=>{
const SIZE=0xB0000, BASE=0x40000, PROG=0x24000000;
// CRC-32 and 16-bit byte sum of each image as Kenwood published it. A match proves the image is complete and unmodified.
const KNOWN={0x95a67d47:['1.07',true],0x06a30b0e:['1.06',false],0x34eb1040:['1.05',false],0x4e614160:['1.03',false],
  0x9e4da369:['1.08',true,1],0x94faf29a:['1.10',true,1]};   // these two: from copies at archive.org, still to be compared with Kenwood's own download
const u16=(b,o)=>b[o]|b[o+1]<<8, u32=(b,o)=>(b[o]|b[o+1]<<8|b[o+2]<<16|b[o+3]<<24)>>>0;
let CT; const crc32=b=>{ if(!CT){ CT=new Uint32Array(256); for(let n=0;n<256;n++){ let c=n; for(let k=0;k<8;k++) c=c&1?0xedb88320^(c>>>1):c>>>1; CT[n]=c>>>0; } } let c=0xffffffff; for(let i=0;i<b.length;i++) c=CT[(c^b[i])&255]^(c>>>8); return (c^0xffffffff)>>>0; };
const sum=b=>{ let s=0; for(let i=0;i<b.length;i++) s+=b[i]; return s&0xffff; };
// raw deflate decoder (RFC 1951). Throws on bad data. Returns {data, used}
function inflate(b,p=0,end=b.length){ let bit=0,n=0,out=new Uint8Array(65536),o=0; const need=k=>{ while(n<k){ if(p>=end+4) throw Error('deflate: out of data'); bit|=(p<end?b[p]:0)<<n; p++; n+=8; } }, get=k=>{ if(!k) return 0; need(k); const v=bit&((1<<k)-1); bit>>>=k; n-=k; return v; };
  const put=v=>{ if(o===out.length){ const q=new Uint8Array(o*2); q.set(out); out=q; } out[o++]=v; };
  const tree=l=>{ const c=new Uint16Array(16),f=new Uint16Array(16),s=new Uint16Array(l.length); for(const x of l) c[x]++; c[0]=0; for(let i=1;i<16;i++) f[i]=f[i-1]+c[i-1]; l.forEach((x,i)=>{ if(x) s[f[x]++]=i; }); return {c,s}; };
  const sym=t=>{ let code=0,first=0,idx=0; for(let l=1;l<16;l++){ code|=get(1); const c=t.c[l]; if(code-c<first) return t.s[idx+code-first]; idx+=c; first=(first+c)<<1; code<<=1; } throw Error('deflate: bad code'); };
  const LB=[3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258],LE=[0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0],DB=[1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577],DE=[0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13];
  let last; do { last=get(1); const type=get(2);
    if(type===0){ p-=n>>3; bit=n=0; const l=u16(b,p); if((l^u16(b,p+2))!==0xffff) throw Error('deflate: stored block'); p+=4; if(p+l>end) throw Error('deflate: out of data'); for(let i=0;i<l;i++) put(b[p++]); continue; }
    if(type===3) throw Error('deflate: block type'); let lt,dt;
    if(type===1){ lt=tree([...Array(288).keys()].map(i=>i<144?8:i<256?9:i<280?7:8)); dt=tree(Array(30).fill(5)); }
    else { const hl=get(5)+257,hd=get(5)+1,hc=get(4)+4,cl=Array(19).fill(0); [16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15].slice(0,hc).forEach(i=>cl[i]=get(3)); const ct=tree(cl),l=[]; while(l.length<hl+hd){ const s=sym(ct); if(s<16) l.push(s); else { const v=s===16?l[l.length-1]:0; if(v===undefined) throw Error('deflate: lengths'); let r=s===16?3+get(2):s===17?3+get(3):11+get(7); while(r--) l.push(v); } } lt=tree(l.slice(0,hl)); dt=tree(l.slice(hl,hl+hd)); }
    for(;;){ const s=sym(lt); if(s<256) put(s); else if(s===256) break; else { if(s>285) throw Error('deflate: length'); const len=LB[s-257]+get(LE[s-257]),d=sym(dt); if(d>29) throw Error('deflate: distance'); const dist=DB[d]+get(DE[d]); if(dist>o) throw Error('deflate: distance'); for(let i=0;i<len;i++) put(out[o-dist]); } }
  } while(!last); return {data:out.slice(0,o),used:p-(n>>3)}; }
function* zip(b){ let e=b.length-22; while(e>=0&&u32(b,e)!==0x06054b50) e--; if(e<0) return; let p=u32(b,e+16); for(let i=u16(b,e+10);i--&&u32(b,p)===0x02014b50;){ const m=u16(b,p+10),cs=u32(b,p+20),us=u32(b,p+24),nl=u16(b,p+28),h=u32(b,p+42),name=String.fromCharCode(...b.subarray(p+46,p+46+nl)); p+=46+nl+u16(b,p+30)+u16(b,p+32); if(us>64e6) continue; const s=h+30+u16(b,h+26)+u16(b,h+28); if(m===0) yield [name,b.slice(s,s+cs)]; else if(m===8) yield [name,inflate(b,s,s+cs).data]; } }
const HEX=new Int8Array(256).fill(-1); for(let i=0;i<10;i++) HEX[48+i]=i; for(let i=0;i<6;i++) HEX[65+i]=10+i;
// the updater keeps the firmware as lines of scrambled ASCII hex (8+ hex digits, CR LF), hundreds of them in a row
function hexLines(b){ let i=0; while(i<b.length){ let s=i,lines=[],p=i; for(;;){ let q=p; while(q<b.length&&HEX[b[q]]>=0) q++; if(q-p<8) break; let e=q; if(b[e]===13) e++; if(b[e]!==10) break; lines.push([p,q]); p=e+1; } if(lines.length>=200) return lines; i=lines.length?p+1:s+1; } return null; }
function decode(b,lines){ let c=39; const d=39, recs=[]; for(const [p,q] of lines){ const n=(q-p)>>1, r=new Uint8Array(n); for(let k=0;k<n;k++){ const h=HEX[b[p+2*k]]<<4|HEX[b[p+2*k+1]]; r[k]=((h^((k+1)&1?0xff:0))-c)&255; c=(c+d)&255; } recs.push(r); } return recs; }
// Each record: 2 (type), count, address (3 bytes), 1 to 32 data bytes, checksum. V1.03 to V1.07 send all 720,896 bytes in records of 32.
// V1.08 and later leave blank (FF) areas out, so their records differ in length; the last one still ends at the end of the memory.
function fromUpdater(b){ const lines=hexLines(b); if(!lines) return null; const recs=decode(b,lines).slice(1); let bad=0,end=0,n=0; const img=new Uint8Array(SIZE).fill(255);
  for(const r of recs){ const L=r.length; if(L<7||L>38||r[0]!==2||r[1]!==L-2){ bad++; continue; } let s=0; for(let i=1;i<L;i++) s+=r[i]; if((s&255)!==255){ bad++; continue; } const o=(r[2]<<16|r[3]<<8|r[4])-BASE; if(o<0||o+L-6>SIZE||o<end){ bad++; continue; } img.set(r.subarray(5,L-1),o); end=o+L-6; n+=L-6; }
  if(bad) throw Error(`This updater is damaged: ${bad} of its firmware records do not add up. Download it again from Kenwood.`);
  if(end!==SIZE||n<SIZE/2) throw Error(`This updater stops after ${end} bytes of firmware, and a TH-D72 main updater goes up to ${SIZE}. Is it the TH-D72 "Main" updater?`);
  return img; }
const ver=img=>{ for(let i=0;i+8<=img.length;i++) if(img[i]>=48&&img[i]<=57&&img[i+1]===46&&img[i+4]===46&&img[i+2]>=48&&img[i+2]<=57&&img[i+3]>=48&&img[i+3]<=57&&img[i+5]>=48&&img[i+5]<=57&&img[i+6]>=48&&img[i+6]<=57&&img[i+7]>=48&&img[i+7]<=57) return String.fromCharCode(...img.subarray(i,i+4)); return '?'; };
function classify(img){ const c=crc32(img),k=KNOWN[c],v=k?k[0]:ver(img);
  if(k) return {model:'TH-D72',version:v,kind:'stock',tested:k[1],image:img,crc:c,note:k[2]?`TH-D72 main firmware V${v}, the same as the copy this emulator was tested with.`:k[1]?`TH-D72 main firmware V${v}, as Kenwood published it.`:`TH-D72 main firmware V${v}, as Kenwood published it. V${v} starts and opens its menu here, but everything else was tested with V1.07, V1.08 and V1.10 only.`};
  // a complete image Kenwood did not publish in this form (a later version, or changed bytes): allowed, said plainly
  if(img[0x40000]===255&&img[0x40001]===255) throw Error('This image has no start-up code where the TH-D72 firmware has it. It is not TH-D72 main firmware.');
  return {model:'TH-D72',version:v,kind:'modified',tested:false,image:img,crc:c,note:`This is not one of the TH-D72 main firmware images this emulator knows (it reads as V${v}, checksum ${c.toString(16)}). It may be a later or a modified version and is untested here.`}; }
function extract(b,depth=0){ if(b.length>64e6) throw Error('That file is too big to be a TH-D72 updater.');
  if(b.length===SIZE) return classify(b.slice());
  if(u32(b,0)===0x04034b50){ if(depth>1) return null; for(const [name,d] of zip(b)) if(/\.exe$/i.test(name)){ const r=extract(d,depth+1); if(r) return r; } throw Error('This .zip has no TH-D72 updater program in it.'); }
  if(b[0]===0x4d&&b[1]===0x5a){ const img=fromUpdater(b); if(img) return classify(img);
    if(/TH-D7[45]|TH-D75|TS-2000|IC-705/.test(String.fromCharCode(...b.subarray(0,Math.min(b.length,1<<16)))) ) throw Error('This is an updater for a different radio. This emulator needs the TH-D72 "Main" updater.');
    throw Error('This program has no TH-D72 firmware in it. This emulator needs Kenwood\'s TH-D72 "Main" firmware updater (.zip or .exe).'); }
  return null; }
async function importUpdater(f){ let b=f; if(typeof Blob!=='undefined'&&f instanceof Blob) b=await f.arrayBuffer(); if(b instanceof ArrayBuffer) b=new Uint8Array(b);
  const r=extract(b); if(!r) throw Error('This file is not a TH-D72 updater. Pick the .zip (or the .exe inside it) that Kenwood publishes for the TH-D72 "Main" firmware, V1.03 to V1.10.');
  if(String(r.model)!=='TH-D72') throw Error('Not a TH-D72 image.'); return r; }
return {importUpdater,extract,crc32,sum,KNOWN,inflate}; })();
const importUpdater=D72FW.importUpdater;
if(typeof module!=='undefined') module.exports=D72FW;
