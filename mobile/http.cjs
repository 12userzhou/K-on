'use strict';
// Limited Axios adapter for the KuGou and Migu modules selected by bundle.cjs.
const {transport}=require('./runtime.cjs');
function create() {
  const hooks={};
  async function send(options) {
    let args={...options,headers:new Headers(options.headers)};
    if(hooks.request) args=hooks.request(args);
    const url=new URL(args.url,args.baseURL);
    for(const [k,v] of Object.entries(args.params||{}))
      if(v!=null) url.searchParams.set(k,String(v));
    let body=args.data;
    if(body && typeof body==='object' && !Buffer.isBuffer(body) && !(body instanceof URLSearchParams)) {
      if(!args.headers.has('content-type')) args.headers.set('content-type','application/json');
      body=JSON.stringify(body);
    }
    const {bytes,headers,status,cookies}=transport(url,{...args,body,redirect:'manual'});
    if(status>=300 && status<400 && !args.validateStatus?.(status)) throw new Error('redirect');
    headers['set-cookie']=cookies;
    let data=bytes;
    if(args.responseType!=='arraybuffer') {
      data=bytes.toString();
      if(args.responseType!=='text') try {data=JSON.parse(data);} catch {}
    }
    const response={status,headers,data};
    if(status>=400 && !args.validateStatus?.(status)) throw {response};
    return hooks.response?hooks.response(response):response;
  }
  send.request=send;
  send.get=(url,options)=>send({...options,method:'GET',url});
  send.post=(url,data,options)=>send({...options,method:'POST',url,data});
  send.create=create;
  send.interceptors={request:{use(fn){hooks.request=fn;}},response:{use(fn){hooks.response=fn;}}};
  return send;
}
module.exports=create();
