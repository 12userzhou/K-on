'use strict';
const {test}=require('node:test');
const assert=require('node:assert/strict');
const {spawnSync}=require('node:child_process');
const {join}=require('node:path');
const {run,poll}=require('../service/providers.cjs');
const {kgAudio,kgSong,bdPlaylists,mediaUrl,page}=require('../service/catalog.cjs');
const lx=require('../service/lx.cjs');
const {publicAddress}=require('../service/lx-https.cjs');

const device='b'.repeat(32);
const qr='data:image/png;base64,dGVzdA==';
const url='https://audio.example.org/music.mp3';
const hash='A'.repeat(32);
const wait=async()=>{};
const auth={session:{token:'fixture',cookie:'session=fixture',uid:'123',uin:'456'}};
const call=(provider,op,extra={},clients={},send=()=>{})=>run(
  {provider,op,device,...extra},send,{wait,...clients});
function worker(value) {
  const p=spawnSync(process.execPath,[join(__dirname,'../service/worker.cjs')],{
    encoding:'utf8',timeout:8000,input:typeof value==='string'?value:JSON.stringify(value)
  });
  assert.equal(p.status,0);
  assert.equal(p.stderr,'');
  return JSON.parse(p.stdout);
}
const mockRequest=response=>async(url,p,r,cookie)=>{
  const d=response(new URL(url).pathname,p,cookie);
  return {data:d,cookies:d.cookies || []};
};

test('worker handles malformed requests, unsupported controls and no login without printing input',()=>{
  for(const input of ['{','null','x'.repeat(2*1024*1024+1),{}, {provider:'kg',device,op:'search',query:'  '},
    {provider:'kg',device,op:'search',query:'x',offset:-1},
    {provider:'bd',device,op:'audio',item:{provider:'kg',id:1},quality:'high'},
    {op:'lx-info',provider:'tx',script:'bad',auth}]) {
    assert.deepEqual(worker(input),{ok:false,code:'invalid',number:''});
  }
  for(const provider of ['bd','kg','tx','kugou','wy','bili'])
    assert.equal(worker({device,provider,op:'library'}).code,'auth-required');
});

test('QR state events arrive once, expiry and invalid images are handled',async()=>{
  const events=[], states=['waiting','scanned','scanned','confirmed'];
  await poll(qr,r=>events.push(r.event),async()=>states.shift(),wait);
  assert.deepEqual(events,['qr','scanned']);
  await assert.rejects(poll(qr,()=>{},async()=>'expired',wait),{code:'expired'});
  await assert.rejects(poll('http://invalid',()=>{},async()=>{},wait),{code:'invalid'});
});

test('filter non-audio, preview and denied tracks. Respect provider quality',()=>{
  for (const value of ['file:///track','http://localhost/x','https://127.0.0.1/a',
    'https://u:p@example.org/t','https://a.example.org:888/a','https://audio.example.org/a.m3u8',
    'https://a.example.org/t.KGM?x=1','data:audio/x-wav;base64,abc',''])
    assert.equal(mediaUrl(value),undefined);
  for(const rejected of [{fileSize:1024},{preview:1},{priv_status:-1},{is_trial:true},
    {extName:'mgg'},{fail_process:[1]}]) assert.equal(kgAudio({url,...rejected},'high',false),undefined);
  assert.equal(kgAudio({url},'high',true),undefined);
  assert.deepEqual(kgAudio({url,quality:'128'},'high',false),{url,quality:'standard'});
  assert.deepEqual(kgAudio({url:[url,'',''],priv_status:1},'lossless',true),{url,quality:'standard'});
  assert.equal(page([null],0,50,50).next,-1);
  assert.equal(page([null],50,200,50,{hasMore:true,nextOffset:50}).next,-1);
});

test('Kugou editions keep separate session state, play through membership and map errors',async()=>{
  for(const provider of ['kg','kugou']) {
    const kg={mid:id=>id,sdk:{
      register_dev:async({cookie})=>({body:{data:{dfid:cookie.KUGOU_API_PLATFORM}}}),
      login_qr_key:async()=>({body:{key:'sample'}}),
      login_qr_create:async()=>({body:{base64:qr}}),
      login_qr_check:async()=>({body:{data:{status:4,userid:1,token:'test',vip_token:'test'}}}),
      user_playlist:async()=>({body:{data:{info:[{global_collection_id:'1',name:'示例'}]}}}),
      playlist_track_all:async()=>({body:{data:{songs:[{hash,filename:'歌手 - 歌曲',timelen:184000}]}}}),
      song_url_new:async()=>({body:{data:{priv_status:1,url:[url,url+'?high']}}}),
      search:async({page})=>({body:{data:{total:150,lists:Array.from({length:50},(_,i)=>({
        FileHash:hash,SongName:'<em>样例</em> '+page+'-'+i,Singers:[{name:'演唱'}]}))}}})
    }};
    const {auth}=await call(provider,'login',{},{kg});
    assert.equal(auth.session.dfid,provider==='kg'?'lite':'pc');
    const lib=await call(provider,'library',{auth},{kg});
    const {items:[item]}=await call(provider,'tracks',{auth,item:lib.items[0]},{kg});
    assert.equal(item.seconds,184);
    assert.equal(item.artist,'歌手');
    assert.equal(item.provider,provider);
    const play=await call(provider,'audio',{auth,item,quality:'high'},{kg});
    assert.equal(play.url,url+'?high');
    const results=await call(provider,'search',{query:'测试',offset:50},{kg});
    assert.equal(results.items[0].title,'样例 2-0');
    assert.equal(results.next,100);
    for(const [reason,code] of [[{error_code:152},'auth-required'],[{ssaCode:1},'verify'],
      [{msg:'地区限制'},'region-restricted'],[{error_code:9},'refused'],[{},'network']]) {
      kg.sdk.search=async()=>{throw {body:reason};};
      await assert.rejects(call(provider,'search',{query:'测试'},{kg}),{code});
    }
  }
  assert.equal(kgSong({FileHash:'invalid',FileName:'sample'}),undefined);
});

