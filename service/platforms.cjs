'use strict';

const {artwork, Failure, limit, mediaUrl, page, text} = require('./catalog.cjs');
const {safeId}=require('./playlist.cjs');
const {toDataURL} = require('qrcode');

const userAgent = 'Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/132.0.0.0 Safari/537.36';
const number = n => Number.isFinite(+n) ? Math.max(0, Math.round(+n)) : 0;
const names = v => Array.isArray(v) ? v.map(a => text(a?.name)).filter(Boolean).join(' / ') : '';
const positiveId = id => /^[1-9]\d{0,19}$/.test(String(id));
const playlist = (provider,id,title,count) => id && title ? {
  provider, kind:'playlist', id:text(id), title:text(title), count:number(count)
} : undefined;
const song = (provider,id,title,artist,album,seconds,extras={}) => {
  if (!id || !text(title)) return;
  return {provider,id:text(id),title:text(title),artist:text(artist),album:text(album),
          seconds:number(seconds),...extras};
};
function result(url, quality) {
  const clean=mediaUrl(url);
  if (!clean) throw new Failure('not-playable');
  return {url:clean,quality};
}
function listPage(rows, convert, offset, total, cursor) {
  if (!Array.isArray(rows)) throw new Failure('invalid-response');
  const items=rows.map(convert).filter(Boolean);
  if (rows.length && !items.length) throw new Failure('invalid-response');
  return page(items,offset,total,rows.length,cursor);
}

// One request to a fixed provider origin. Do not forward a login to redirect targets.
async function read(url, params, referer, cookie='', json5=false, post=false) {
  const target=new URL(url);
  const form=new URLSearchParams(params);
  if (!post) target.search=form.toString();
  const headers={'User-Agent':userAgent,Referer:referer};
  if (cookie) headers.Cookie=cookie;
  const response=await fetch(target,{headers,redirect:'error',signal:AbortSignal.timeout(12500),
    ...(post?{method:'POST',body:form}:{})});
  if (response.status===429) throw new Failure('rate-limited');
  if ([401,403,412].includes(response.status)) throw new Failure(response.status===401?'auth-required':'verify');
  if (!response.ok) throw new Failure('network');
  let bytes=0;
  const chunks=[];
  for await (const chunk of response.body) {
    bytes+=chunk.length;
    if (bytes>8*1024*1024) throw new Failure('invalid-response');
    chunks.push(chunk);
  }
  const raw=Buffer.concat(chunks).toString('utf8');
  let data;
  try { data=json5 ? require('json5').parse(raw) : JSON.parse(raw); }
  catch { throw new Failure('invalid-response'); }
  if (!data || typeof data!=='object') throw new Failure('invalid-response');
  return {data,cookies:response.headers.getSetCookie()};
}
function sessionCookies(cookies, names) {
  const jar=new Map();
  for (const raw of cookies) {
    const pair=raw.split(';')[0], i=pair.indexOf('=');
    const key=pair.slice(0,i), value=pair.slice(i+1);
    if (names.includes(key) && value && !/[\r\n]/.test(value)) jar.set(key,value);
  }
  return Array.from(jar, ([k,v])=>k+'='+v).join('; ');
}

