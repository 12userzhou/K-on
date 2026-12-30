'use strict';
const bootstrap=require('lx-bootstrap');
const {Failure,mediaUrl}=require('../service/catalog.cjs');
const {metadata,supported,offlineAction,offlineInfo,parameters,qualityNames,qualities}=require('../service/lx-info.cjs');
const net=require('./lx-net.cjs');

// __native('lx') is a second QuickJS runtime with only post and conversion
// functions. Its global object has no access to this provider runtime.
async function run(q) {
  if(typeof q.script!=='string' || !q.script.trim() || Buffer.byteLength(q.script)>1048576)
    throw new Failure('lx-invalid');
  const info=metadata(q.script),messages=[];
  let initialized=false,requests=0,failed=false;
  const evaluate=code=>{
    const events=JSON.parse(__native('lx',code));
    for(const e of events) {
      if(e?.kind==='cancel') {
        const i=messages.findIndex(m=>['timer','http'].includes(m?.kind) && e.key===m.key);
        if(i>=0) messages.splice(i,1);
      } else if(e && messages.length<32) messages.push(e);
    }
  };
  try {
    evaluate('globalThis.__scriptInfo='+JSON.stringify({...info,rawScript:q.script})+';\n'+bootstrap);
    evaluate(q.script);
    for(let i=0;i<64 && messages.length;++i) {
      const m=messages.shift();
      if(m.kind==='inited' && !initialized) {
        const abilities=supported(m.data);
        if(!Object.keys(abilities).length) throw new Failure('lx-unsupported');
        evaluate('__checkHandler()');
        if(q.op==='lx-info') return {info,abilities,...offlineInfo(m.data,abilities)};
        const params=parameters(q,abilities);
        if(q.op==='lx-download' || q.op==='lx-cache') params.action=offlineAction(q,m.data,params.source);
        if(!params.action) throw new Failure('lx-unsupported');
        initialized=true;
        info.quality=qualityNames[qualities.indexOf(params.info.type)];
        evaluate('__request('+JSON.stringify(params)+')');
      } else if(m.kind==='timer' || m.kind==='http') {
        const reply={key:m.key};
        if(m.kind==='timer') __native('wait',String(Math.min(2000,Math.max(0,+m.delay||0))));
        else if(q.op==='lx-info') reply.error='Network disabled during import';
        else {
          if(++requests>8) throw new Failure('lx-network');
          try {reply.response=await net.http(m);} catch {failed=true;reply.error='Network request failed';}
        }
        evaluate('__reply('+JSON.stringify(reply)+')');
      } else if(initialized && m.kind==='resolved') {
        const url=mediaUrl(typeof m.data==='string'?m.data:m.data?.url);
        if(!url?.startsWith('https://')) throw new Failure('lx-failed');
        let address;
        try {address=net.publicAddress(url);} catch {throw new Failure('lx-network');}
        if(q.op==='lx-download' || q.op==='lx-cache') {
          if(m.data?.[q.op==='lx-cache'?'cache':'download']===false) throw new Failure('lx-unsupported');
          if(!address) throw new Failure('lx-network');
          return {url,quality:info.quality,pin:address};
        }
        return {url,quality:info.quality,custom:true};
      } else if(m.kind==='failed') break;
    }
  } catch(e) {if(e instanceof Failure) throw e;}
  throw new Failure(failed?'lx-network':initialized?'lx-failed':'lx-invalid');
}
module.exports={run};