test('Bodian QR session, library pagination, playlists, preview and region errors',async()=>{
  const data={liked:{id:1},owned:[{id:1},{id:2,name:'自建'}],
    collected:{playLists:[{id:3,name:'收藏'}],bodianPagination:{nextOffset:10,hasMore:true}}};
  const operations=[];
  const bd=({sessions})=>({request:async(name,p)=>{
    operations.push(name);
    if(name==='login_qr_check') sessions.set({uid:1,token:'fixture'});
    if(name==='audio' && p.quality==='lossless') return {ok:false,error:{code:'region-restricted'}};
    return {ok:true,data:({
      login_qr_key:{key:'dummy'},login_qr_create:{imageUrl:qr},login_qr_check:{state:'confirmed'},
      user_playlists:data,playlist_tracks:{list:[{id:7,name:'样例',artists:[{name:'测试'}]}]},
      search:{resultList:[{id:7,songName:'样例'}],bodianPagination:{hasMore:true,nextOffset:20}},
      audio:{url,quality:p.quality,preview:p.quality==='standard'}
    })[name]};
  }});
  const {auth}=await call('bd','login',{},{bd});
  assert.equal(operations.at(-1),'login_qr_cancel');
  const lib=await call('bd','library',{auth},{bd});
  assert.deepEqual(lib.items.map(v=>v.title),['我喜欢','自建','收藏']);
  assert.equal(lib.next,10);
  assert.equal(bdPlaylists(data,false).length,1);
  assert.equal((await call('bd','search',{query:'样例'},{bd})).next,20);
  const {items:[item]}=await call('bd','tracks',{item:lib.items[0],auth},{bd});
  assert.equal(item.artist,'测试');
  assert.equal((await call('bd','audio',{auth,item,quality:'high'},{bd})).url,url);
  for(const [quality,code] of [['standard','preview'],['lossless','region-restricted']])
    await assert.rejects(call('bd','audio',{auth,item,quality},{bd}),{code});
});

test('QQ Music two login methods, tracks and audio',async()=>{
  const qq={
    login_qr_create:async()=>({body:{qrimg:qr,qrsig:'dummy',ptqrtoken:'test',qrcodeID:'dummy'}}),
    login_qr_check:async p=>({body:{code:p.ptqrtoken==='test'?200:400,cookieStr:'sample',uin:123}}),
    user_playlist:async()=>({body:{code:200,data:{list:[{tid:321,dissname:'我喜欢'}]}}}),
    playlist_track_all:async()=>({body:{code:200,songs:[{mid:'abcd',name:'样例',singer:[{name:'歌手'}]}]}}),
    song_url:async()=>({body:{code:200,data:[{url}]}})
  };
  for(const loginMethod of ['qq','mobile']) {
    const {auth}=await call('tx','login',{loginMethod},{qq});
    const lib=await call('tx','library',{auth},{qq});
    const {items:[item]}=await call('tx','tracks',{auth,item:lib.items[0]},{qq});
    assert.equal(item.id,'abcd');
    assert.equal((await call('tx','audio',{auth,item,quality:'high'},{qq})).url,url);
  }
});

test('NetEase goes through QR confirmation, strips unrelated cookies, follows track IDs and rejects trials',async()=>{
  const request=mockRequest((path,p,cookie)=>{
    if(path.endsWith('/unikey')) return {code:200,unikey:'test'};
    if(path.endsWith('/client/login')) return {code:803,cookies:['MUSIC_U=sample; Secure','other=1']};
    if(cookie!=='MUSIC_U=sample') return {code:401};
    if(path.endsWith('/account/get')) return {code:200,account:{id:123}};
    if(path.endsWith('/user/playlist')) return {code:200,playlist:[{id:1,name:'歌单'}],more:true};
    if(path.endsWith('/playlist/detail')) return {code:200,playlist:{trackIds:[{id:2}]}};
    if(path.endsWith('/song/detail')) return {code:200,songs:[{id:2,name:'样例',ar:[{name:'歌手'}],dt:161000}]};
    return {code:200,data:[{url,br:128000,freeTrialInfo:p.br===999000?{}:null}]};
  });
  const {auth}=await call('wy','login',{},{request});
  assert.equal(auth.session.cookie,'MUSIC_U=sample');
  const lib=await call('wy','library',{auth},{request});
  assert.equal(lib.next,50);
  const {items:[item]}=await call('wy','tracks',{auth,item:lib.items[0]},{request});
  assert.equal(item.seconds,161);
  assert.equal((await call('wy','audio',{auth,item,quality:'high'},{request})).quality,'standard');
  await assert.rejects(call('wy','audio',{auth,item,quality:'lossless'},{request}),{code:'preview'});
});

