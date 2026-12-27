'use strict';
const {readFileSync}=require('node:fs');
const {join}=require('node:path');
const {randomBytes, createHash}=require('node:crypto');
const {inflateSync,deflateSync}=require('node:zlib');
const {setTimeout:wait}=require('node:timers/promises');
const {newQuickJSWASMModuleFromVariant}=require('quickjs-emscripten-core');
const {default:variant}=require('@jitl/quickjs-wasmfile-release-sync');
const {Failure,mediaUrl,text}=require('./catalog.cjs');
const transport=require('./lx-https.cjs');
const bootstrap=readFileSync(join(__dirname,'lx-runtime.js'),'utf8');
const sources=['tx','kg','wy','kw','mg'];
const qualities=['128k','320k','flac','flac24bit'];
const qualityNames=['standard','high','lossless','lossless'];

function metadata(script) {
  const header=script.match(/^\s*\/\*\*([\s\S]{0,5000}?)\*\//)?.[1] || '';
  const info={};
  for (const [,key,value] of header.matchAll(/@(name|description|author|version|homepage)[ \t]+([^\r\n]*)/g))
    info[key]=text(value).slice(0,128);
  if (!info.name) info.name='LX Music 音源';
  return info;
}
function convert(operation,input,encoding) {
  if (input.length>512*1024) throw new Error('input too large');
  if(operation==='inflate' || operation==='deflate') {
    const codec=operation==='inflate'?inflateSync:deflateSync;
    return codec(Buffer.from(input,'base64'),{maxOutputLength:120*1024}).toString('base64');
  }
  if (operation==='md5') return createHash('md5').update(input).digest('hex');
  if (operation==='random' && Number.isInteger(+input) && +input>=0 && +input<=4096)
    return randomBytes(+input).toString('base64');
  if (!Buffer.isEncoding(encoding)) return '';
  if (operation==='decode') return JSON.stringify([...Buffer.from(input,encoding)]);
  if (operation==='encode') return Buffer.from(JSON.parse(input)).toString(encoding);
  return '';
}
function supported(data) {
  const result={};
  if (!data || data.status===false) return result;
  for (const id of sources) {
    const s=data.sources?.[id];
    if (!Array.isArray(s?.actions) || !s.actions.includes('musicUrl') || !Array.isArray(s.qualitys)) continue;
    const list=qualities.filter(q=>s.qualitys.includes(q));
    if (list.length) result[id]=list;
  }
  return result;
}

// Only catalog fields cross this boundary. Never pass a provider request, account or device id.
function parameters(q,abilities) {
  const source=q.provider==='kugou'?'kg':q.provider;
  const available=abilities[source] || [];
  const rank={standard:0,high:1,lossless:3}[q.quality];
  const type=qualities.slice(0,rank+1).reverse().find(t=>available.includes(t));
  if (!type) throw new Failure('lx-unsupported');
  const s=q.item;
  const songmid=source==='kg'?(s.audioId || s.id):s.id;
  const types=available.map(type=>({type}));
  const info={
    source,name:text(s.title),singer:text(s.artist),albumName:text(s.album),
    albumId:text(s.albumId),songmid,interval:[Math.floor((s.seconds||0)/60),String((s.seconds||0)%60).padStart(2,'0')].join(':'),
    types,_types:Object.fromEntries(types.map(t=>[t.type,t]))
  };
  if (source==='kg') Object.assign(info,{hash:s.id,album_audio_id:s.audioId,album_id:s.albumId});
  if (source==='tx') Object.assign(info,{songId:s.songId,strMediaMid:s.mediaId,mid:s.id});
  if (source==='mg') Object.assign(info,{copyrightId:s.id,contentId:s.contentId,songId:s.songId});
  return {source,action:'musicUrl',info:{type,musicInfo:info}};
}

async function run(q,net=transport) {
  if (typeof q.script!=='string' || !q.script.trim() || Buffer.byteLength(q.script)>1024*1024)
    throw new Failure('lx-invalid');
  const info=metadata(q.script);
  const module=await newQuickJSWASMModuleFromVariant(variant);
  const runtime=module.newRuntime();
  runtime.setMemoryLimit(32*1024*1024);
  runtime.setMaxStackSize(768*1024);
  const deadline=Date.now()+(q.op==='lx-info'?3500:24000);
  let slice=0;
  runtime.setInterruptHandler(()=>Date.now()>Math.min(deadline,slice));
  const context=runtime.newContext();
  const messages=[];
  let initialized=false, failedNetwork=false, requests=0, events=0;
  function expose(key,fn) {
    const value=context.newFunction(key,fn);
    context.setProp(context.global,key,value);
    value.dispose();
  }
  function evaluate(code) {
    const outcome=context.evalCode(code,'lx-source.js',{type:'global'});
    if (outcome.error) {
      outcome.error.dispose();
      throw new Failure(initialized?'lx-failed':'lx-invalid');
    }
    outcome.value.dispose();
  }
  function pump() {
    for (let i=0;i<128;i++) {
      const jobs=runtime.executePendingJobs(64);
      if (jobs.error) {jobs.error.dispose();break;}
      if (jobs.value<64) return;
    }
    throw new Failure('lx-invalid');
  }
  try {
    expose('__post',value=>{
      if (messages.length>32 || context.typeof(value)!=='string') return;
      const str=context.getString(value);
      if (str.length>524288) return;
      try {
        const event=JSON.parse(str);
        if(event?.kind==='cancel') {
          const i=messages.findIndex(m=>(m?.kind==='http' || m?.kind==='timer') && m.key===event.key);
          if(i>=0) messages.splice(i,1);
        } else messages.push(event);
      } catch { /* ignore malformed messages */ }
    });
    expose('__convert',(...args)=>{
      if (args.length!==3 || args.some(v=>context.typeof(v)!=='string')) return;
      try {return context.newString(convert(...args.map(v=>context.getString(v))));} catch {return;}
    });
    slice=Date.now()+1500;
    evaluate('globalThis.__scriptInfo='+JSON.stringify({...info,rawScript:q.script})+';');
    evaluate(bootstrap);
    evaluate(q.script);
    while (++events<64 && Date.now()<deadline) {
      pump();
      const message=messages.shift();
      if (!message) break;
      if (message.kind==='inited' && !initialized) {
        const abilities=supported(message.data);
        if (!Object.keys(abilities).length) throw new Failure('lx-unsupported');
        evaluate('__checkHandler()');
        if (q.op==='lx-info') return {info,abilities};
        const params=parameters(q,abilities);
        initialized=true;
        info.quality=qualityNames[qualities.indexOf(params.info.type)];
        evaluate('__request('+JSON.stringify(params)+')');
      } else if (message.kind==='timer' || message.kind==='http') {
        const reply={key:message.key};
        if (message.kind==='timer') {
          await wait(Math.max(0,Math.min(2000,Number(message.delay)||0)));
        } else if (q.op==='lx-info') {
          reply.error='Network disabled during import';
        } else {
          if (++requests>8) throw new Failure('lx-network');
          try {reply.response=await net.http(message);}
          catch {failedNetwork=true;reply.error='Network request failed';}
        }
        slice=Date.now()+1000;
        evaluate('__reply('+JSON.stringify(reply)+')');
      } else if (initialized && message.kind==='resolved') {
        const url=mediaUrl(typeof message.data==='string'?message.data:message.data?.url);
        if (!url?.startsWith('https://')) throw new Failure('lx-failed');
        try {await net.publicAddress(url);} catch {throw new Failure('lx-network');}
        return {url,quality:info.quality,custom:true};
      } else if (message.kind==='failed') break;
    }
    throw new Failure(failedNetwork?'lx-network':initialized?'lx-failed':'lx-invalid');
  } catch (e) {
    throw e instanceof Failure ? e : new Failure('lx-invalid');
  } finally {
    context.dispose();
    runtime.dispose();
  }
}
module.exports={run};
