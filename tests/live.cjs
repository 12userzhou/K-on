'use strict';
// Opt-in catalog and QR smoke checks only. No audio, no SMS, no account and no raw responses.
const {randomBytes}=require('node:crypto');
const {spawn}=require('node:child_process');
const {createInterface}=require('node:readline');
const {resolve}=require('node:path');
const worker=resolve(process.env.QINGYIN_SERVICE||resolve(__dirname,'../service'),'worker.cjs');
const device=randomBytes(16).toString('hex');
function probe(task) {
  const [provider,method]=task.split('/');
  const login=Boolean(method);
  const req={device,provider,op:login?'login':'search'};
  if(provider==='kw-tracks' || provider==='kw-next') {
    Object.assign(req,{op:'tracks',provider:'kw',offset:provider==='kw-next'?50:0,
      item:{id:'1082685104',provider:'kw',kind:'playlist',publicList:true}});
  }
  if(login) req.loginMethod=method;
  else if(req.op==='search') req.query=provider==='kw-list'?'https://www.kuwo.cn/playlist_detail/2886046289':'钢琴';
  if(provider==='kw-list') req.provider='kw';
  return new Promise(resolve=>{
    const p=spawn(process.execPath,[worker],{stdio:['pipe','pipe','ignore']});
    const rl=createInterface({input:p.stdout});
    let result='no reply',peak=0;
    const start=Date.now();
    const measure=setInterval(()=>{
      try {
        const s=require('node:fs').readFileSync('/proc/'+p.pid+'/status','utf8');
        peak=Math.max(peak,Number(s.match(/VmRSS:\s+(\d+)/)?.[1]||0));
      } catch {}
    },30);
    const timeout=setTimeout(()=>{result='timeout';p.kill()},23000);
    rl.on('line',line=>{
      let data;
      try {data=JSON.parse(line);}catch {return;}
      if(data.event==='qr'){
        const raw=Buffer.from((data.image||'').split(',')[1]||'','base64');
        result=[137,255,71].includes(raw[0])?'qr':'invalid image';
        p.kill();
      } else if(data.ok && Array.isArray(data.items)) {
        result=data.items.length && data.items.every(r=>r.provider===req.provider && r.id && r.title)
          ? 'rows '+data.items.length+', next '+data.next : 'no valid rows';
      } else if(data.ok===false) result=String(data.code).replace(/[^a-z-]/g,'').slice(0,24);
    });
    p.stdin.on('error',()=>{});
    p.on('close',()=>{
      clearInterval(measure);clearTimeout(timeout);
      console.log(task,result,Date.now()-start+' ms',Math.round(peak/1024)+' MiB RSS');
      if(!result.startsWith('rows ') && result!=='qr') process.exitCode=1;
      resolve();
    });
    p.stdin.end(JSON.stringify(req));
  });
}
(async()=>{
 const tasks=process.argv.slice(2);
 for(const task of tasks.length?tasks:['kg','bd','kugou','tx','wy','bili','kw','mg']) await probe(task);
})();