test('Bilibili QR, music results, favourites, DASH audio and verification errors',async()=>{
  const track={title:'<em>音乐</em>',type:2,bvid:'BV12345678ab',duration:'03:22',cid:1};
  const request=mockRequest(path=>({
    code:0,cookies:['DedeUserID=123; Path=/','SESSDATA=test; Secure','other=1'],
    data:({'generate':{url:'https://passport.bilibili.com/login',qrcode_key:'test'},
      'poll':{code:0},'list-all':{list:[{id:1,title:'收藏'}]},list:{medias:[track],has_more:true},
      type:{result:[track],numPages:2},view:track,
      playurl:{dash:{audio:[{baseUrl:url,bandwidth:180000},{base_url:url+'?low',bandwidth:120000}]}}
    })[path.split('/').at(-1)]
  }));
  const {auth}=await call('bili','login',{},{request});
  assert.equal(auth.session.uid,'123');
  assert.ok(!auth.session.cookie.includes('other'));
  for(const query of ['音乐',track.bvid]) {
    const result=await call('bili','search',{query},{request});
    assert.equal(result.items[0].title,'音乐');
  }
  const lib=await call('bili','library',{auth},{request});
  const {items:[item],next}=await call('bili','tracks',{auth,item:lib.items[0]},{request});
  assert.equal(next,20);
  assert.equal(item.seconds,202);
  assert.equal((await call('bili','audio',{auth,item,quality:'standard'},{request})).url,url+'?low');
  await assert.rejects(call('bili','search',{query:'音乐'},{request:mockRequest(()=>({code:-412}))}),{code:'verify'});
});

test('Kuwo and Migu map catalog song identifiers for the custom source',async()=>{
  const request=mockRequest(()=>({abslist:[{MUSICRID:'MUSIC_9',SONGNAME:'样例'}]}));
  assert.equal((await call('kw','search',{query:'样例'},{request})).items[0].id,'9');
  const mg={searchSong:async()=>({code:'000000',data:{hasNext:true,items:[{
    song:{copyrightId:'c1',songId:1,songName:'样例',singerList:[{name:'歌手'}]}}]}})};
  const r=await call('mg','search',{query:'样例'},{mg});
  assert.equal(r.items[0].songId,'1');
  assert.equal(r.next,20);
});
const source=`/**
 * @name 测试源
 * @version 1.0
 */
const {on,send,request,EVENT_NAMES,utils}=window.lx;
if (typeof process!=='undefined' || typeof require!=='undefined' || typeof fetch!=='undefined')
  throw new Error('unexpected host globals');
on(EVENT_NAMES.request,({source,action,info:{type,musicInfo:m}})=>new Promise((resolve,reject)=>{
  if(m.auth || m.device || m.freeSign || m.session || type!=='320k' || action!=='musicUrl') return reject();
  const payload=utils.buffer.bufToString(utils.buffer.from(m.name));
  request('https://api.example.org/',{method:'POST',body:{source,payload,hash:m.hash}},
    (err,res,body)=>err?reject(err):resolve(body));
}));
send(EVENT_NAMES.inited,{status:true,sources:{
  kg:{actions:['musicUrl'],qualitys:['320k','128k','fictional']},
  tx:{actions:['lyric'],qualitys:['128k']}
}});`;
const custom={provider:'kugou',op:'lx-audio',script:source,quality:'lossless',
  item:{provider:'kugou',id:hash,title:'音乐',auth,session:'sample',device,freeSign:'sample'}};

test('worker imports scripts offline and advertises only supported playback actions',async()=>{
  const r=worker({op:'lx-info',provider:'kg',script:source});
  assert.equal(r.ok,true);
  assert.deepEqual(r.info,{name:'测试源',version:'1.0'});
  assert.deepEqual(r.abilities,{kg:['128k','320k']});
  const noMusic="lx.send('inited',{sources:{}})";
  const noHandler="lx.send('inited',{sources:{kw:{actions:['musicUrl'],qualitys:['128k']}}})";
  for(const [script,code] of [[noMusic,'lx-unsupported'],[noHandler,'lx-invalid'],
      ['throw new Error("private-message")','lx-invalid'],['x'.repeat(1024*1024+1),'lx-invalid']])
    assert.deepEqual(worker({op:'lx-info',provider:'tx',script}),{ok:false,code,number:''});
  let calls=0;
  const info=await lx.run({op:'lx-info',script:"lx.request('https://example.org',{},()=>{});"+source},
    {http:async()=>calls++});
  assert.ok(info.abilities.kg);
  assert.equal(calls,0);
});

test('LX worker rejects session fields, device identifiers and nested track data',async()=>{
  const info={op:'lx-info',provider:'lx',script:source};
  const audio={...custom,item:{provider:'kugou',id:hash}};
  for(const extra of [{auth},{auth:null},{device},{session:{}},{headers:{}}]) {
    await assert.rejects(run({...info,...extra}),{code:'invalid'});
    await assert.rejects(run({...audio,...extra}),{code:'invalid'});
  }
  for(const extra of [{freeSign:'fixture'},{auth},{id:auth},{albumId:[]},{mediaId:auth}])
    await assert.rejects(run({...audio,item:{...audio.item,...extra}}),{code:'invalid'});
});

test('LX uses only music fields, resolves asynchronous audio and negotiates quality',async()=>{
  let sent,checked;
  const r=await lx.run(custom,{
    http:async msg=>{sent=msg.options.body;return {body:{url}};},
    publicAddress:async value=>{checked=value;}
  });
  assert.deepEqual(sent,{source:'kg',payload:'音乐',hash});
  assert.equal(checked,url);
  assert.deepEqual(r,{url,quality:'high',custom:true});
  await assert.rejects(lx.run({...custom,provider:'mg'}),{code:'lx-unsupported'});
  await assert.rejects(lx.run(custom,{http:async()=>{throw Error();}}),{code:'lx-network'});
  await assert.rejects(lx.run(custom,{http:async()=>({body:'http://example.org/plain'})}),{code:'lx-failed'});
});

test('LX rejects local destinations and stops a stuck source',async()=>{
  for(const url of ['https://127.0.0.1/','https://localhost/','https://[::1]/','file:///test',
                    'https://10.1.1.1/','http://example.org/'])
    await assert.rejects(publicAddress(url),{code:'lx-network'});
  assert.equal(worker({op:'lx-info',provider:'kg',script:'while(true){}'}).code,'lx-invalid');
});

