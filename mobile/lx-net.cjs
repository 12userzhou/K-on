'use strict';
const {transport,randomBytes}=require('./runtime.cjs');
const {Failure,mediaUrl}=require('../service/catalog.cjs');
const ipaddr=require('ipaddr.js');
const fail=()=>{throw new Failure('lx-network');};
function publicAddress(url) {
  if(!mediaUrl(url) || new URL(url).protocol!=='https:') fail();
  const answers=JSON.parse(__native('lookup',new URL(url).hostname));
  if(!answers.length || answers.some(ip=>ipaddr.process(ip).range()!=='unicast')) fail();
  return answers.find(ip=>ipaddr.process(ip).kind()==='ipv4')||answers[0];
}
async function http({url,options={}},binary=false) {
  const pinned=publicAddress(url);
  const headers={};
  for(const [key,v] of Object.entries(options.headers||{})) {
    if(typeof v==='string' && key.length<128 && v.length<=8192) headers[key.toLowerCase()]=v;
  }
  let body=options.body;
  if(options.formData) {
    const boundary='----qingyin'+randomBytes(12).toString('hex');
    headers['content-type']='multipart/form-data; boundary='+boundary;
    body='';
    for(const [key,v] of Object.entries(options.formData)) {
      if(typeof v==='object' || /[\r\n"]/.test(key)) fail();
      body+='--'+boundary+'\r\nContent-Disposition: form-data; name="'+key+'"\r\n\r\n'+String(v)+'\r\n';
    }
    body+='--'+boundary+'--\r\n';
  } else if(options.form) {
    body=new URLSearchParams(options.form).toString();
    headers['content-type']='application/x-www-form-urlencoded';
  } else if(body && typeof body==='object') {
    body=JSON.stringify(body);
    headers['content-type']??='application/json';
  }
  if(body!=null && (typeof body!=='string' || Buffer.byteLength(body)>262144)) fail();
  const opts={headers,body,method:options.method||'GET',timeout:Math.min(10000,+options.timeout||8000),redirect:'manual'};
  const r=transport(url,opts,pinned);
  if(binary) return {statusCode:r.status,raw:r.bytes,location:r.headers.location};
  let payload=r.bytes.toString('utf8');
  if(options.json!==false) try {payload=JSON.parse(payload);} catch {}
  delete r.headers['set-cookie'];
  return {statusCode:r.status,headers:r.headers,body:payload};
}
async function download(url) {
  try {
    for(let i=0;i<=3;i++) {
      if(typeof url!=='string' || url.length>4096 || /[\s\\#]/.test(url) || !/^https:\/\//i.test(url)) fail();
      const {raw,statusCode,location}=await http({url},true);
      if([301,302,303,307,308].includes(statusCode) && location) {
        url=new URL(location,url).href;
        continue;
      }
      if(statusCode!==200) fail();
      if(!raw.length || !Buffer.from(raw.toString('utf8')).equals(raw)) throw new Failure('lx-invalid');
      return raw;
    }
  } catch(e) {if(e.code==='lx-invalid') throw e;fail();}
  fail();
}
module.exports={http,publicAddress,download};
