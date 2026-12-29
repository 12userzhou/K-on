'use strict';
const test=require('node:test');
const assert=require('node:assert/strict');
const {createHash}=require('node:crypto');
const {createServer,get}=require('node:http');
const {once}=require('node:events');
const {spawnSync}=require('node:child_process');
const {signIn}=require('../service/spotify.cjs');

const request={provider:'spotify',op:'spotify-login',clientId:'a'.repeat(32)};
const token={token_type:'Bearer',access_token:'test-only',refresh_token:'unused',expires_in:5000};
const profile={id:'user',display_name:'模拟账号',email:'excluded'};

// Only the loopback connection is real. No sample credentials leave the test process.
async function start(replies,timeout=3000) {
  const calls=[];
  const event=Promise.withResolvers();
  const fetcher=async(url,options)=>{
    calls.push({url,...options});
    const reply=replies.shift();
    if(reply instanceof Error) throw reply;
    return reply instanceof Response?reply:Response.json(reply);
  };
  const result=signIn(request,event.resolve,{fetcher,timeout});
  result.catch(event.reject);
  const message=await event.promise;
  assert.equal(message.event,'authorize');
  const url=new URL(message.url);
  assert.equal(url.origin+url.pathname,'https://accounts.spotify.com/authorize');
  const params=url.searchParams;
  const redirect=params.get('redirect_uri');
  assert.match(redirect,/^http:\/\/127\.0\.0\.1:\d+\/callback$/);
  const state=params.get('state');
  const callback=async(query,options,base=redirect)=>{
    const res=await fetch(base+'?'+new URLSearchParams({state,...query}),{...options,redirect:'error',
      signal:AbortSignal.timeout(2000)});
    assert.equal(res.headers.get('cache-control'),'no-store');
    const body=await res.text();
    assert.ok(!body.includes(state) && !body.includes('sample-code'));
    return res.status;
  };
  return {params,redirect,state,callback,calls,result};
}

test('PKCE consent, rejection of mismatched callbacks, one-use grant and minimal profile',async()=>{
  const {params,redirect,state,callback,calls,result}=await start([token,profile]);
  assert.match(state,/^[\w-]{43}$/);
  assert.equal(params.get('response_type'),'code');
  assert.equal(params.get('client_id'),request.clientId);
  assert.equal(params.get('code_challenge_method'),'S256');
  for(const k of ['client_secret','code_verifier','scope']) assert.ok(!params.has(k));
  assert.equal(await callback({code:'sample-code',state:'wrong'}),400);
  assert.equal(await callback({code:'sample-code',error:'bad'}),400);
  assert.equal(await callback({code:'sample-code'},{method:'POST'}),404);
  assert.equal(await callback({code:'sample-code'},{},redirect+'-other'),404);
  const badHost=await new Promise((resolve,reject)=>{
    get(redirect+'?state='+state+'&code=a',{headers:{host:'example.invalid'},signal:AbortSignal.timeout(2000)},res=>{
      res.resume();
      resolve(res.statusCode);
    }).on('error',reject);
  });
  assert.equal(badHost,404);
  for (const suffix of ['&code=a&code=b','&state='+state+'&code=a','&error=x&error=y','&code=']) {
    const duplicate=await fetch(redirect+'?state='+state+suffix);
    assert.equal(duplicate.status,400);
    await duplicate.text();
  }
  assert.equal(calls.length,0);
  assert.equal(await callback({code:'sample-code'}),200);
  assert.deepEqual(await result,{name:'模拟账号',expiresIn:3600,session:{clientId:request.clientId,refresh:'unused'}});
  assert.equal(calls.length,2);
  const [first,second]=calls;
  assert.equal(first.url,'https://accounts.spotify.com/api/token');
  assert.equal(first.method,'POST');
  assert.equal(first.redirect,'error');
  assert.equal(first.body.get('code'),'sample-code');
  assert.equal(first.body.get('grant_type'),'authorization_code');
  assert.equal(first.body.get('redirect_uri'),redirect);
  assert.equal(first.body.get('client_id'),request.clientId);
  assert.ok(!first.body.has('client_secret'));
  const verifier=first.body.get('code_verifier');
  assert.match(verifier,/^[\w-]{43,128}$/);
  assert.equal(createHash('sha256').update(verifier).digest('base64url'),params.get('code_challenge'));
  assert.equal(second.url,'https://api.spotify.com/v1/me');
  assert.equal(second.redirect,'error');
  assert.deepEqual(second.headers,{Authorization:'Bearer '+token.access_token});
  await assert.rejects(callback({code:'sample-code'}));
});