test('LX link downloads are bounded, credential-free and initialize offline',async()=>{
  const link='https://source.example.org/a.js';
  const request={op:'lx-import',provider:'lx',link};
  const bytes=Buffer.from('\ufeff'+source);
  let calls=0;
  const download=async(params,binary)=>{
    assert.equal(binary,true);
    assert.deepEqual(Object.keys(params),['url']);
    if(++calls===1) return {statusCode:302,location:'/actual.js'};
    assert.equal(params.url,'https://source.example.org/actual.js');
    return {statusCode:200,raw:bytes};
  };
  const r=await run(request,()=>{},{download});
  assert.deepEqual(Buffer.from(r.scriptBase64,'base64'),bytes);
  assert.equal(r.info.name,'测试源');
  assert.equal(calls,2);
  assert.ok(!JSON.stringify(r).includes(link));
  for(const bad of [{auth},{device},{provider:'kg'},{headers:{}}])
    await assert.rejects(run({...request,...bad}),{code:'invalid'});
  for(const target of ['https://127.0.0.1/a','http://source.example.org/','file:///a','https://localhost',
    'https://u:p@source.example.org/a','https://example.org:8080/a','https://source.example.org/a#b']) {
    await assert.rejects(run({...request,link:target},()=>{},{download}),{code:'lx-network'});
    await assert.rejects(run(request,()=>{},{download:async()=>({statusCode:307,location:target})}),{code:'lx-network'});
  }
  assert.equal(calls,2);
  for (const raw of [Buffer.alloc(0),Buffer.alloc(1048577),Buffer.from([255]),Buffer.from('<html>')])
    await assert.rejects(run(request,()=>{},{download:async()=>({statusCode:200,raw})}),{code:'lx-invalid'});
  for(const response of [{statusCode:404},{statusCode:301,location:link}])
    await assert.rejects(run(request,()=>{},{download:async()=>response}),{code:'lx-network'});
  assert.equal(worker({...request,link:'http://localhost/a'}).code,'lx-network');
});

test('anonymous lyric lookups accept only identifiers and limit plaintext',async()=>{
  const lyrics='[00:01.234]测试行';
  const ask=(provider,id,data,extras={},clients={})=>run({provider,op:'lyrics',id,...extras},()=>{},
    {request:async(url,params,ref,cookie)=>{
      assert.ok(!cookie && url.startsWith('https://'));
      return {data:typeof data==='function'?data(url,params):data};
    },...clients});
  for (const p of ['kg','kugou']) {
    assert.deepEqual(await ask(p,hash,(url,params)=>{
      if(url.endsWith('/v1/search')) return {candidates:[{id:'5',accesskey:'test'}]};
      assert.equal(params.fmt,'lrc');
      return {content:Buffer.from(lyrics).toString('base64')};
    }),{lyrics});
  }
  const bd=opts=>({request:async(op,q)=>({
    ok:!opts.sessions && op==='lyrics' && q.id==='11',data:{mainText:lyrics}
  })});
  assert.deepEqual(await ask('bd','11',null,{},{bd}),{lyrics});
  assert.deepEqual(await ask('wy','1',{code:200,lrc:{lyric:lyrics}}),{lyrics});
  assert.deepEqual(await ask('wy','1',{code:200,nolyric:true}),{lyrics:''});
  assert.deepEqual(await ask('tx','sample',{code:0,lyric:lyrics}),{lyrics});
  assert.deepEqual(await ask('kw','1',{data:{lrclist:[{time:'1.234',lineLyric:'测试行'}]}}),{lyrics:'[0:01.234]测试行'});
  assert.deepEqual(await ask('mg','sample',{resource:[{lrcUrl:'https://music.migu.cn/test.lrc'}]},
    {contentId:'123'},{lyricsFile:async()=>({statusCode:200,body:lyrics})}),{lyrics});
  await assert.rejects(ask('mg','sample',{resource:[{lrcUrl:'https://other.example.org/test.lrc'}]},
    {contentId:'123'}),{code:'unavailable'});
  await assert.rejects(ask('bili','1'),{code:'unsupported'});
  await assert.rejects(ask('wy','1',null,{auth}),{code:'invalid'});
  await assert.rejects(ask('kg','bad'),{code:'invalid'});
  await assert.rejects(ask('tx','mid',{code:0,lyric:'a'.repeat(262145)}),{code:'invalid-response'});
  await assert.rejects(ask('tx','mid',{code:0,lyric:'<html>'}),{code:'invalid-response'});
});

