'use strict';
const runtime=require('./runtime.cjs');
const send=data=>__native('message',JSON.stringify(data));
async function grant(clientId) {
  const data=JSON.parse(__native('spotify',clientId));
  if(!data.code) throw new (require('../service/catalog.cjs').Failure)(data.error||'spotify-grant');
  return data;
}
globalThis.startRequest=async q=>{
  try {
    runtime.setup(q.provider);
    const data=['spotify-login','spotify-refresh'].includes(q.op)?await require('../service/spotify.cjs').signIn(q,send,{grant}):
      await require('../service/providers.cjs').run(q,send,{appLogin:true});
    send({ok:true,...data});
  } catch(e) {
    const code=/^[a-z-]{1,40}$/.test(e?.code)?e.code:'internal';
    const reply={ok:false,code};
    if(code==='multi-account' && Array.isArray(e.choices)) reply.choices=e.choices;
    if(code==='refused' && /^\d{1,10}$/.test(e.message)) reply.number=e.message;
    send(reply);
  }
};
