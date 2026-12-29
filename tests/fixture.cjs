'use strict';
if(process.argv[2]==='web-dialog') {
  const mode=process.argv[3];
  if(mode==='wait') {
    process.stdin.resume();
    process.stdin.on('end',()=>process.exit(0));
  } else {
    console.log(JSON.stringify(mode==='cancel'?{ok:false,code:'cancelled'}:
      {ok:true,session:{verified:mode==='allow'}}));
  }
  return;
}
// A deterministic one-request worker, including duplicate rows and delayed pages.
let raw='';
process.stdin.setEncoding('utf8');
process.stdin.on('data',chunk=>raw+=chunk);
process.stdin.on('end',()=>{
  const q=JSON.parse(raw);
  // Synthetic transfer. The worker never uses a network or stores credentials.
  if(q.op.startsWith('playlist-') || q.item?.id==='730' ||
     (q.provider==='tx' && q.auth?.session?.transfer)) {
    const reply=data=>console.log(JSON.stringify(data || {ok:false,code:'invalid'}));
    const track=(p,n)=>({provider:p,id:String(n),songId:String(n),title:'测试曲目 '+n,
      artist:'轻音测试',album:'原版',seconds:180,freeSign:'private-flag',session:'private-session',
      url:'https://audio.example.com/list',path:'private-path'});
    const own={kind:'playlist',provider:'tx',id:'801',title:'我的歌单',dirId:'7',owned:true};
    if(q.op==='playlist-input') {
      reply(!q.auth && q.format==='link' && q.input==='https://music.163.com/playlist?id=730' &&
        {ok:true,item:{kind:'playlist',id:'730',provider:'wy',publicList:true}});
    } else if(q.op==='tracks' && q.item?.id==='730') {
      reply(!q.auth && q.provider==='wy' && q.item.publicList && {ok:true,listTitle:'原歌单',
        items:(q.offset?[1,2]:[1]).map(i=>track('wy',i)),total:2,next:q.offset?-1:1});
    } else if(q.op==='playlist-match') {
      const index=Number(q.song.title.split(' ').pop());
      const safe=q.provider==='tx' && !q.auth && !q.script && /^[a-f0-9]{32}$/.test(q.device) &&
        Object.keys(q.song).every(k=>['title','artist','album','seconds'].includes(k));
      reply(safe && {ok:true,items:[track('tx',index),track('tx',3)],auto:index===1 || q.term==='手动重搜'});
    } else if(!q.auth?.session?.transfer || q.provider!=='tx') reply();
    else if(q.op==='library') reply({ok:true,items:[{...own,owned:false,id:'800'},own],next:-1});
    else if(q.op==='tracks' && q.item.id==='801') {
      // The first song is already present. A stale read-back after the write
      // must be reported as unconfirmed, never retried automatically.
      reply({ok:true,items:[track('tx',1)],next:-1});
    } else if(q.op==='tracks' && q.item.id==='802') reply({ok:true,items:[track('tx',1),track('tx',2)],next:-1});
    else if(q.op==='playlist-create') reply(q.confirmed && q.name==='原歌单' &&
      {ok:true,destination:{provider:'tx',id:'802',dirId:'8'}});
    else if(q.op==='playlist-add') {
      const expected=q.destination?.id==='801'?'2':'1,2';
      reply(q.confirmed && q.songs.map(v=>v.songId).join(',')===expected &&
        q.songs.every(v=>v.provider==='tx' && !v.freeSign && !v.session && !v.url && !v.path) &&
        {ok:true,accepted:q.songs.length});
    } else reply();
    return;
  }
  if(q.op==='spotify-login') {
    if(Object.keys(q).length!==3 || q.provider!=='spotify' || !q.clientId) {
      console.log(JSON.stringify({ok:false,code:'invalid'}));return;
    }
    const redirect=q.clientId.startsWith('d')?'http://example.org:49304/callback':'http://127.0.0.1:49304/callback';
    const params=new URLSearchParams({client_id:q.clientId,response_type:'code',
      redirect_uri:redirect,state:'s'.repeat(43),code_challenge_method:'S256',
      code_challenge:'z'.repeat(43),show_dialog:'true'});
    const domain=q.clientId.startsWith('b')?'invalid.example.org':'accounts.spotify.com';
    console.log(JSON.stringify({event:'authorize',url:'https://'+domain+'/authorize?'+params}));
    setTimeout(()=>console.log(JSON.stringify({ok:true,name:'模拟账号',expiresIn:300})),
      q.clientId.startsWith('c')?3000:10);
    return;
  }
  if(q.op==='lyrics') {
    if(q.auth || q.device || q.item || q.script) {
      console.log(JSON.stringify({ok:false,code:'invalid'}));return;
    }
    const reply=q.id==='3'?{ok:false,code:'network'}:{ok:true,lyrics:'[00:00]测试行 '+q.id};
    setTimeout(()=>console.log(JSON.stringify(reply)),q.id==='1'?400:20);
    return;
  }
  if(q.op==='lx-import') {
    if(q.link==='https://source.example.org/wait') {setTimeout(()=>process.exit(0),4000);return;}
    if(q.provider!=='lx' || q.auth || q.device || q.link!=='https://source.example.org/fixture.js') {
      console.log(JSON.stringify({ok:false,code:'lx-network'}));
      return;
    }
    console.log(JSON.stringify({ok:true,info:{name:'链接测试',homepage:q.link},abilities:{kg:['128k'],wy:['320k']},
      scriptBase64:Buffer.from('/* link fixture */').toString('base64')}));
    return;
  }
  if(q.op==='lx-audio') {
    const clean=Object.keys(q).length===5 && q.item?.id && q.item.provider===q.provider &&
      !q.item.freeSign && !q.item.session && !q.item.albumId && !q.item.viaLx && !q.auth && !q.device;
    console.log(JSON.stringify({ok:false,code:clean && q.script==='/* link fixture */'?'lx-failed':'invalid'}));
    return;
  }
  if(q.op==='audio' && q.item?.id==='reconnect' && Number.isInteger(q.item.port)) {
    const url='http://127.0.0.1:'+q.item.port+'/'+q.quality+'.wav';
    console.log(JSON.stringify({ok:true,url,quality:q.quality}));
    return;
  }
  if(q.op==='audio' && ['not-playable','preview','region-restricted'].includes(q.item?.id)) {
    console.log(JSON.stringify({ok:false,code:q.item.id}));
    return;
  }
  if(q.op==='audio' && q.item?.id==='offline') {
    console.log(JSON.stringify({ok:false,code:'network'}));
    return;
  }
  if(q.op==='audio' && q.item?.id==='pending') {
    // Simulate a pending URL lookup without ever opening a media stream.
    setTimeout(()=>console.log(JSON.stringify({ok:false,code:'unavailable'})),2500);
    return;
  }
  if(q.op==='web-auth') {
    console.log(JSON.stringify(q.provider==='bili' && q.session?.verified && !q.auth?
      {ok:true,auth:{name:'测试用户',session:{valid:1}}}:{ok:false,code:'auth-required'}));
    return;
  }
  if(q.auth?.session?.expired) {
    console.log(JSON.stringify({ok:false,code:'auth-required'}));
    return;
  }
  if(q.provider==='kw' && q.op==='search' && q.query==='https://www.kuwo.cn/playlist_detail/429') {
    console.log(JSON.stringify({ok:true,next:-1,items:[
      {provider:'kw',kind:'playlist',id:'429',title:'公开歌单',count:60,publicList:true}]}));
    return;
  }
  if(q.provider==='kw' && q.op==='tracks' &&
      (q.auth || q.item?.id!=='429' || !q.item.publicList || q.query)) {
    console.log(JSON.stringify({ok:false,code:'invalid'}));
    return;
  }
  if(q.op==='sms-send') {
    console.log(JSON.stringify({ok:true,sent:true}));
    return;
  }
  if(q.op==='login' && q.loginMethod==='sms') {
    if(['000008','000009'].includes(q.smsCode) && !q.accountId) {
      console.log(JSON.stringify({ok:false,code:'multi-account',
        choices:q.smsCode==='000008'?['111222','112233']:[]}));
      return;
    }
    const success=q.phone?.length===11 && (q.smsCode==='000007' || q.accountId==='112233');
    console.log(JSON.stringify(success?{ok:true,auth:{name:'匿名测试',session:{valid:1}}}
      :{ok:false,code:'sms-invalid'}));
    return;
  }
  if(q.op==='login') {
    process.stdout.write(JSON.stringify({event:'scanned'})+'\n');
    setTimeout(()=>process.exit(0),5000);
    return;
  }
  if(q.query==='error' && q.offset>0) {
    console.log(JSON.stringify({ok:false,code:'network'}));
    return;
  }
  const count=q.query==='short'?2:20;
  const start=q.offset || 0;
  const items=Array.from({length:count+(start?1:0)},(_,i)=>{
    const id=String(start+i+(start?0:1));
    const row={id,provider:q.provider,title:'曲目 '+id,artist:'轻音测试',seconds:123};
    if(q.op==='library') Object.assign(row,{kind:'playlist',title:'歌单 '+id,count:25});
    return row;
  });
  setTimeout(()=>console.log(JSON.stringify({ok:true,items,next:start<2*count?start+count:-1})),50);
});
