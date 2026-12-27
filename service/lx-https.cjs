'use strict';
// Scripts and explicit source downloads. Provider APIs use their own fixed endpoints.
const https=require('node:https');
const {isUtf8}=require('node:buffer');
const {lookup}=require('node:dns').promises;
const {gunzipSync,inflateSync,brotliDecompressSync}=require('node:zlib');
const ipaddr=require('ipaddr.js');
const {Failure,mediaUrl}=require('./catalog.cjs');

const maxBody=1024*1024;
const fail=()=>new Failure('lx-network');
async function publicAddress(url) {
  const parsed=new URL(url);
  if (parsed.protocol!=='https:' || !mediaUrl(url)) throw fail();
  const answers=await lookup(parsed.hostname,{all:true});
  if (!answers.length || answers.some(({address})=>ipaddr.process(address).range()!=='unicast')) throw fail();
  return answers.find(a=>a.family===4) || answers[0];
}
async function http({url,options={}},binary=false) {
  if (typeof url!=='string') throw fail();
  const address=await publicAddress(url);
  const method=String(options.method || 'GET').toUpperCase();
  if (!['GET','POST','HEAD','PUT','DELETE','PATCH'].includes(method)) throw fail();
  const headers={'accept-encoding':'identity'};
  for (const [key,value] of Object.entries(options.headers || {})) {
    if (/^(host|connection|content-length|transfer-encoding|upgrade|proxy-.*|accept-encoding|expect|te|trailer)$/i.test(key)) continue;
    if (typeof value==='string' && key.length<128 && value.length<=8192) headers[key.toLowerCase()]=value;
  }
  let body=options.body;
  if(options.formData) {
    const form=new FormData();
    for(const [key,value] of Object.entries(options.formData)) {
      if(typeof value==='object' || typeof value==='function') throw fail();
      form.append(key,String(value));
    }
    // Use Node's serializer without making a second request or reading local files.
    const encoded=new Response(form);
    headers['content-type']=encoded.headers.get('content-type');
    body=Buffer.from(await encoded.arrayBuffer());
  } else if (options.form) {
    headers['content-type']='application/x-www-form-urlencoded';
    body=new URLSearchParams(options.form).toString();
  } else if (body && typeof body==='object') {
    headers['content-type'] ??= 'application/json';
    body=JSON.stringify(body);
  }
  if (body!=null && ((typeof body!=='string' && !Buffer.isBuffer(body)) || Buffer.byteLength(body)>262144)) throw fail();
  const timeout=Math.min(10000,Math.max(500,Number(options.timeout) || 8000));
  return new Promise((resolve,reject)=>{
    const req=https.request(url,{method,headers,agent:false,autoSelectFamily:false,
      signal:AbortSignal.timeout(Math.round(timeout)),
      // Use the same checked address for this connection. TLS still verifies the original hostname.
      lookup:(_host,_opts,cb)=>cb(null,address.address,address.family)
    }, res=>{
      const chunks=[];
      let count=0;
      res.on('data',chunk=>{
        count+=chunk.length;
        if (count>maxBody) return res.destroy(fail());
        chunks.push(chunk);
      });
      res.on('error',reject);
      res.on('end',()=>{
        try {
          let raw=Buffer.concat(chunks);
          const encoding=res.headers['content-encoding'];
          const inflate={gzip:gunzipSync,deflate:inflateSync,br:brotliDecompressSync}[encoding];
          if (inflate) raw=inflate(raw,{maxOutputLength:maxBody});
          if (binary) {
            if (encoding && encoding!=='identity' && !inflate) throw fail();
            resolve({statusCode:res.statusCode,location:res.headers.location,raw});
            return;
          }
          let payload=raw.toString('utf8');
          if (options.json!==false) {
            try { payload=JSON.parse(payload); } catch { /* plain text */ }
          }
          const headers={...res.headers};
          delete headers['set-cookie'];
          resolve({statusCode:res.statusCode,statusMessage:res.statusMessage,headers,body:payload});
        } catch {reject(fail());}
      });
    });
    req.on('error',reject);
    req.end(body ?? undefined);
  });
}
// Every hop goes through the same address check and pinned HTTPS connection.
// Do not forward cookies, the referring URL or user-provided request options.
async function download(link,get=http) {
  let bytes;
  try {
    for (let hop=0;hop<=3;hop++) {
      if (typeof link!=='string' || link.length>4096 || !/^https:\/\//i.test(link) ||
          /[\s\\#]/.test(link) || !mediaUrl(link)) throw fail();
      const {statusCode,location,raw}=await get({url:link},true);
      if ([301,302,303,307,308].includes(statusCode) && location) {
        link=new URL(location,link).href;
        continue;
      }
      if (statusCode!==200) throw fail();
      bytes=raw;
      break;
    }
  } catch { throw fail(); }
  if (!bytes) throw fail();
  if (!bytes.length || bytes.length>maxBody || !isUtf8(bytes)) throw new Failure('lx-invalid');
  return bytes;
}
module.exports={http,publicAddress,download};