test('SMS operations are explicit, validate before calling providers and do not persist input',async()=>{
  const phone='13'+'0'.repeat(9), smsCode='000007', loginMethod='sms';
  let sends=0,logins=0;
  const kg={mid:()=>1,sdk:{
    register_dev:async()=>({body:{dfid:'example'}}),
    captcha_sent:async args=>{
      if(args.mobile===phone && !args.cookie.token && !args.code) sends++;
      return {body:{status:1}};
    },
    login_cellphone:async args=>{
      if(args.mobile===phone && args.code===smsCode && !args.cookie.token) logins++;
      return {body:{data:{userid:3,token:'mock',vip_token:'fixture'}}};
    }
  }};
  await assert.rejects(call('kg','sms-send',{phone,loginMethod},{kg}),{code:'unsupported'});
  await assert.rejects(call('kg','login',{phone,loginMethod,smsCode},{kg}),{code:'unsupported'});
  assert.equal(sends+logins,0);
  {
    const provider='kugou';
    for (const bad of ['','123','9'.repeat(11),phone+' ',Number(phone),null]) {
      await assert.rejects(call(provider,'sms-send',{phone:bad,loginMethod},{kg}),{code:'phone-invalid'});
    }
    for (const bad of ['','5',' abcd','123456789',Number(smsCode),null]) {
      await assert.rejects(call(provider,'login',{phone,loginMethod,smsCode:bad},{kg}),{code:'sms-invalid'});
    }
    assert.deepEqual(await call(provider,'sms-send',{phone,loginMethod,auth},{kg}),{sent:true});
    const r=await call(provider,'login',{phone,loginMethod,smsCode,auth},{kg});
    assert.equal(r.auth.session.userid,'3');
    assert.ok(!JSON.stringify(r).includes(phone) && !JSON.stringify(r).includes(smsCode));
  }
  assert.equal(sends,1);
  assert.equal(logins,1);
  for(const provider of ['tx','bd','kw','mg','bili'])
    await assert.rejects(call(provider,'sms-send',{phone,loginMethod}),{code:'unsupported'});
  for(const body of [{status:1,ssaCode:'required'},{status:1,data:{ssaCode:'required'}},{status:2,error_code:0}]) {
    kg.sdk.captcha_sent=async()=>({body});
    await assert.rejects(call('kugou','sms-send',{phone,loginMethod},{kg}),{code:body.status===2?'sms-failed':'verify'});
  }
  for(const [msg,code] of [['短信验证码错误','sms-invalid'],['请求过于频繁','rate-limited'],['安全验证','verify']]) {
    kg.sdk.captcha_sent=async()=>({body:{status:0,msg}});
    await assert.rejects(call('kugou','sms-send',{phone,loginMethod},{kg}),{code});
  }
  const request=async(target,form,referer,cookie,json5,post)=>{
    if(!post || cookie || target.includes('?') || !target.startsWith('https://music.163.com/api/'))
      throw Error('invalid SMS request');
    if(form.cellphone===phone) return {data:{code:200}};
    if(form.phone===phone && form.captcha===smsCode)
      return {data:{code:200,account:{id:456}},cookies:['MUSIC_U=sample; Secure','ignored=item']};
    return {data:{code:503}};
  };
  assert.deepEqual(await call('wy','sms-send',{phone,loginMethod},{request}),{sent:true});
  const signed=await call('wy','login',{phone,smsCode,loginMethod},{request});
  assert.deepEqual(signed.auth.session,{uid:456,cookie:'MUSIC_U=sample'});
  await assert.rejects(call('wy','login',{phone,smsCode:'0000',loginMethod},{request}),{code:'sms-invalid'});
  await assert.rejects(call('wy','login',{phone,smsCode,loginMethod},
    {request:async()=>({data:{code:405}})}),{code:'verify'});
});

test('Kugou QQ authentication isolates the temporary QQ session from the final session',async()=>{
  for (const provider of ['kg','kugou']) {
    let step=0;
    const kg={mid:()=>1,sdk:{
      register_dev:async()=>({body:{dfid:'test'}}),
      login_qq_qr_create:async()=>({body:{qrsig:'ephemeral',ptqrtoken:10,pt_login_sig:'temporary',
        xlogin_url:'https://xui.ptlogin2.qq.com/login',pt_openlogin_data:'test',
        cookie:'qrsig=ephemeral; unused=foo; userid=999; token=blocked',qrcode:'dGVzdA=='}}),
      login_qq_qr_check:async args=>{
        if(args.cookie.qrsig!=='ephemeral'||args.cookie.token||args.cookie.userid) throw Error('session mixup');
        return {body:[{status:'wait'},{status:'67'},{status:1,data:{userid:44,token:'fixture',vip_token:'mock'}}][step++]};
      }
    }};
    const messages=[];
    const r=await call(provider,'login',{loginMethod:'qq'},{kg},msg=>messages.push(msg));
    assert.deepEqual(messages.map(v=>v.event),['qr','scanned']);
    assert.equal(r.auth.session.userid,'44');
    for(const value of ['ephemeral','temporary','blocked','unused'])
      assert.ok(!JSON.stringify([messages,r]).includes(value));
    kg.sdk.login_qq_qr_check=async()=>({body:{status:'expired'}});
    await assert.rejects(call(provider,'login',{loginMethod:'qq'},{kg}),{code:'expired'});
  }
});

test('QQ Music WeChat accepts JPEG and uses only the matching confirmation',async()=>{
  const qq={
    login_qr_create:async({type})=>({body:{uuid:type==='wx'?'fixture':null}}),
    login_qr_check:async({uuid,type})=>({body:{code:type==='wx' && uuid==='fixture'?200:400,
      cookieStr:'sample',uin:123}})
  };
  const events=[];
  const r=await call('tx','login',{loginMethod:'wx'},
    {qq,getWechatImage:async()=>qr.replace('png','jpeg')},m=>events.push(m));
  assert.equal(r.auth.session.uin,123);
  assert.ok(events[0].image.startsWith('data:image/jpeg;'));
  await assert.rejects(call('tx','login',{loginMethod:'unknown'},{qq}),{code:'unsupported'});
});

test('web sessions require provider confirmation, reject mismatch and ignore unrelated fields',async()=>{
  const session={uid:'22',cookie:'DedeUserID=22; SESSDATA=sample',foreign:'discard'};
  const request=mockRequest(()=>({code:0,data:{isLogin:true,mid:22}}));
  const r=await call('bili','web-auth',{session},{request});
  assert.equal(r.auth.session.uid,'22');
  assert.ok(!r.auth.session.foreign);
  await assert.rejects(call('bili','web-auth',{session:{...session,uid:'33'}},{request}),{code:'auth-required'});
  await assert.rejects(call('bili','web-auth',{session:{...session,cookie:'a\r\nb'}},{request}),{code:'invalid'});
  await assert.rejects(call('bd','web-auth',{session},{request}),{code:'invalid'});
  const cloud=await call('wy','web-auth',{session:{cookie:'MUSIC_U=sample'}},
    {request:mockRequest(()=>({code:200,profile:{userId:22}}))});
  assert.equal(cloud.auth.session.uid,22);
  const tx={uin:'o022',cookie:'uin=o022; qm_keyst=fixture'};
  const qq={login_status:async()=>({body:{code:200,isLogin:true}})};
  assert.equal((await call('tx','web-auth',{session:tx},{qq})).auth.session.uin,'22');
  qq.login_status=async()=>({body:{code:301,isLogin:false}});
  await assert.rejects(call('tx','web-auth',{session:tx},{qq}),{code:'auth-required'});
});

