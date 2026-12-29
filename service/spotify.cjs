'use strict';
// The browser grant and bearer stay in this worker. Only the account helper
// receives the renewal grant for device-local protected storage.
const {createServer}=require('node:http');
const {randomBytes,createHash}=require('node:crypto');
const {Failure,text}=require('./catalog.cjs');

const host='127.0.0.1';
const path='/callback';
const accounts='https://accounts.spotify.com';
const fail=code=>new Failure(code);

function waitForGrant(clientId,send,timeout,port) {
  const verifier=randomBytes(64).toString('base64url');
  const challenge=createHash('sha256').update(verifier).digest('base64url');
  const state=randomBytes(32).toString('base64url');
  return new Promise((resolve,reject)=>{
    let origin,done=false,accepted=false;
    const server=createServer({maxHeaderSize:16384,headersTimeout:5000,requestTimeout:5000},(req,res)=>{
      const answer=(status,message)=>{
        res.writeHead(status,{'Content-Type':'text/plain; charset=utf-8','Cache-Control':'no-store',
          'Referrer-Policy':'no-referrer','Content-Security-Policy':"default-src 'none'",
          'X-Content-Type-Options':'nosniff',Connection:'close'});
        res.end(message);
      };
      if(done || accepted || req.method!=='GET' || req.socket.remoteAddress!==host ||
          'http://'+req.headers.host!==origin || !req.url.startsWith(path+'?'))
        return answer(404,'无效请求。');
      const params=new URLSearchParams(req.url.slice(path.length+1));
      const codes=params.getAll('code'),errors=params.getAll('error');
      if(params.getAll('state').length!==1 || params.get('state')!==state ||
         codes.length+errors.length!==1 || (codes.length && !/^[\x21-\x7e]{1,4096}$/.test(codes[0])))
        return answer(400,'授权信息不匹配，请回到轻音重试。');
      accepted=true;
      // Do not tear down the callback socket until the acknowledgement is sent.
      res.once('finish',()=>{
        if(errors.length) finish(fail(errors[0]==='access_denied'?'spotify-denied':'spotify-grant'));
        else finish(null,{code:codes[0],redirect:origin+path,verifier});
      });
      res.once('close',()=>{if(!res.writableFinished) finish(fail('spotify-grant'));});
      answer(200,'已收到 Spotify 授权结果。请关闭本页，返回轻音查看。');
    });
    const timer=setTimeout(()=>finish(fail('spotify-expired')),timeout);
    function finish(error,value) {
      if(done) return;
      done=true;
      clearTimeout(timer);
      server.close();
      server.closeAllConnections();
      if(error) reject(error);
      else resolve(value);
    }
    server.maxConnections=8;
    server.on('error',()=>finish(fail('spotify-bind')));
    server.listen({host,port,exclusive:true},()=>{
      if(done) return;
      origin='http://'+host+':'+server.address().port;
      // No private scopes. The profile call needs only the public identity.
      const params=new URLSearchParams({client_id:clientId,response_type:'code',redirect_uri:origin+path,
        state,code_challenge_method:'S256',code_challenge:challenge,show_dialog:'true'});
      send({event:'authorize',url:accounts+'/authorize?'+params});
    });
  });
}

async function json(fetcher,url,options) {
  const response=await fetcher(url,{...options,signal:AbortSignal.timeout(12000),redirect:'error'});
  if(response.status===429) throw fail('rate-limited');
  if(response.status===403) throw fail('spotify-forbidden');
  if([400,401].includes(response.status)) throw fail('spotify-grant');
  if(response.status!==200) throw fail('network');
  let size=0;
  const parts=[];
  for await (const chunk of response.body) {
    size+=chunk.length;
    if(size>65536) throw fail('invalid-response');
    parts.push(chunk);
  }
  try {return JSON.parse(Buffer.concat(parts).toString('utf8'));}
  catch {throw fail('invalid-response');}
}

// Register the loopback URI without a port. The OS assigns one per grant.
async function signIn(q,send,{fetcher=fetch,timeout=300000,port=0,grant=waitForGrant}={}) {
  const refresh=q.op==='spotify-refresh';
  const validRefresh=value=>typeof value==='string' && /^[\x21-\x7e]{1,8192}$/.test(value);
  if((refresh?!validRefresh(q.refresh):q.op!=='spotify-login') || q.provider!=='spotify' || typeof q.clientId!=='string' ||
      !/^[a-z0-9]{32}$/i.test(q.clientId) || Object.keys(q).some(k=>!['clientId','op','provider'].includes(k) && !(refresh && k==='refresh')))
    throw fail('invalid');
  const form={client_id:q.clientId};
  if(refresh) Object.assign(form,{grant_type:'refresh_token',refresh_token:q.refresh});
  else {
    const {code,redirect,verifier}=await grant(q.clientId,send,timeout,port);
    Object.assign(form,{grant_type:'authorization_code',code,redirect_uri:redirect,code_verifier:verifier});
  }
  try {
    const token=await json(fetcher,accounts+'/api/token',{
      method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},
      body:new URLSearchParams(form)
    });
    if(token?.token_type!=='Bearer' || typeof token.access_token!=='string' ||
        !/^[\x21-\x7e]{1,8192}$/.test(token.access_token) ||
        !Number.isSafeInteger(token.expires_in) || token.expires_in<1) throw fail('invalid-response');
    const profile=await json(fetcher,'https://api.spotify.com/v1/me',{
      headers:{Authorization:'Bearer '+token.access_token}
    });
    if(typeof (profile?.account_id || profile?.id)!=='string' || !(profile.account_id || profile.id))
      throw fail('invalid-response');
    const name=typeof profile.display_name==='string'?text(profile.display_name).slice(0,80):'';
    const result={name:name || 'Spotify 用户',expiresIn:Math.min(token.expires_in,3600)};
    // Return only the renewal grant to the private account helper, never the access token.
    const renewal=token.refresh_token ?? (refresh?q.refresh:null);
    if(validRefresh(renewal)) result.session={clientId:q.clientId,refresh:renewal};
    return result;
  } catch (err) {
    throw err instanceof Failure?err:fail('network');
  }
}
module.exports={signIn};
