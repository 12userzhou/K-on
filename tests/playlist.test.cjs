'use strict';
const {test}=require('node:test');
const assert=require('node:assert/strict');
const {run}=require('../service/providers.cjs');
const {parseLink,parseText,rate,match}=require('../service/playlist.cjs');

const device='c'.repeat(32);
const request=(q,clients={})=>run(q,()=>{},clients);
const tracks=(item,offset=0)=>({op:'tracks',device,provider:item.provider,item,offset});
const put=(provider,session,params)=>({op:'playlist-add',device,provider,auth:{session},
  confirmed:true,destination:{provider,id:'55'},...params});

test('extract ids from supported platform share text without forwarding tracking fields',async()=>{
  for(const [provider,url,id] of [
    ['wy','分享歌单《测试》 https://music.163.com/#/playlist?id=234&userid=ignored。','234'],
    ['wy','https://y.music.163.com/m/playlist?id=29&foo=x','29'],
    ['tx','https://y.qq.com/n/ryqq_v2/playlist/5432','5432'],
    ['tx','https://i.y.qq.com/n2/m/share/details/taoge.html?disstid=432&user=ignored','432'],
    ['tx','y.qq.com/portal/playlist_678.html','678'],
    ['kw','https://www.kuwo.cn/playlist_detail/21','21'],
    ['kugou','https://www.kugou.com/special/single/72.html','72'],
    ['kugou','https://m.kugou.com/share?global_specialid=collection_11_22_33','collection_11_22_33'],
    ['bd','https://h5app.kuwo.cn/playlist.html?id=123&source=5','123'],
    ['mg','https://music.migu.cn/v3/music/playlist/888','888'],
    ['bili','https://space.bilibili.com/333/favlist?fid=456','456']
  ]) {
    const item=await parseLink(url,()=>assert.fail('unexpected request'));
    assert.equal(item.provider,provider);
    assert.equal(item.publicList,true);
    assert.equal(item.id,id);
    assert(!JSON.stringify(item).includes('ignored'));
  }
});
test('short links restrict host, protocol, hop count, platform and share parameters',async()=>{
  const calls=[];
  const resolveLink=async url=>{
    calls.push(url);
    return url.includes('qq.com')?'https://y.qq.com/n/ryqq/playlist/123':'https://music.163.com/playlist?id=42';
  };
  const qq=await request({op:'playlist-input',input:'https://c6.y.qq.com/base/fcgi-bin/u?__=Ab_cd&user=ignore',
    format:'link'},{resolveLink});
  assert.equal(qq.item.id,'123');
  assert.equal((await parseLink('http://163cn.tv/share_code/?userid=secret',resolveLink)).id,'42');
  assert.deepEqual(calls,['https://c6.y.qq.com/base/fcgi-bin/u?__=Ab_cd','https://163cn.tv/share_code']);
  for(const link of ['https://localhost/playlist?id=42','https://music.163.com.evil.test/playlist?id=1',
    'https://someone@music.163.com/playlist?id=5','https://music.163.com:8443/playlist?id=1',
    'https://music.163.com/song?id=55','https://music.163.com/playlist?id=22 https://music.163.com/playlist?id=23',
    'https://y.qq.com/n/ryqq/playlist/0','https://music.163.com/#//attacker.test/playlist?id=2',
    'https://c6.y.qq.com/base/fcgi-bin/u?__=x%2Fy','https://www.kuwo.cn/playlist_detail/-1'])
    await assert.rejects(parseLink(link,resolveLink),{code:'playlist-input'});
  assert.equal(calls.length,2);
  for(const to of ['https://y.qq.com/n/ryqq/playlist/4','https://127.0.0.1/','file:///tmp/test','/loop'])
    await assert.rejects(parseLink('https://163cn.tv/test',async()=>to),{code:'playlist-input'});
});
test('public Bodian discovery, pagination and QQ matching never require a Bodian login',async()=>{
  const row={id:123,name:'公开歌单',musicCount:3,sourceType:4,isPrivate:0,creatorName:'unused',pic:'unused'};
  const list={provider:'bd',kind:'playlist',id:'123',title:'公开歌单',source:4,count:3,publicList:true};
  const bd=({sessions})=>({request:async(op,params)=>{
    assert.equal(sessions.get(),null);
    if(op==='recommendations') return {ok:true,data:{lists:[
      {playLists:[row,{...row,id:124,isPrivate:1},{...row,id:125,isPrivate:undefined}]},
      {playLists:[row,{...row,id:'invalid'},{...row,id:126,sourceType:12}]}
    ]}};
    assert.equal(op,'playlist_tracks');
    assert.deepEqual(params,{id:'123',source:4,offset:0,limit:50});
    return {ok:true,data:{list:[{id:45,songName:'样例',artist:'歌手'}],bodianPagination:{nextOffset:50,hasMore:true}}};
  }});
  const q={op:'discover',provider:'bd',device,offset:0};
  assert.deepEqual(await request(q,{bd}),{items:[list],next:-1});
  const result=await request(tracks(list),{bd});
  assert.equal(result.next,50);
  const {title,artist,album,seconds}=result.items[0];
  await assert.rejects(match({op:'playlist-match',provider:'tx',device,song:result.items[0]}),{code:'invalid'});
  await match({op:'playlist-match',provider:'tx',device,song:{title,artist,album,seconds}},async lookup=>{
    assert.deepEqual(lookup,{op:'search',provider:'tx',device,query:'样例 歌手'});
    return {items:[]};
  });
  for(const invalid of [{auth:{session:{}}},{session:{}},{provider:'tx'},{offset:50}])
    await assert.rejects(request({...q,...invalid},{bd}),{code:'invalid'});
  await assert.rejects(request({...tracks(list),auth:{session:{}}},{bd}),{code:'invalid'});
  await assert.rejects(request({op:'audio',provider:'bd',device,item:result.items[0],quality:'high'},{bd}),
    {code:'auth-required'});
});