test('Migu handles a verified account, owned and collected lists and membership response',async()=>{
  const track={songName:'测试',copyrightId:'C12',contentId:'33',duration:130};
  const wrap=data=>({data:{code:'000000',data}});
  const mg={
    queryUserInfo:async()=>({...wrap({uid:7}),newPacmToken:'fresh'}),
    getUserMyList:async()=>wrap({musicList:[{id:1,title:'创建'}],totalCount:1}),
    getUserCollectList:async()=>wrap({items:[{musicList:{id:2,title:'收藏'}}],hasNext:true}),
    getUserLikeList:async()=>wrap({songList:[track]}),
    getPlaylistSong:async()=>({code:'000000',data:{songList:[track]}}),
    getUrlV2:async(content,id,tone,token)=>({code:'000000',data:{
      url:token==='fresh' && content==='33' && id==='C12'?url:'',toneFlag:'HQ',isTrial:tone==='SQ'}})
  };
  const {auth}=await call('mg','web-auth',{session:{pacmtoken:'example'}},{mg});
  const lib=await call('mg','library',{auth},{mg});
  assert.equal(lib.next,20);
  assert.deepEqual(lib.items.map(row=>row.owned),[true,false]);
  for (const item of lib.items) {
    const {items:[s]}=await call('mg','tracks',{auth,item},{mg});
    assert.equal((await call('mg','audio',{item:s,auth,quality:'high'},{mg})).url,url);
    await assert.rejects(call('mg','audio',{item:s,auth,quality:'lossless'},{mg}),{code:'preview'});
  }
});

test('public Kuwo playlist links use the fixed metadata service and validate the id',async()=>{
  let requests=0;
  const request=async(target,params,referer,cookie)=>{
    if(target!=='https://nplserver.kuwo.cn/pl.svc' || cookie || params.pid!=='429') throw Error('invalid call');
    requests++;
    return {data:{title:'歌单',total:1,musiclist:[{id:13,name:'曲目',duration:60}]}};
  };
  const r=await call('kw','search',{query:'https://www.kuwo.cn/playlist_detail/429?test=1'},{request});
  assert.equal(r.items[0].kind,'playlist');
  const tracks=await call('kw','tracks',{item:r.items[0]},{request});
  assert.equal(tracks.items[0].id,'13');
  assert.equal(requests,2);
  await assert.rejects(call('kw','tracks',{item:{provider:'kw',id:'12/../',publicList:true}},{request}),{code:'invalid'});
});

test('Bilibili direct audio and video links use the same catalog path as identifiers',async()=>{
  const request=mockRequest(path=>({code:0,data:path.endsWith('/view')?
    {bvid:'BV12345678ab',title:'视频',cid:11}:{title:'音频',author:'示例'}}));
  for(const query of ['AU11','https://www.bilibili.com/audio/au11?from=test','https://www.bilibili.com/video/BV12345678ab/']) {
    const {items:[item]}=await call('bili','search',{query},{request});
    assert.equal(item.id,query.includes('BV')?'BV12345678ab':'au11');
  }
});

test('KuGou multiple accounts require an explicit choice and never return the raw directory',async()=>{
  const phone='13'+'0'.repeat(9), loginMethod='sms', smsCode='001234';
  {
    const provider='kugou';
    const login={phone,loginMethod,smsCode};
    const kg={mid:()=>1,sdk:{
      register_dev:async()=>({body:{data:{dfid:'device'}}}),
      login_cellphone:async({userid})=>{
        if(userid) return {body:{data:{userid:123,token:'fixture',vip_token:'stub'}}};
        throw {body:{error_code:34175,data:{userlist:[{userid:123,mobile:phone,token:'discard'},
            {user_id:'345'}, {userid:123}, {userid:'0'}, {userid:'bad'}]}}};
      }
    }};
    await assert.rejects(call(provider,'login',login,{kg}),e=>e.code==='multi-account' &&
        JSON.stringify(e.choices)==='["123","345"]' && !JSON.stringify(e).includes('discard'));
    for(const accountId of ['','0','1; a','12\n',123]) {
      await assert.rejects(call(provider,'login',{...login,accountId},{kg}),{code:'invalid'});
    }
    await assert.rejects(call(provider,'sms-send',{...login,accountId:'123'},{kg}),{code:'invalid'});
    await assert.rejects(call(provider,'login',{...login,accountId:'345'},{kg}),{code:'auth-required'});
    const {auth}=await call(provider,'login',{...login,accountId:'123'},{kg});
    assert.equal(auth.session.userid,'123');
    assert.equal(auth.session.KUGOU_API_PLATFORM,provider==='kg'?'lite':'pc');
    assert.ok(!JSON.stringify(auth).includes(smsCode));
    kg.sdk.login_cellphone=async()=>({body:{data:{user_list:[{uid:678}]}}});
    await assert.rejects(call(provider,'login',login,{kg}),{code:'multi-account',choices:['678']});
    for(const [error_code,code] of [[34175,'multi-account'],[34182,'sms-invalid'],[20020,'sms-invalid'],
        [20021,'sms-invalid'],[34139,'verify'],[20028,'verify'],[20015,'sms-limit'],
        [30799,'sms-limit'],[20014,'rate-limited'],[20017,'auth-required'],[20018,'auth-required']]) {
      kg.sdk.login_cellphone=async()=>{throw {body:{error_code}}};
      await assert.rejects(call(provider,'login',login,{kg}),{code});
    }
  }
});

