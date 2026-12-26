// signals.js -- practice signals that are ours: a small made-up APRS band and a voice-like FM signal with a CTCSS tone.
// Our own code. Every station is fictitious (N0CALL-n / N0TEST, positions in the open Atlantic). Runs in radio time.
class D72Signals {
  constructor(sendFrame, sendAudio){ this.frame=sendFrame; this.audio=sendAudio; this.next=20; this.voiceAt=45; this.v=null; this.hold=0; this.n=0; this.ph=0; this.tp=0; this.lp=0; }
  static addr(call,last){ const [c,s]=call.split('-'), b=[]; for(let i=0;i<6;i++) b.push((c.charCodeAt(i)||32)<<1); b.push(0x60|((+s||0)<<1)|(last?1:0)); return b; }
  static ui(src,dst,path,info){ const a=[...D72Signals.addr(dst,false),...D72Signals.addr(src,!path.length)]; path.forEach((p,i)=>a.push(...D72Signals.addr(p,i===path.length-1))); a.push(3,0xf0); for(const ch of info) a.push(ch.charCodeAt(0)&255); return a.map(x=>x.toString(16).padStart(2,'0')).join(''); }
  static pos(lat,lon,sym,text){ const f=(v,w,p,n)=>{ const a=Math.abs(v),d=Math.floor(a),m=(a-d)*60; return String(d).padStart(w,'0')+m.toFixed(2).padStart(5,'0')+(v>=0?p:n); }; return '!'+f(lat,2,'N','S')+sym[0]+f(lon,3,'E','W')+sym[1]+text; }
  step(t){                                   // called every 10 ms of radio time with the radio's clock in seconds
    if(t>=this.next){ const S=D72Signals.STATIONS, s=S[this.n++%S.length], j=(this.n%7)*0.0031;
      this.frame(D72Signals.ui(s[0],'APZ001',['WIDE1-1'],D72Signals.pos(s[1]+j,s[2]-j,s[3],s[4]))); this.next=t+25+(this.n%4)*5; }
    if(!this.v&&t>=this.voiceAt&&t>=this.hold){ this.v={end:t+4,first:true}; }
    if(this.v){ const n=this.v.first?4800:480, o=new Int16Array(n); this.v.first=false;
      for(let i=0;i<n;i++){ const tt=this.tp/48000; this.tp++;
        const syl=Math.max(0,Math.sin(2*Math.PI*3.3*tt))**0.6, f0=130+25*Math.sin(2*Math.PI*0.7*tt); this.ph+=f0/48000; this.ph-=Math.floor(this.ph);
        let x=0; for(let h=1;h<=14;h++){ const fh=f0*h, g=Math.exp(-(((fh-650)/350)**2))+0.6*Math.exp(-(((fh-1500)/500)**2)); x+=g*Math.sin(2*Math.PI*h*this.ph)/h; }
        this.lp+=(x*syl-this.lp)*0.35; o[i]=Math.round((0.32*this.lp+0.09*Math.sin(2*Math.PI*88.5*tt))*32767*0.8); }
      this.audio(o); if(t>=this.v.end){ this.v=null; this.voiceAt=t+60; } }
  }
}
D72Signals.STATIONS=[['N0CALL-1',45.512,-30.214,'/>','Practice mobile'],['N0CALL-7',45.498,-30.172,'/[','Practice walker'],['N0TEST',45.531,-30.251,'/-','Practice home station'],['N0CALL-9',45.476,-30.302,'/k','Practice truck']];
if(typeof module!=='undefined') module.exports=D72Signals;