function qqSong(s) {
  const mid=text(s?.albummid || s?.album?.mid);
  return song('tx',s?.songmid || s?.mid,s?.songname || s?.name || s?.title,names(s?.singer),
    s?.albumname || s?.album?.name,s?.interval,
    {songId:text(s?.songid || s?.id),albumId:mid,
     ...artwork(/^[a-z0-9]{8,32}$/i.test(mid)?'https://y.gtimg.cn/music/photo_new/T002R300x300M000'+mid+'.jpg':''),
     mediaId:text(s?.strMediaMid || s?.media_mid || s?.file?.media_mid),songType:number(s?.type)});
}
async function wechatImage(uuid) {
  if (!/^[A-Za-z0-9_-]{4,128}$/.test(uuid)) throw new Failure('invalid-response');
  const response=await fetch('https://open.weixin.qq.com/connect/qrcode/'+uuid,{
    redirect:'error',signal:AbortSignal.timeout(12000)});
  const type=response.headers.get('content-type')?.split(';')[0];
  if (!response.ok || !['image/jpeg','image/png'].includes(type)) throw new Failure('verify');
  let length=0;
  const chunks=[];
  for await (const chunk of response.body) {
    length+=chunk.length;
    if (length>220000) throw new Failure('invalid-response');
    chunks.push(chunk);
  }
  return 'data:'+type+';base64,'+Buffer.concat(chunks).toString('base64');
}
async function tencent(q,{poll,request=read,qq=require('qqmusic-api-enhanced'),getWechatImage=wechatImage}) {
  const session=q.auth?.session;
  const offset=q.offset || 0;
  if (q.op==='login') {
    const type=q.loginMethod || 'qq';
    const {body:qr}=await qq.login_qr_create({type});
    if (!(type==='qq'?qr?.qrsig:type==='wx'?qr?.uuid:qr?.qrcodeID)) throw new Failure('verify');
    let auth;
    const image=type==='wx'?await getWechatImage(qr.uuid):qr.qrimg || qr.qrcode;
    await poll(image,async()=>{
      const {body}=await qq.login_qr_check({type,qrsig:qr.qrsig,ptqrtoken:qr.ptqrtoken,
        uuid:qr.uuid,qrcodeID:qr.qrcodeID,guid:qr.guid});
      if (body.code===200 && body.cookieStr) {
        auth={name:'QQ 音乐用户',session:{cookie:body.cookieStr,uin:body.uin}};
        return 'confirmed';
      }
      if (body.code===801) return 'waiting';
      if (body.code===802) return 'scanned';
      if (body.code===803) throw new Failure('login-declined');
      if (body.code===800) return 'expired';
      throw new Failure('verify');
    });
    return {auth};
  }
  if (q.op==='search') {
    const {data}=await request('https://c.y.qq.com/soso/fcgi-bin/client_search_cp',
      {w:q.query,p:1+Math.floor(offset/limit),n:limit,format:'json'},'https://y.qq.com/');
    if (+data.code!==0) throw new Failure('unavailable');
    const songs=data.data?.song;
    return listPage(songs?.list,qqSong,offset,songs?.totalnum);
  }
  const shared=q.op==='tracks' && q.item.publicList===true;
  if (!shared && !session?.cookie) throw new Failure('auth-required');
  const api=async(method,params={})=>{
    const {body}=await qq[method]({...params,...(shared?{}:{cookie:session.cookie})});
    if ([301,401,1000,1001].includes(+body?.code)) throw new Failure('auth-required');
    if (![0,200].includes(+body?.code)) throw new Failure('unavailable');
    return body;
  };
  if(q.op==='playlist-create' || q.op==='playlist-add') {
    const create=q.op==='playlist-create';
    const param=create?{dirName:q.name}:{
      dirId:Number(q.destination.dirId),tid:Number(q.destination.id),bFmtUtf8:true,
      v_songInfo:q.songs.map(s=>({songId:+s.songId,
        songType:!s.songType || s.songType===1?0:[5,111,112,113].includes(s.songType)?s.songType:1}))
    };
    const {body,status}=await qq.requestCgi(
      'music.musicasset.'+(create?'PlaylistBaseWrite':'PlaylistDetailWrite'),
      create?'AddPlaylist':'AddSonglist',param,{cookie:session.cookie,platform:'web',timeout:12500});
    if(status===401 || [301,401,1000,1001].includes(+body?.code)) throw new Failure('auth-required');
    if(status===429) throw new Failure('rate-limited');
    if(status!==200 || (body?.code!=null && +body.code!==0) || ![0,'0'].includes(body?.retCode))
      throw new Failure('unavailable');
    if(!create) return {accepted:q.songs.length};
    const id=text(body.result?.tid),dirId=text(body.result?.dirId);
    if(!safeId(id) || !safeId(dirId)) throw new Failure('invalid-response');
    return {destination:{provider:'tx',id,dirId}};
  }
  if (q.op==='web-auth') {
    const uin=String(session.uin||'').replace(/^o0*/,'');
    if (!positiveId(uin) || !/(?:^|; )(?:qm_keyst|qqmusic_key)=[^;]+/.test(session.cookie))
      throw new Failure('auth-required');
    const status=await api('login_status');
    const verified=String(status.uin || status.account?.userId || '').replace(/^o0*/,'');
    if ((status.isLogin ?? status.data?.isLogin ?? status.login)!==true || (verified && verified!==uin))
      throw new Failure('auth-required');
    return {auth:{name:'QQ 音乐用户',session:{uin,cookie:session.cookie}}};
  }
  if (q.op==='library') {
    const {data}=await api('user_playlist',{uin:session.uin});
    const rows=[data?.list,data?.playlists,data?.playlist,data?.dirlist,data?.disslist,
      data?.created,data?.collected,data?.favlist,data?.v_playlist,data?.data?.list].filter(Array.isArray);
    if (!rows.length) throw new Failure('invalid-response');
    return listPage(rows.flat(),v=>{
      const item=playlist('tx',v.tid || v.dissid || v.disstid || v.id,
        v.dissname || v.name || v.title || v.dirname || v.dirName,
        v.song_cnt || v.songnum || v.song_count || v.songNum);
      if(item) Object.assign(item,artwork(v.logo || v.cover || v.picurl || v.diss_cover));
      const dirId=text(v.dirId??v.dirid);
      if(item && safeId(dirId) && !v.invalid &&
        (String(v.uin)===String(session.uin) || data.created?.includes(v) || data.v_playlist?.includes(v))) {
        item.dirId=dirId; item.owned=true;
      }
      return item;
    },0,null,{hasMore:false});
  }
  if (q.op==='tracks') {
    if (!safeId(String(q.item.id))) throw new Failure('invalid');
    const d=await api('playlist_track_all',{id:q.item.id,limit,offset});
    const result=listPage(d.songs,qqSong,offset,d.total);
    if(d.raw?.dirinfo) result.listTitle=text(d.raw.dirinfo.title||d.raw.dirinfo.dirName);
    if(d.raw?.hasmore && d.songs.length>0) result.next=offset+d.songs.length;
    return result;
  }
  if (!/^[a-z0-9]{1,48}$/i.test(q.item.id)) throw new Failure('invalid');
  const type={standard:'128',high:'320',lossless:'flac'}[q.quality];
  const d=await api('song_url',{id:q.item.id,type});
  return result(d.data?.[0]?.url,q.quality);
}