test('QQ QR declines, mismatched web confirmations and unverifiable sessions fail closed',async()=>{
  const kg={mid:()=>1,sdk:{
    register_dev:async()=>({body:{dfid:'test'}}),
    login_qq_qr_create:async()=>({body:{qrsig:'temporary',ptqrtoken:10,pt_login_sig:'test',
      xlogin_url:'https://xui.ptlogin2.qq.com/login',pt_openlogin_data:'test',qrcode:'dGVzdA=='}}),
    login_qq_qr_check:async()=>({body:{status:'68'}})
  }};
  await assert.rejects(call('kg','login',{loginMethod:'qq'},{kg}),{code:'login-declined'});
  const qq={login_qr_create:async()=>({body:{qrimg:qr,qrsig:'dummy',ptqrtoken:'test'}}),
    login_qr_check:async()=>({body:{code:803}})};
  await assert.rejects(call('tx','login',{loginMethod:'qq'},{qq}),{code:'login-declined'});
  const session={uin:'123',cookie:'uin=123; qm_keyst=example'};
  for(const body of [{code:200,isLogin:true,uin:'456'},{code:200}]) {
    qq.login_status=async()=>({body});
    await assert.rejects(call('tx','web-auth',{session},{qq}),{code:'auth-required'});
  }
});

test('KuGou SDK sends device id on SMS requests and omits it from QQ polling (offline adapter)',async()=>{
  // Separate processes because the SDK fixes its platform when first imported.
  for(const provider of ['kg','kugou']) {
    const program=`
      const assert=require('node:assert/strict');
      const {kgClient,run}=require('./providers.cjs');
      const axios=require('axios');
      const device='a'.repeat(32), provider=process.argv[1];
      const kg=kgClient(provider==='kg',true);
      const calls=[];
      axios.defaults.adapter=async config=>{
        calls.push(config);
        return {status:200,data:{status:1,data:{}},headers:{},config};
      };
      (async()=>{
        assert.throws(()=>kgClient(provider!=='kg'),{code:'edition-mismatch'});
        assert.equal(process.env.platform,provider==='kg'?'lite':'');
        if(provider==='kg') {
          await assert.rejects(run({provider,device,op:'sms-send',loginMethod:'sms'},()=>{},{kg}),{code:'unsupported'});
          assert.equal(calls.length,0);
        } else {
          await run({provider,device,op:'sms-send',loginMethod:'sms',phone:'13'+'0'.repeat(9)},()=>{},{kg});
          assert.equal(calls.length,1);
          const [request]=calls;
          assert.equal(request.baseURL,'https://gateway.kugou.com');
          assert.equal(request.headers.get('x-router'),'login.user.kugou.com');
          assert.equal(request.url,'/v7/send_mobile_code');
          assert.equal(request.method,'post');
          const edition=[1005,20489];
          assert.deepEqual([request.params.appid,request.params.clientver],edition);
          const payload=JSON.parse(request.data);
          assert.equal(payload.businessid,5);
          assert.equal(payload.plat,3);
          await assert.rejects(axios.post('/v7/send_mobile_code',{}, {
            baseURL:'http://login.user.kugou.com',params:{appid:0,clientver:0}
          }),{code:'edition-mismatch'});
          assert.equal(calls.length,1);
          assert.equal(request.maxRedirects,0);
          assert.equal(request.headers.mid,String(kg.mid(device)));
          assert.equal(request.params.mid,request.headers.mid);
          assert(!request.params.mobile && !request.params.token);
          await kg.sdk.login_cellphone({mobile:'13'+'0'.repeat(9),code:'0'.repeat(6),
            cookie:{KUGOU_API_MID:kg.mid(device),KUGOU_API_GUID:device,dfid:'sample',KUGOU_API_DEV:'sample'}});
          const verify=calls.pop();
          assert.equal(verify.baseURL,'https://loginserviceretry.kugou.com');
          assert.equal(verify.url,'/v7/login_by_verifycode');
          assert.deepEqual([verify.params.appid,verify.params.clientver],edition);
          const login=JSON.parse(verify.data);
          assert.equal(login.support_multi,1);
          assert.equal(Boolean(login.dfid),false);
          assert.equal(Boolean(login.t3),true);
          calls.length=0;
        }
        await axios.get('https://xui.ptlogin2.qq.com/',{headers:{Cookie:
          'KUGOU_API_GUID=test; userid=1; dfid=abc; vip_token=bad; qrsig=test; pt_login_sig=sample'}});
        assert.equal(calls[0].headers.get('Cookie'),'qrsig=test; pt_login_sig=sample');
        await assert.rejects(axios.get('https://example.org/'));
        assert.equal(calls.length,1);
        await axios.post('/v5/login_by_token',{}, {baseURL:'http://login.user.kugou.com'});
        assert.equal(calls[1].baseURL,'https://gateway.kugou.com');
        assert.equal(calls[1].headers.get('x-router'),'login.user.kugou.com');
      })().catch(()=>process.exitCode=1);
    `;
    const result=spawnSync(process.execPath,['-e',program,provider],{
      cwd:join(__dirname,'../service'),timeout:5000,stdio:'ignore'});
    assert.equal(result.status,0);
  }
});

test('public playlist pages carry the metadata version, reject empty advertised rows and private lists',async()=>{
  const item={provider:'kw',kind:'playlist',publicList:true,id:'303'};
  let data={result:'ok',musiclist:[],total:82};
  const request=async(_,params)=>{
    if(params.pn!==1 || params.rn!==50 || !params.vipver) throw Error('incorrect page');
    return {data};
  };
  await assert.rejects(call('kw','tracks',{item,offset:50},{request}),{code:'unavailable'});
  data={result:'ok',ispub:false,musiclist:[{id:1,name:'hidden'}]};
  await assert.rejects(call('kw','tracks',{item,offset:50},{request}),{code:'unavailable'});
  data={ispub:true,musiclist:[{id:1,name:'visible'}],total:51};
  assert.equal((await call('kw','tracks',{item,offset:50},{request})).items.length,1);
});