test('distinct browser requests, no display name, explicit denial and timeout',async()=>{
  const a=await start([{...token,expires_in:42},{account_id:'example',display_name:null}]);
  const b=await start([]);
  assert.notEqual(a.redirect,b.redirect);
  assert.notEqual(a.state,b.state);
  assert.notEqual(a.params.get('code_challenge'),b.params.get('code_challenge'));
  assert.equal(await a.callback({code:'sample-code'}),200);
  assert.deepEqual(await a.result,{name:'Spotify 用户',expiresIn:42,session:{clientId:request.clientId,refresh:'unused'}});
  const denied=assert.rejects(b.result,{code:'spotify-denied'});
  assert.equal(await b.callback({error:'access_denied'}),200);
  await denied;
  assert.equal(b.calls.length,0);
  await assert.rejects(signIn(request,()=>{},{port:0,timeout:30}),{code:'spotify-expired'});
});

test('failure responses never echo API data, code or token',async()=>{
  for(const [replies,code] of [
    [[new Response('private',{status:400})],'spotify-grant'],
    [[token,new Response('private',{status:403})],'spotify-forbidden'],
    [[token,new Response('',{status:429})],'rate-limited'],
    [[{...token,access_token:''}],'invalid-response'],
    [[token,{}],'invalid-response'],
    [[token,new Response('x'.repeat(65537))],'invalid-response'],
    [[new Error('private')],'network']
  ]) {
    const {result,callback}=await start(replies);
    const check=assert.rejects(result,{code,message:''});
    await callback({code:'sample-code'});
    await check;
  }
});

test('busy port, invalid input, and worker output isolation',async t=>{
  const server=createServer().listen(0,'127.0.0.1');
  t.after(()=>server.close());
  await once(server,'listening');
  await assert.rejects(signIn(request,()=>{},{port:server.address().port}),{code:'spotify-bind'});
  for(const extra of [{clientId:''},{provider:'kg'},{auth:{}},{client_secret:'private'},{device:'x'},{port:5678}])
    await assert.rejects(signIn({...request,...extra},()=>{}),{code:'invalid'});
  const worker=spawnSync(process.execPath,[require.resolve('../service/worker.cjs')],{
    input:JSON.stringify({...request,auth:'private'}),encoding:'utf8',timeout:3000});
  assert.equal(worker.status,0);
  assert.equal(worker.stderr,'');
  assert.deepEqual(JSON.parse(worker.stdout),{ok:false,code:'invalid',number:''});
});

test('renew privately without opening a browser, rotate or retain the grant',async()=>{
  const query={...request,op:'spotify-refresh',refresh:'old'};
  for(const refresh_token of ['new',undefined]) {
    const calls=[];
    const fetcher=async(url,options)=>{
      calls.push(options);
      return Response.json(calls.length===1?{...token,refresh_token}:profile);
    };
    const result=await signIn(query,()=>assert.fail('unexpected browser event'),{fetcher});
    assert.deepEqual(Object.fromEntries(calls[0].body),{
      client_id:request.clientId,grant_type:'refresh_token',refresh_token:'old'});
    assert.deepEqual(result,{name:'模拟账号',expiresIn:3600,
      session:{clientId:request.clientId,refresh:refresh_token??'old'}});
    assert.equal(calls.length,2);
  }
  for(const refresh of ['',null,{},'invalid value','x'.repeat(8193)])
    await assert.rejects(signIn({...query,refresh},()=>{}),{code:'invalid'});
  await assert.rejects(signIn(query,()=>{},{fetcher:async()=>new Response('',{status:400})}),
                       {code:'spotify-grant'});
});