function cloudSong(s) {
  const album=s?.al || s?.album;
  return song('wy',s?.id,s?.name,names(s?.ar || s?.artists),album?.name,
    (s?.dt ?? s?.duration)/1000,{albumId:text(album?.id),...artwork(album?.picUrl)});
}
async function netease(q,{poll,request=read}) {
  const origin='https://music.163.com/';
  const session=q.auth?.session;
  const offset=q.offset || 0;
  const api=async(path,params={},cookie=session?.cookie)=>{
    const r=await request(origin+'api/'+path,params,origin,cookie);
    if ([301,401,-460].includes(+r.data.code)) throw new Failure('auth-required');
    if ([405,406,429].includes(+r.data.code)) throw new Failure('verify');
    if (+r.data.code!==200 && ![800,801,802,803].includes(+r.data.code)) throw new Failure('unavailable');
    return r;
  };
  async function signedIn(cookie,profile) {
    if (!cookie.includes('MUSIC_U=')) throw new Failure('auth-required');
    const data=profile?.account?.id || profile?.profile?.userId
      ? profile : (await api('nuser/account/get',{},cookie)).data;
    const uid=data.account?.id || data.profile?.userId;
    if (!positiveId(uid)) throw new Failure('auth-required');
    return {auth:{name:text(data.profile?.nickname) || '网易云用户',session:{cookie,uid}}};
  }
  if (q.op==='web-auth') return signedIn(session.cookie);
  if (q.op==='sms-send' || (q.op==='login' && q.loginMethod==='sms')) {
    const sending=q.op==='sms-send';
    const path=sending?'sms/captcha/sent':'w/login/cellphone';
    const params=sending?{ctcode:'86',cellphone:q.phone}
      :{countrycode:'86',phone:q.phone,captcha:q.smsCode,rememberLogin:'false'};
    // Only the HTTPS POST body carries the phone and one-time code.
    const {data,cookies}=await request(origin+'api/'+path,params,origin,'',false,true);
    if ([405,406,-460,302].includes(+data.code) || data.captchaUrl || data.verifyUrl)
      throw new Failure('verify');
    if ([429,415].includes(+data.code)) throw new Failure('rate-limited');
    if (+data.code!==200) throw new Failure(sending?'sms-failed':'sms-invalid');
    if (sending) return {sent:true};
    return signedIn(sessionCookies(cookies,['MUSIC_U','__csrf']),data);
  }
  if (q.op==='login') {
    const {data:{unikey}}=await api('login/qrcode/unikey',{type:1});
    if (!unikey) throw new Failure('invalid-response');
    let cookie;
    const url=origin+'login?codekey='+encodeURIComponent(unikey);
    await poll(await toDataURL(url),async()=>{
      const response=await api('login/qrcode/client/login',{key:unikey,type:1,timestamp:Date.now()});
      if (response.data.code===803) {
        cookie=sessionCookies(response.cookies,['MUSIC_U','__csrf']);
        if (!cookie.includes('MUSIC_U=')) throw new Failure('auth-required');
        return 'confirmed';
      }
      return ({800:'expired',801:'waiting',802:'scanned'})[response.data.code] || 'expired';
    },url);
    return signedIn(cookie);
  }
  if (q.op==='search') {
    const params={s:q.query,type:1,limit,offset};
    // Cloud search includes the album image in the same anonymous response.
    const {data}=await api('cloudsearch/pc',params,'').catch(error=>{
      if(error.code!=='unavailable' && error.code!=='invalid-response') throw error;
      return api('search/get/web',params,'');
    });
    const d=data.result;
    return listPage(d?.songs || (d?.songCount===0 ? [] : null),cloudSong,offset,d?.songCount);
  }
  if (!(q.op==='tracks' && q.item.publicList===true) && (!session?.cookie || !positiveId(session.uid)))
    throw new Failure('auth-required');
  if(q.op==='playlist-create' || q.op==='playlist-add') {
    const create=q.op==='playlist-create';
    const token=session.cookie.match(/(?:^|;\s*)__csrf=([^;]+)/)?.[1];
    const params=create?{name:q.name,type:'NORMAL',privacy:10}:
      {pid:q.destination.id,op:'add',trackIds:JSON.stringify(q.songs.map(s=>s.id)),imme:'true'};
    if(token) params.csrf_token=token;
    const {data}=await request(origin+'api/playlist/'+(create?'create':'manipulate/tracks'),
      params,origin,session.cookie,false,true);
    if([301,401,-460].includes(+data.code)) throw new Failure('auth-required');
    if([405,406,429].includes(+data.code)) throw new Failure('verify');
    if(+data.code!==200) throw new Failure('unavailable');
    if(!create) return {accepted:q.songs.length};
    const id=text(data.id || data.playlist?.id);
    if(!positiveId(id)) throw new Failure('invalid-response');
    return {destination:{provider:'wy',id}};
  }
  if (q.op==='library') {
    const {data}=await api('user/playlist',{uid:session.uid,limit,offset});
    return listPage(data.playlist,v=>{
      const item=playlist('wy',v.id,v.name,v.trackCount);
      if(item) Object.assign(item,artwork(v.coverImgUrl || v.picUrl));
      if(item) item.owned=String(v.userId??v.creator?.userId)===String(session.uid) && !v.subscribed;
      return item;
    },offset,null,
      {hasMore:data.more ?? data.playlist?.length===limit,nextOffset:offset+limit});
  }
  if (!positiveId(q.item.id)) throw new Failure('invalid');
  if (q.op==='tracks') {
    const {data}=await api('v6/playlist/detail',{id:q.item.id,n:limit,s:0});
    const d=data.playlist || data.result;
    if (!d) throw new Failure('invalid-response');
    const meta={listTitle:text(d.name),total:Math.max(number(d.trackCount),d.trackIds?.length||0,d.tracks?.length||0)};
    if (!d.trackIds) return {...listPage(d.tracks?.slice(offset,offset+limit),cloudSong,offset,d.tracks?.length),...meta};
    if(!Array.isArray(d.trackIds)) throw new Failure('invalid-response');
    const ids=d.trackIds.slice(offset,offset+limit).map(t=>t.id).filter(positiveId);
    const found=new Map((d.tracks||[]).map(s=>[String(s.id),s]));
    const missing=ids.filter(id=>!found.has(String(id)));
    if(missing.length) {
      const detail=await api('v3/song/detail',{c:JSON.stringify(missing.map(id=>({id})))});
      if(!Array.isArray(detail.data.songs)) throw new Failure('invalid-response');
      for(const s of detail.data.songs) found.set(String(s.id),s);
    }
    const rows=ids.map(id=>found.get(String(id))).filter(Boolean);
    return {...listPage(rows,cloudSong,offset,null,
      {hasMore:offset+limit<d.trackIds.length,nextOffset:offset+limit}),...meta};
  }
  const br={standard:128000,high:320000,lossless:999000}[q.quality];
  const {data}=await api('song/enhance/player/url',{ids:JSON.stringify([Number(q.item.id)]),br});
  const item=data.data?.[0];
  if (item?.freeTrialInfo || item?.trialMode>0) throw new Failure('preview');
  const actual=item?.br>320000?'lossless':item?.br>=256000?'high':'standard';
  return result(item?.url,actual);
}