test('LX desktop source utilities, synchronous cancellation, and all five provider keys',async()=>{
  const script=`/**
   * @name 桌面音源测试
   * @version 1.2
   */
   const {on,send,EVENT_NAMES,utils,request,currentScriptInfo,env}=globalThis.lx;
   if(env!=='desktop' || currentScriptInfo.version!=='1.2') throw Error();
   on(EVENT_NAMES.request,async({source,action,info})=>{
     const cancel=request('https://example.org/unused',{},()=>{throw Error()});
     cancel();
     const t=setTimeout(()=>{throw Error()},2000);
     clearTimeout(t);
     if(!info.musicInfo.songmid || action!=='musicUrl' || info.type!=='flac24bit') throw Error();
     const bytes=utils.buffer.from('桌面 '+source);
     const decoded=await utils.zlib.inflate(await utils.zlib.deflate(bytes));
     if(utils.buffer.bufToString(decoded)!=='桌面 '+source) throw Error();
     return 'https://audio.example.org/'+source+'.flac';
   });
   send(EVENT_NAMES.inited,{sources:Object.fromEntries(['kg','tx','wy','mg','kw'].map(key=>
     [key,{type:'music',actions:['musicUrl'],qualitys:['flac24bit']}]))});`;
  let requests=0;
  const transport={publicAddress:async()=>{},http:async()=>{requests++;}};
  for(const provider of ['kg','kugou','tx','wy','mg','kw']) {
    const response=await lx.run({...custom,provider,script,item:{...custom.item,provider}},transport);
    assert.equal(response.url,'https://audio.example.org/'+(provider==='kugou'?'kg':provider)+'.flac');
    assert.equal(response.quality,'lossless');
  }
  assert.equal(requests,0);
});

test('artwork is a public image path, with no query or credentials',async()=>{
  const {artwork}=require('../service/catalog.cjs');
  const cover='https://imge.kugou.com/stdmusic/400/a.jpg';
  assert.deepEqual(artwork('http://imge.kugou.com/stdmusic/{size}/a.jpg?private=ignored'),{cover});
  for(const bad of ['file:///x.jpg','https://user@host/a.jpg','https://host/a.mp3','//host/../a.jpg',42])
    assert.deepEqual(artwork(bad),{});
  assert.equal(kgSong({FileHash:hash,FileName:'example',Image:cover}).cover,cover);
  const wy=await call('wy','search',{query:'demo'},{request:mockRequest((path,params,cookie)=>{
    assert.equal(cookie,'');
    assert.equal(path,'/api/cloudsearch/pc');
    return {code:200,result:{songs:[{id:1,name:'demo',al:{picUrl:'http://p2.music.126.net/id==/a.jpg'}}]}};
  })});
  assert.equal(wy.items[0].cover,'https://p2.music.126.net/id==/a.jpg');
});

test('LX download requires a separate declared action, anonymous input and public HTTPS',async()=>{
  const request={...custom,op:'lx-download',item:{provider:'kugou',id:hash}};
  await assert.rejects(run(request),{code:'lx-unsupported'});
  const script=source.replace("actions:['musicUrl']","actions:['musicUrl','downloadUrl']")
                     .replace("action!=='musicUrl'","action!=='downloadUrl'");
  const meta=await run({op:'lx-info',provider:'lx',script});
  assert.deepEqual(meta.downloads,['kg']);
  await assert.rejects(run({...request,script,auth}),{code:'invalid'});
  await assert.rejects(run({...request,script,item:{...request.item,freeSign:'unused'}}),{code:'invalid'});
  const net={http:async()=>({body:{url}}),publicAddress:async()=>({address:'203.0.113.2'})};
  const result=await lx.run({...request,script},net);
  assert.equal(result.pin,'203.0.113.2');
  assert.equal(result.quality,'high');
  await assert.rejects(lx.run({...request,script},{...net,publicAddress:async()=>{throw Error();}}),{code:'lx-network'});
});

test('LX cache and download honor separate grants for ordinary musicUrl sources',async()=>{
  const net={http:async()=>({body:{url}}),publicAddress:async()=>({address:'203.0.113.2'})};
  const cache={...custom,op:'lx-cache',item:{provider:'kugou',id:hash}};
  const download={...cache,op:'lx-download'};
  for(const req of [cache,download]) {
    await assert.rejects(lx.run(req,net),{code:'lx-unsupported'});
    await assert.rejects(run({...req,licensed:true}),{code:'invalid'});
    const granted=source.replace("actions:['musicUrl']","download:true,actions:['musicUrl']");
    assert.equal((await lx.run({...req,script:granted},net)).pin,'203.0.113.2');
    await assert.rejects(run({...req,licensed:'yes'}),{code:'invalid'});
    const script=source.replace("actions:['musicUrl']","download:false,cache:false,actions:['musicUrl']");
    await assert.rejects(lx.run({...req,script,licensed:true},net),{code:'lx-unsupported'});
  }
  const script=source.replace("actions:['musicUrl']","cache:true,actions:['musicUrl']");
  const meta=await run({op:'lx-info',provider:'lx',script});
  assert.deepEqual(meta.caches,['kg']);
  assert.equal(meta.downloads,undefined);
  assert.equal((await lx.run({...cache,script},net)).quality,'high');
  await assert.rejects(lx.run({...download,script},net),{code:'lx-unsupported'});
});
