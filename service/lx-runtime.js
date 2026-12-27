// Loaded as source inside a fresh QuickJS context. This file is never run by Node.
((post, convert, scriptInfo) => {
  'use strict';
  const handlers = new Map(), callbacks = new Map();
  const eventNames = Object.freeze({request:'request',inited:'inited',updateAlert:'updateAlert'});
  let id=0;
  const bytes = value => Array.from(value instanceof ArrayBuffer ? new Uint8Array(value) : value);
  const buffer = {
    from(value,encoding='utf8') {
      if (typeof value!=='string') return new Uint8Array(value);
      return new Uint8Array(JSON.parse(convert('decode',value,encoding)));
    },
    bufToString(value,encoding='utf8') {return convert('encode',JSON.stringify(bytes(value)),encoding);}
  };
  const crypto = {
    md5(value) {return convert('md5',String(value),'');},
    randomBytes(size) {return buffer.from(convert('random',String(size),''),'base64');}
  };
  const codec=async (operation,value)=>{
    const output=convert(operation,buffer.bufToString(value,'base64'),'base64');
    if(typeof output!=='string') throw new Error('Invalid compressed data');
    return buffer.from(output,'base64');
  };
  const zlib={inflate:value=>codec('inflate',value),deflate:value=>codec('deflate',value)};
  const utils={buffer,crypto,zlib};
  const on=(event,handler)=>{
    if (event==='request' && typeof handler==='function') handlers.set(event,handler);
  };
  const send=(event,data)=>{
    if (event==='inited') post(JSON.stringify({kind:'inited',data}));
    return Promise.resolve();
  };
  const request=(url,options,callback)=>{
    if (typeof options==='function') {callback=options;options={};}
    const key=++id;
    callbacks.set(key,callback);
    post(JSON.stringify({kind:'http',key,url,options:options || {}}));
    return ()=>{
      if(callbacks.delete(key)) post(JSON.stringify({kind:'cancel',key}));
    };
  };
  globalThis.window=globalThis;
  globalThis.self=globalThis;
  globalThis.console={log(){},warn(){},error(){},info(){},debug(){}};
  globalThis.btoa=s=>buffer.bufToString(buffer.from(s,'latin1'),'base64');
  globalThis.atob=s=>buffer.bufToString(buffer.from(s,'base64'),'latin1');
  globalThis.setTimeout=(fn,delay,...args)=>{
    const key=++id;
    callbacks.set(key,()=>fn(...args));
    post(JSON.stringify({kind:'timer',key,delay}));
    return key;
  };
  globalThis.clearTimeout=key=>{
    if(callbacks.delete(key)) post(JSON.stringify({kind:'cancel',key}));
  };
  globalThis.lx=Object.freeze({env:'desktop',version:'2.0.0',currentScriptInfo:scriptInfo,
      EVENT_NAMES:eventNames,on,send,request,utils});
  globalThis.__checkHandler=()=>{
    if (!handlers.has('request')) throw new Error('missing request handler');
  };
  globalThis.__reply=({key,error,response})=>{
    const callback=callbacks.get(key);
    callbacks.delete(key);
    if (callback) callback(error ? new Error(error) : null,response,response?.body);
  };
  globalThis.__request=params=>{
    const handler=handlers.get('request');
    if (!handler) throw new Error('missing request handler');
    Promise.resolve(handler(params)).then(data=>{
      post(JSON.stringify({kind:'resolved',data}));
    },()=>post(JSON.stringify({kind:'failed'})));
  };
})(__post, __convert, __scriptInfo);
delete globalThis.__post;
delete globalThis.__convert;
delete globalThis.__scriptInfo;
