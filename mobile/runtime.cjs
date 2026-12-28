'use strict';
// A small subset of SDK dependencies. Host calls are synchronous on a worker
// thread with cancelable I/O. No file access or process environment is exposed.
const {Buffer}=require('buffer/');
const URL=require('core-js-pure/actual/url');
const URLSearchParams=require('core-js-pure/actual/url-search-params');
const QR=require('qrcode/lib/core/qrcode.js');
function randomBytes(size) {
  if(!Number.isInteger(size) || size<0 || size>65536) throw new Error();
  return Buffer.from(__native('random',String(size)),'base64');
}
function createHash(algorithm) {
  const chunks=[];
  return {
    update(value,enc) {chunks.push(Buffer.from(value,enc));return this;},
    digest(encoding) {
      const data=Buffer.from(__native('hash',String(algorithm),Buffer.concat(chunks).toString('base64')),'base64');
      return encoding?data.toString(encoding):data;
    }
  };
}
function codec(op,bytes,bound) {
  return Buffer.from(__native(op,Buffer.from(bytes).toString('base64'),String(bound?.maxOutputLength||8388608)),'base64');
}
async function toDataURL(content) {
  const {data}=QR.create(String(content)).modules;
  const png=__native('qr',Buffer.from(data).toString('base64'));
  return 'data:image/png;base64,'+png;
}
function request(url,options,onResponse) {
  // Node https request shape used by the Bodian SDK. Host enforces the
  // timeout and response limit even if JavaScript has not yielded.
  const headers={},events={};
  return {
    setHeader(k,v){headers[k]=v;},on(k,fn){events[k]=fn;},destroy(){},
    end(body) {
      try {
        const result=transport(url,{...options,headers,body});
        const cb={};
        onResponse({statusCode:result.status,headers:result.headers,on(k,fn){cb[k]=fn;}});
        cb.data?.(result.bytes);cb.end?.();
      } catch {events.error?.();}
    }
  };
}
function transport(value,options={},pinned='') {
  const url=new URL(String(value));
  const method=String(options.method||'GET').toUpperCase();
  const headers=Object.fromEntries(new Headers(options.headers).entries());
  let body=options.body;
  if(body instanceof URLSearchParams) {
    headers['content-type']??='application/x-www-form-urlencoded;charset=UTF-8';
    body=body.toString();
  }
  const data=body==null?'':Buffer.from(body).toString('base64');
  const r=JSON.parse(__native('http',JSON.stringify({url:url.href,method,headers,data,pinned,
    timeout:options.signal?.timeout||options.timeout||12500})));
  if(!r.status) throw new Error('connection failed');
  if(r.status>=300 && r.status<400 && options.redirect!=='manual') throw new Error('redirect');
  const bytes=Buffer.from(r.body,'base64');
  return {status:r.status,headers:r.headers,bytes,cookies:r.cookies};
}
class Headers {
  constructor(source={}) {
    this.values=new Map();
    for(const [key,v] of source instanceof Headers?source.entries():Array.isArray(source)?source:Object.entries(source||{}))
      if(v!=null) this.set(key,v);
  }
  get(k){return this.values.get(String(k).toLowerCase())??null;}
  set(k,v){this.values.set(String(k).toLowerCase(),String(v));}
  has(k){return this.values.has(String(k).toLowerCase());}
  forEach(fn){this.values.forEach(fn);}
  getSetCookie(){return this.cookies||[];}
  entries(){return this.values.entries();}
  [Symbol.iterator](){return this.entries();}
}
async function fetch(url,options) {
  const {status,headers,bytes,cookies}=transport(url,options);
  const hh=new Headers(headers);
  hh.cookies=cookies;
  return {status,ok:status>=200&&status<300,headers:hh,
    body:{async *[Symbol.asyncIterator](){yield bytes;},cancel:async()=>{}},
    json:async()=>JSON.parse(bytes.toString()),text:async()=>bytes.toString(),
    arrayBuffer:async()=>bytes.buffer.slice(bytes.byteOffset,bytes.byteOffset+bytes.byteLength)};
}
async function delay(ms){__native('wait',String(ms));}
function setup(provider) {
  const timers=new Map();
  let id=0;
  const original=Buffer.prototype.toString;
  Buffer.prototype.toString=function(encoding,...args) {
    if(encoding==='base64url') return original.call(this,'base64',...args).replace(/\+/g,'-').replace(/\//g,'_').replace(/=+$/,'');
    return original.call(this,encoding,...args);
  };
  Object.assign(globalThis,{
    Buffer,URL,URLSearchParams,Headers,fetch,self:globalThis,window:globalThis,
    process:{env:{platform:provider==='kg'?'lite':''},argv:[],nextTick:fn=>Promise.resolve().then(fn)},
    console:{log(){},info(){},debug(){},error(){},warn(){}},
    crypto:{getRandomValues:out=>{out.set(randomBytes(out.length));return out;}},
    TextEncoder:class {encode(str=''){return new Uint8Array(Buffer.from(str));}},
    TextDecoder:class {decode(data){return Buffer.from(data).toString();}},
    btoa:s=>Buffer.from(s,'latin1').toString('base64'),
    atob:s=>Buffer.from(s,'base64').toString('latin1'),
    AbortSignal:{timeout:timeout=>({timeout})},AbortController:class {signal={}; abort(){}},
    setTimeout:(fn,ms,...args)=>{timers.set(++id,{due:Date.now()+ms,fn,args});return id;},
    clearTimeout:key=>timers.delete(key),
    __pump:()=>{
      if(!timers.size) return false;
      const [key,next]=[...timers].sort((a,b)=>a[1].due-b[1].due)[0];
      timers.delete(key);
      __native('wait',String(Math.max(0,next.due-Date.now())));
      next.fn(...next.args);
      return true;
    }
  });
}
module.exports={setup,URL,URLSearchParams,request,transport,randomBytes,createHash,toDataURL,
  setTimeout:delay,constants:{},inflateSync:(data,opt)=>codec('inflate',data,opt),
  gunzipSync:(data,opt)=>codec('inflate',data,opt),deflateSync:(data,opt)=>codec('deflate',data,opt)};