function biliSong(v) {
  if (!v || (v.type && !['video',2,12].includes(v.type))) return;
  let seconds=v.duration;
  if (typeof seconds==='string' && seconds.includes(':'))
    seconds=seconds.split(':').reduce((n,s)=>n*60+number(s),0);
  const audio=v.type===12;
  return song('bili',audio?'au'+v.id:v.bvid || v.bv_id || v.aid && 'av'+v.aid,v.title,
    v.author || v.upper?.name || v.owner?.name,v.typename || v.tname || (audio?'音频':'音乐区'),seconds,
    {...artwork(v.pic || v.cover),cid:text(v.cid),aid:text(v.aid || (audio?'':v.id))});
}
async function bilibili(q,{poll,request=read}) {
  const site='https://www.bilibili.com/';
  const session=q.auth?.session;
  const offset=q.offset || 0;
  const api=async(path,params={},login=false)=>{
    const host=login?'https://passport.bilibili.com':'https://api.bilibili.com';
    const r=await request(host+path,params,site,login?'':session?.cookie);
    switch (+r.data.code) {
      case 0: return {data:r.data.data,cookies:r.cookies};
      case -101: case -111: throw new Failure('auth-required');
      case -10403: throw new Failure('region-restricted');
      case -352: case -412: case -509: case -403: throw new Failure('verify');
      default: throw new Failure('unavailable');
    }
  };
  if (q.op==='login') {
    const {data:qr}=await api('/x/passport-login/web/qrcode/generate',{},true);
    if (!qr?.qrcode_key || !/^https:\/\/[a-z0-9.-]+\.bilibili\.com\//i.test(qr.url))
      throw new Failure('invalid-response');
    let auth;
    await poll(await toDataURL(qr.url),async()=>{
      const {data,cookies}=await api('/x/passport-login/web/qrcode/poll',{qrcode_key:qr.qrcode_key},true);
      if (data.code===0) {
        const cookie=sessionCookies(cookies,['SESSDATA','bili_jct','DedeUserID','DedeUserID__ckMd5','sid']);
        const uid=cookie.match(/(?:^|; )DedeUserID=(\d+)/)?.[1];
        if (!positiveId(uid) || !cookie.includes('SESSDATA=')) throw new Failure('auth-required');
        auth={name:'哔哩哔哩用户',session:{cookie,uid}};
        return 'confirmed';
      }
      return ({86101:'waiting',86090:'scanned',86038:'expired'})[data.code] || 'expired';
    },qr.url);
    return {auth};
  }
  if (q.op==='web-auth') {
    if (!positiveId(session.uid) || !/(?:^|; )SESSDATA=[^;]+/.test(session.cookie))
      throw new Failure('auth-required');
    const {data}=await api('/x/web-interface/nav');
    if (!data?.isLogin || String(data.mid)!==session.uid) throw new Failure('auth-required');
    return {auth:{name:text(data.uname)||'哔哩哔哩用户',session:{uid:session.uid,cookie:session.cookie}}};
  }
  const size=20, pn=1+Math.floor(offset/size);
  const view=async id=>{
    if (!/^BV[a-z0-9]{10}$/i.test(id)) throw new Failure('invalid');
    return (await api('/x/web-interface/view',{bvid:id})).data;
  };
  if (q.op==='search') {
    let query=q.query;
    const link=query.match(/^https:\/\/(?:www\.|m\.)?bilibili\.com\/(?:video|audio)\/(BV[a-z0-9]{10}|au\d{1,18})(?:[/?#].*)?$/i);
    if(link) query=link[1];
    if (/^au\d{1,18}$/i.test(query)) {
      const sid=query.slice(2);
      const {data}=await api('/audio/music-service-c/web/song/info',{sid});
      const track=biliSong({...data,type:12,id:sid,author:data?.author||data?.uname});
      if(!track) throw new Failure('unavailable');
      return {items:[track],next:-1};
    }
    if (/^BV[a-z0-9]{10}$/i.test(query)) {
      const track=biliSong(await view('BV'+query.slice(2)));
      return {items:track?[track]:[],next:-1};
    }
    const {data}=await api('/x/web-interface/search/type',
      {search_type:'video',tids:3,keyword:q.query,page:pn,page_size:size});
    return listPage(data?.result || (data?.numResults===0?[]:null),biliSong,offset,null,
                    {hasMore:pn<data?.numPages,nextOffset:offset+size});
  }
  if (!(q.op==='tracks' && q.item.publicList===true) && (!session?.cookie || !positiveId(session.uid)))
    throw new Failure('auth-required');
  if(q.op==='playlist-add') {
    const csrf=session.cookie.match(/(?:^|;\s*)bili_jct=([^;]+)/)?.[1];
    if(!csrf) throw new Failure('auth-required');
    const item=q.songs[0],audio=item.id.startsWith('au');
    const {data}=await request('https://api.bilibili.com/x/v3/fav/resource/deal',
      {rid:audio?item.id.slice(2):item.aid,type:audio?12:2,add_media_ids:q.destination.id,csrf},
      site,session.cookie,false,true);
    if([-101,-111].includes(+data.code)) throw new Failure('auth-required');
    if(+data.code!==0) throw new Failure('unavailable');
    return {accepted:1};
  }
  if (q.op==='library') {
    const {data}=await api('/x/v3/fav/folder/created/list-all',{up_mid:session.uid});
    return listPage(data?.list || [],v=>{
      const item=playlist('bili',v.id,v.title,v.media_count);
      if(item) Object.assign(item,artwork(v.cover));
      if(item) item.owned=true;
      return item;
    },0,null,{hasMore:false});
  }
  if (q.op==='tracks') {
    if (!positiveId(q.item.id)) throw new Failure('invalid');
    const {data}=await api('/x/v3/fav/resource/list',{media_id:q.item.id,pn,ps:size});
    return {...listPage(data?.medias || [],biliSong,offset,data?.info?.media_count,
      {hasMore:data?.has_more,nextOffset:offset+size}),listTitle:text(data?.info?.title)};
  }
  const id=q.item.id;
  if (/^au\d+$/.test(id)) {
    const {data}=await api('/audio/music-service-c/web/url',{sid:id.slice(2),
      privilege:2,quality:{standard:0,high:1,lossless:2}[q.quality]});
    if (data?.isTrial) throw new Failure('preview');
    return result(data?.cdns?.[0],['standard','high','lossless'][data?.type] || q.quality);
  }
  const cid=q.item.cid || (await view(id)).cid;
  if (!positiveId(cid)) throw new Failure('invalid-response');
  const {data}=await api('/x/player/playurl',{bvid:id,cid,fnval:16,fnver:0});
  if (data?.is_preview) throw new Failure('preview');
  const audio=(data?.dash?.audio || []).filter(v=>v.baseUrl || v.base_url).sort((a,b)=>a.bandwidth-b.bandwidth);
  const selected=q.quality==='standard'?audio.find(v=>v.bandwidth>=100000) || audio[0]:audio.at(-1);
  return result(selected?.baseUrl || selected?.base_url,selected?.bandwidth>160000?'high':'standard');
}

async function kuwo(q,{request=read}) {
  const offset=q.offset || 0;
  // Explicit public playlist links contain a numeric id. Never follow arbitrary input URLs.
  const shared=q.op==='search' && q.query.match(/^https?:\/\/(?:(?:www|m)\.)?kuwo\.cn\/(?:playlist_detail|h5app\/playlist)\/([1-9]\d{0,18})(?:[/?#].*)?$/i);
  if (shared || q.op==='tracks') {
    const pid=shared?shared[1]:q.item?.id;
    if (!positiveId(pid)) throw new Failure('invalid');
    const {data}=await request('https://nplserver.kuwo.cn/pl.svc',
      {op:'getlistinfo',pid,pn:Math.floor(offset/limit),rn:limit,encode:'utf8',keyset:'pl2012',identity:'kuwo',
        vipver:'MUSIC_9.1.1.2_BCS2'},
      'https://www.kuwo.cn/','',true);
    if(!Array.isArray(data.musiclist) || data.ispub===false || data.ispub==='false'
        || (data.result && data.result!=='ok')) throw new Failure('unavailable');
    if(shared) return {items:[{...playlist('kw',pid,data.title||data.name||'酷我歌单',data.total),publicList:true}],next:-1};
    if(!data.musiclist.length && offset<Number(data.total)) throw new Failure('unavailable');
    return {...listPage(data.musiclist,s=>song('kw',text(s.id||s.musicrid).replace(/^MUSIC_/,''),
      s.name||s.songname,s.artist,s.album,s.duration,{albumId:text(s.albumid),...artwork(s.albumpic || s.pic)}),offset,data.total),
      listTitle:text(data.title||data.name)};
  }
  if (q.op!=='search') throw new Failure('unsupported');
  const {data}=await request('https://search.kuwo.cn/r.s',
    {all:q.query,pn:Math.floor(offset/limit),rn:limit,ft:'music',client:'kt',rformat:'json',encoding:'utf8'},
    'https://www.kuwo.cn/','',true);
  return listPage(data.abslist,s=>song('kw',text(s.MUSICRID).replace(/^MUSIC_/,''),
    s.SONGNAME || s.NAME,s.ARTIST,s.ALBUM,s.DURATION, {albumId:text(s.ALBUMID),
      ...artwork(typeof s.web_albumpic_short==='string' && s.web_albumpic_short?'https://img4.kuwo.cn/star/albumcover/'+s.web_albumpic_short.replace(/^120\//,'300/'):s.PICPATH)}),offset,data.TOTAL);
}

function miguSong(row) {
  const s=row?.song || row?.music || row;
  const image=s?.img2 || s?.img1 || s?.albumPic;
  return song('mg',s?.copyrightId,s?.songName||s?.name,names(s?.singerList)||s?.singer,
    s?.album,s?.duration,{...artwork(image?.startsWith?.('/data/')?'https://d.musicapp.migu.cn'+image:image),
      songId:text(s?.songId),contentId:text(s?.contentId),albumId:text(s?.albumId)});
}
function mgData(response) {
  if (!response || typeof response!=='object') throw new Failure('invalid-response');
  if (response.code!=null && !['000000','200','0'].includes(String(response.code))) {
    if (/登录|失效|token|授权/i.test(response.info||response.message||'')) throw new Failure('auth-required');
    throw new Failure('unavailable');
  }
  return response.data ?? response;
}
function mgRows(data) {
  const rows=[data,data?.musicList,data?.musicLists,data?.list,data?.items,data?.contentList,
    data?.songList,data?.playLists,data?.playlistList,data?.resultList,data?.data].find(Array.isArray);
  if (!rows) throw new Failure('invalid-response');
  return rows;
}
async function migu(q,{mg=require('migu-api-enhanced')}) {
  const size=20, offset=q.offset || 0, pn=1+Math.floor(offset/size);
  if (q.op==='search') {
    const response=await mg.searchSong(q.query,pn);
    if (response?.code!=='000000') throw new Failure('unavailable');
    const {items,hasNext}=response.data;
    return listPage(items,miguSong,offset,null,{hasMore:hasNext,nextOffset:offset+size});
  }
  const token=q.auth?.session?.pacmtoken;
  if (!(q.op==='tracks' && q.item.publicList===true) && (!token || /[;\s]/.test(token)))
    throw new Failure('auth-required');
  if(q.op==='playlist-create' || q.op==='playlist-add') {
    const create=q.op==='playlist-create';
    const response=create?await mg.addUserMyList(token,q.name):
      await mg.addSongToMyList(token,q.destination.id,q.songs.map(s=>s.contentId).join(','));
    const d=mgData(response?.data);
    if(response?.data?.code==null) throw new Failure('invalid-response');
    if(!create) return {accepted:q.songs.length};
    const id=text(d?.musicListId??d?.playListId??d?.id??d);
    if(!positiveId(id)) throw new Failure('invalid-response');
    return {destination:{provider:'mg',id}};
  }
  if (q.op==='web-auth') {
    const r=await mg.queryUserInfo(token);
    const user=mgData(r?.data);
    if (!(user?.userId || user?.userInfo?.userId || user?.uid || user?.userNo || user?.nickName || user?.nickname))
      throw new Failure('auth-required');
    return {auth:{name:'咪咕音乐用户',session:{pacmtoken:r.newPacmToken||token}}};
  }
  if (q.op==='library') {
    const mine=await mg.getUserMyList(token,0,pn,size);
    const own=mgData(mine?.data);
    const saved=mgData((await mg.getUserCollectList(mine.newPacmToken||token,pn,size))?.data);
    const created=mgRows(own), collected=mgRows(saved);
    const more=(data,rows)=>data?.hasNext ?? (data?.totalCount!=null?offset+size<+data.totalCount:rows.length>=size);
    const convert=row=>{
      const v=row?.musicList || row?.playList || row?.playlist || row?.resource || row;
      const entry=playlist('mg',v?.musicListId||v?.playlistId||v?.playListId||v?.id||v?.contentId,
        v?.musicListName||v?.playlistName||v?.title||v?.name,v?.musicNum||v?.songCount||v?.songNum);
      if (entry) Object.assign(entry,{owned:created.includes(row)},artwork(v.cover || v.img || v.imageUrl));
      return entry;
    };
    return listPage([...created,...collected],convert,offset,null,
      {hasMore:more(own,created)||more(saved,collected),nextOffset:offset+size});
  }
  if (q.op==='tracks') {
    if (!positiveId(q.item.id)) throw new Failure('invalid');
    const data=mgData(q.item.owned?(await mg.getUserLikeList(q.item.id,pn,size,token))?.data
        :await mg.getPlaylistSong(q.item.id,pn,size));
    const rows=mgRows(data);
    return listPage(rows,miguSong,offset,data?.totalCount,{hasMore:data?.hasNext ??
      (data?.totalCount!=null?offset+size<+data.totalCount:rows.length>=size),nextOffset:offset+size});
  }
  if(q.op!=='audio') throw new Failure('unsupported');
  if(!positiveId(q.item.contentId) || !/^[a-z0-9_-]{1,100}$/i.test(q.item.id)) throw new Failure('invalid');
  const tone={standard:'PQ',high:'HQ',lossless:'SQ'}[q.quality];
  const data=mgData(await mg.getUrlV2(q.item.contentId,q.item.id,tone,token));
  if (data?.isTrial===true || +data?.isTrial>0 || data?.preview || data?.audition)
    throw new Failure('preview');
  const actual=({PQ:'standard',HQ:'high',SQ:'lossless',ZQ:'lossless'})[data?.toneFlag];
  return result(data?.url||data?.playUrl||data?.listenUrl,actual||q.quality);
}
module.exports={tx:tencent,wy:netease,bili:bilibili,kw:kuwo,mg:migu,read};