test('text, exported CSV, TSV and M3U keep only metadata',()=>{
  assert.deepEqual(parseText('\ufeffTitle,Artist Name(s),Album Name,Duration (ms),URI\r\n"Song, ""A""",Band,A,101999,ignored','title').items,
    [{title:'Song, "A"',artist:'Band',album:'A',seconds:102}]);
  assert.equal(parseText('歌手\t歌曲名称\t专辑\n歌手 A\t曲目 A\t测试','title').items[0].title,'曲目 A');
  assert.equal(parseText('Artist - Title','artist').items[0].title,'Title');
  assert.deepEqual(parseText('#EXTM3U\n#EXTINF:67,Singer - Track\nhttps://example.invalid/a.wav','title').items,
    [{title:'Track',artist:'Singer',album:'',seconds:67}]);
  for(const input of ['','/private/file','C:\\Users\\abc.wav','\0','token=secret','https://invalid.test/',
    'a'.repeat(512*1024+1),'t\n'.repeat(2001),'歌名,歌手\n"broken,foo'])
    assert.throws(()=>parseText(input,'title'),{code:'playlist-input'});
});
test('match exact artist sets, reject conflicting versions, ties and unattributed tracks',async()=>{
  const song={title:'City',artist:'A / B',seconds:180};
  assert(rate(song,{title:'ＣＩＴＹ',artist:'b、a',seconds:177}).exact);
  for(const other of [{title:'City (Live)'},{title:'City 伴奏'},{artist:'Other'},{seconds:255}])
    assert(!rate(song,{...song,...other}).exact);
  assert(!rate({title:'City'},song).exact);
  const q={op:'playlist-match',device,provider:'tx',song};
  let calls=0;
  const search=async r=>{
    calls++;
    assert.deepEqual(r,{op:'search',provider:'tx',device,query:calls===1?'City A / B':'keyword'});
    const item={...song,id:'track',provider:'tx'};
    return {items:[{...item,id:'noise',title:'City Remix'},item,item,{...item,id:'another',album:'new'},
      {...item,provider:'wy'},{...item,kind:'playlist'}]};
  };
  const result=await match(q,search);
  assert.equal(result.auto,false);
  assert.deepEqual(result.items.map(v=>v.id),['track','another','noise']);
  await match({...q,term:'keyword'},search);
  for(const extra of [{song:{...song,freeSign:'x'}},{auth:{}},{term:'https://invalid.test'},
    {song:{...song,seconds:-1}},{provider:'lx'}])
    await assert.rejects(match({...q,...extra},search),{code:'invalid'});
  assert.equal(calls,2);
});
test('NetEase public import preserves source order, pagination and omitted track warnings',async()=>{
  const item=await parseLink('https://music.163.com/playlist?id=777');
  const row=id=>({id,name:'Title '+id,ar:[{name:'Artist'}],dt:123000});
  const ids=Array.from({length:53},(_,i)=>({id:i+300}));
  let calls=0;
  const api=async(url,params,ref,cookie)=>{
    calls++;
    assert(!cookie);
    if(url.endsWith('playlist/detail'))
      return {data:{code:200,playlist:{name:'Example',trackIds:ids,tracks:[row(300)],trackCount:54}}};
    assert(url.endsWith('song/detail'));
    return {data:{code:200,songs:JSON.parse(params.c).reverse().map(r=>row(r.id))}};
  };
  const first=await request(tracks(item),{request:api});
  const last=await request(tracks(item,first.next),{request:api});
  assert.equal(first.next,50);
  assert.equal(first.total,54);
  assert.equal(first.listTitle,'Example');
  assert.equal(last.next,-1);
  assert.deepEqual([...first.items,...last.items].map(r=>r.id),ids.map(i=>String(i.id)));
  await assert.rejects(request({...tracks(item),auth:{session:{cookie:'mock'}}},{request:api}),{code:'invalid'});
  assert.equal(calls,4);
});
test('QQ public read is anonymous, and only owned folders can be offered for append',async()=>{
  const item=await parseLink('https://y.qq.com/n/ryqq/playlist/88');
  const qq={
    playlist_track_all:async q=>{
      assert(!Object.hasOwn(q,'cookie'));
      return {body:{code:0,total:1,songs:[{mid:'idA',id:333,title:'A',singer:[{name:'One'}]}]}};
    },
    user_playlist:async()=>({body:{code:0,data:{created:[{tid:91,dirName:'Mine',dirId:4}],
      collected:[{tid:92,dirName:'Other',dirId:7,uin:'78'}]}}})
  };
  const got=await request(tracks(item),{qq});
  assert.equal(got.items[0].songId,'333');
  const lists=await request({op:'library',provider:'tx',device,auth:{session:{cookie:'mock',uin:'99'}}},{qq});
  assert.equal(lists.items[0].owned,true);
  assert(!lists.items[1].owned);
});
test('QQ write needs explicit confirmation, valid target identifiers and an acknowledged response',async()=>{
  const session={cookie:'mock',uin:'42'};
  const create=put('tx',session,{op:'playlist-create',name:'Example'});
  delete create.destination;
  const calls=[];
  const qq={requestCgi:async(module,method,params,{cookie})=>{
    calls.push({module,method,params,cookie});
    return {status:200,body:{code:0,retCode:0,result:{tid:35,dirId:4}}};
  }};
  const {destination}=await request(create,{qq});
  assert.deepEqual(destination,{provider:'tx',id:'35',dirId:'4'});
  const songs=[{provider:'tx',songId:'74',id:'abc1',songType:1}];
  const add=put('tx',session,{songs,destination});
  assert.deepEqual(await request(add,{qq}),{accepted:1});
  assert.equal(calls[0].method,'AddPlaylist');
  assert.deepEqual(calls[1],{module:'music.musicasset.PlaylistDetailWrite',method:'AddSonglist',cookie:'mock',
    params:{tid:35,dirId:4,bFmtUtf8:true,v_songInfo:[{songId:74,songType:0}]}});
  for(const changes of [{confirmed:false},{confirmed:'yes'},{songs:[...songs,...songs]},{input:'unrelated'},
    {destination:{provider:'wy',id:'35'}},{destination:{...destination,id:'9007199254740992'}},
    {songs:[{...songs[0],freeSign:'ignored'}]},{songs:[{...songs[0],provider:'wy'}]},
    {songs:Array.from({length:51},(_,i)=>({...songs[0],songId:String(i+1)}))}])
    await assert.rejects(request({...add,...changes},{qq}),{code:'invalid'});
  await assert.rejects(request({...create,auth:undefined},{qq}),{code:'auth-required'});
  assert.equal(calls.length,2);
  for(const response of [{status:200,body:{}},{status:200,body:{retCode:31}},{status:500,body:{retCode:0}}])
    await assert.rejects(request(add,{qq:{requestCgi:async()=>response}}),{code:'unavailable'});
});
test('NetEase creates private lists and appends with POST, handles reauthentication',async()=>{
  const session={uid:'42',cookie:'__csrf=mock'};
  const create=put('wy',session,{op:'playlist-create',name:'Example'});
  delete create.destination;
  const api=async(url,params,referer,cookie,mode,post)=>{
    assert.equal(cookie,session.cookie);assert.equal(params.csrf_token,'mock');assert(post);
    if(url.endsWith('create')) assert.equal(params.privacy,10);
    else {assert.equal(params.pid,'63');assert.equal(params.op,'add');assert.deepEqual(JSON.parse(params.trackIds),['99']);}
    return {data:{code:200,id:63}};
  };
  const {destination}=await request(create,{request:api});
  const add=put('wy',session,{destination,songs:[{id:'99',provider:'wy'}]});
  assert.equal((await request(add,{request:api})).accepted,1);
  await assert.rejects(request(add,{request:async()=>({data:{code:301}})}),{code:'auth-required'});
});
test('KuGou, Migu, Bodian, Bilibili append use the destination account and IDs',async()=>{
  for(const provider of ['kg','kugou']) {
    const id='A'.repeat(32);
    const kg={mid:()=>'',sdk:{playlist_tracks_add:async q=>{
      assert.equal(q.listid,'55');assert.equal(q.cookie.token,'mock');
      assert.equal(q.data,'Artist - Song|'+id+'|2|7');
      return {body:{status:1,data:{fail_count:0}}};
    }}};
    const song={provider,id,albumId:'2',audioId:'7',artist:'Artist',title:'Song'};
    assert.equal((await request(put(provider,{token:'mock'},{songs:[song]}),{kg})).accepted,1);
  }
  const mg={addSongToMyList:async (...args)=>{
    assert.deepEqual(args,['mock','55','15']);return {data:{code:'000000'}};
  }};
  assert.equal((await request(put('mg',{pacmtoken:'mock'},{songs:[{provider:'mg',id:'c',contentId:'15'}]}),{mg})).accepted,1);
  const bd=({sessions})=>({request:async(name,q)=>{
    assert.equal(sessions.get().uid,'12');assert.equal(name,'playlist_tracks_add');
    assert.deepEqual(q,{id:'55',trackIds:'8'});return {ok:true,data:null};
  }});
  assert.equal((await request(put('bd',{uid:'12'},{songs:[{provider:'bd',id:'8'}]}),{bd})).accepted,1);
  const add=put('bili',{uid:'12',cookie:'bili_jct=mock'},{songs:[{provider:'bili',id:'au11'}]});
  assert.equal((await request(add,{request:async(url,params,ref,cookie,json,post)=>{
    assert(post);assert.deepEqual(params,{rid:'11',type:12,add_media_ids:'55',csrf:'mock'});
    return {data:{code:0}};
  }})).accepted,1);
  await assert.rejects(request(put('kw',{},{})),{code:'invalid'});
});
test('approval links are available only to the embedded bridge',async()=>{
  for(const appLogin of [true,false]) {
    const events=[];
    const bd=()=>({request:async name=>({ok:true,data:{
      login_qr_key:{key:'fake-qr'},login_qr_create:{imageUrl:'data:image/png;base64,dGVzdA=='},
      login_qr_check:{state:'expired'}}[name]})});
    await assert.rejects(run({provider:'bd',device,op:'login',appLogin:true},m=>events.push(m),
      {bd,appLogin,wait:async()=>{}}),{code:'expired'});
    assert.equal(!!events[0].confirmation,appLogin);
    if(appLogin) assert.equal(new URL(events[0].confirmation).searchParams.get('id'),'fake-qr');
  }
});
