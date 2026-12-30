'use strict';
const { setTimeout: sleep } = require('node:timers/promises');
const { Failure, artwork, limit, quality, text, kgList, kgSong, kgPlaylist, kgAudio, bdSong, bdPlaylists, page, mediaUrl } = require('./catalog.cjs');
const transfer=require('./playlist.cjs');

function parameters(q) {
  const offset = Number(q.offset || 0);
  if (!Number.isSafeInteger(offset) || offset < 0 || offset > 1000000) throw new Failure('invalid');
  return {limit,offset};
}

// One process owns one login dialogue, including cancellation and expiry.
async function poll(image, send, check, wait = sleep, confirmation) {
  if (typeof image!=='string' || !/^data:image\/(?:png|jpeg|gif);base64,/.test(image) ||
      image.length > 300000) throw new Failure('invalid');
  send({event:'qr',image,...(confirmation?{confirmation}:{})});
  const expires = Date.now() + 150000;
  let scanned = false;
  while (Date.now() < expires) {
    await wait(2500);
    const state = await check();
    if (state === 'confirmed') return;
    if (state === 'expired') break;
    if (state === 'scanned' && !scanned) {
      scanned = true;
      send({event:'scanned'});
    }
  }
  throw new Failure('expired');
}

async function bodian(q, send, makeApi, wait, appLogin) {
  const sessions = {
    value:q.auth?.session ?? null, revision:0, get() {return this.value;},
    set(value) {this.value=value; this.revision++;}, clear() {this.set(null);}
  };
  const deviceId = q.device;
  const api = (makeApi ?? require('bodian-music-api').createBodianApi)({deviceId,sessions});
  async function request(name, params = {}) {
    const res = await api.request(name, params);
    if (!res.ok) throw new Failure(res.error.code);
    return res.data;
  }
  const p = parameters(q);
  switch (q.op) {
    case 'discover': {
      const {lists} = await request('recommendations');
      if (!Array.isArray(lists)) throw new Failure('invalid-response');
      const seen = new Set(), items = [];
      for (const group of lists) {
        if (!Array.isArray(group?.playLists)) continue;
        for (const row of group.playLists) {
          if (![0, '0', false].includes(row?.isPrivate)) continue;
          const id = String(row.id), source = Number(row.sourceType), title = text(row.name);
          if (!transfer.numeric(id) || seen.has(id) || !title || ![1,2,3,4,5,6].includes(source) ||
              (typeof row.id==='number' && !Number.isSafeInteger(row.id))) continue;
          seen.add(id);
          const count = Number(row.musicCount);
          items.push({provider:'bd',kind:'playlist',id,title,source,publicList:true,...artwork(row.pic || row.cover || row.img),
            count:Number.isSafeInteger(count) && count>0 ? count : 0});
          if (items.length===200) return {items,next:-1};
        }
      }
      return {items,next:-1};
    }
    case 'playlist-add':
      await request('playlist_tracks_add',{id:q.destination.id,trackIds:q.songs.map(s=>s.id).join(',')});
      return {accepted:q.songs.length};
    case 'login': {
      const {key} = await request('login_qr_key');
      try {
        const {imageUrl} = await request('login_qr_create',{key});
        const url=appLogin?'https://bodian-oia.kuwo.cn/bodian/download.html?'+
          new URLSearchParams({pageName:'login_pc',pt:'3',id:key}):null;
        await poll(imageUrl,send, async () => (await request('login_qr_check',{key})).state,wait,url);
        const session = sessions.get();
        if (!session?.uid || !session.token) throw new Failure('invalid');
        return {auth:{session, name:text(session.user?.nickname) || '波点用户'}};
      } finally { await api.request('login_qr_cancel',{key}).catch(()=>{}); }
    }
    case 'library': {
      const d = await request('user_playlists',p);
      const items = bdPlaylists(d,p.offset===0);
      return page(items,p.offset,null,0,d.collected?.bodianPagination);
    }
    case 'tracks':
    case 'search': {
      const d = q.op==='tracks'
        ? await request('playlist_tracks',{id:q.item.id,source:q.item.source,...p})
        : await request('search',{query:q.query,...p});
      const rows = d.resultList ?? d.list;
      if (!Array.isArray(rows)) throw new Failure('invalid');
      return page(rows.map(bdSong),p.offset,d.total,rows.length,d.bodianPagination);
    }
    case 'audio': {
      if (!sessions.get()) throw new Failure('auth-required');
      const result = await request('audio',{id:q.item.id,quality:q.quality,freeSign:q.item.freeSign || ''});
      if (result.preview) throw new Failure('preview');
      const url = mediaUrl(result.url);
      if (!url) throw new Failure('not-playable');
      return {url,quality:result.quality};
    }
    default: throw new Failure('invalid');
  }
}

function kgClient(lite=true,qqLogin=false) {
  const previous=process.env.platform;
  process.env.platform=lite?'lite':'';
  const {fromSdk,sdk}=require('./kg-bindings.cjs').bindings();
  const edition=fromSdk('./util');
  // The SDK caches the edition on import but reads the environment again
  // for each request. Never send a code with mismatched edition parameters.
  if (edition.isLite!==lite) {
    if (previous===undefined) delete process.env.platform;
    else process.env.platform=previous;
    throw new Failure('edition-mismatch');
  }
  // v1.6.3's captcha_sent passes {mid} to createRequest, which only reads
  // KUGOU_API_MID. Keep the original module and supply the expected key.
  const captcha=fromSdk('./module/captcha_sent');
  sdk.captcha_sent=params=>captcha(params,options=>sdk.createRequest({...options,
    cookie:{KUGOU_API_MID:params.cookie.KUGOU_API_MID}}));
  const axios = fromSdk('axios');
  // Keep account data on HTTPS. No HTTP fallback, certificate exceptions or redirects.
  axios.interceptors.request.use(config => {
    // QQ QR requests use absolute HTTPS URLs. Limit them to the login flow.
    if (qqLogin && !config.baseURL) {
      const target=new URL(config.url);
      const allowed=['openmobile.qq.com','xui.ptlogin2.qq.com','ssl.ptlogin2.qq.com',
        'ptlogin2.qq.com','graph.qq.com','connect.qq.com','openapi.qzone.qq.com'];
      if (!allowed.includes(target.hostname) || target.port || target.username || target.password
          || !['http:','https:'].includes(target.protocol)) throw new Failure('invalid');
      target.protocol='https:';
      config.url=target.href;
      // The SDK shares one parameter bag with the final KuGou request.
      // Filter its device and membership fields before contacting QQ.
      const header=config.headers.get('Cookie');
      if(header) config.headers.set('Cookie',String(header).split(';').map(p=>p.trim())
        .filter(p=>p && !/^(?:KUGOU_API_\w+|dfid|userid|token|vip_type|vip_token|t1)=/i.test(p)).join('; '));
      config.maxRedirects=0;
      config.maxContentLength=1024*1024;
      config.timeout=12500;
      return config;
    }
    const host = new URL(config.baseURL);
    if (!host.hostname.endsWith('.kugou.com') || host.port || host.username || host.password
        || !/^\/(?!\/)/.test(config.url)) throw new Failure('invalid');
    if (['/v7/send_mobile_code','/v7/login_by_verifycode'].includes(config.url) &&
        (config.params?.appid!==edition.appid || config.params?.clientver!==edition.clientver))
      throw new Failure('edition-mismatch');
    if(host.hostname==='login.user.kugou.com') {
      // The legacy SMS and session refresh modules name an HTTP-only backend.
      // Use the same TLS gateway and login route as the SDK's QQ exchange.
      config.headers.set('x-router',host.hostname);
      config.baseURL='https://gateway.kugou.com';
    } else {
      host.protocol='https:';
      config.baseURL=host.origin;
    }
    config.maxRedirects=0;
    config.maxContentLength=8*1024*1024;
    config.timeout=11500;
    return config;
  });
  axios.interceptors.response.use(r => {
    if (r.headers['ssa-code'] || r.headers['SSA-CODE']) throw new Failure('verify');
    return r;
  });
  return {sdk,mid:fromSdk('./util').calculateMid};
}

function kgError(e) {
  const b=e?.body ?? e;
  if (e instanceof Failure) return e;
  if (b?.msg instanceof Failure) return b.msg;
  if (b?.msg?.body && b.msg!==e) return kgError(b.msg);
  const code=Number(b?.error_code ?? b?.errcode ?? 0);
  const reason=String(b?.msg ?? b?.error_msg ?? '');
  if ([20028,34123,34139].includes(code) || b?.ssaCode || /滑块|安全验证/.test(reason)) return new Failure('verify');
  if ([20015,30799].includes(code)) return new Failure('sms-limit');
  if (code===20014 || b?.msg?.response?.status===429 || /频繁|次数上限/.test(reason))
    return new Failure('rate-limited');
  if (code===34175) return new Failure('multi-account');
  if ([20020,20021,34182].includes(code) || /短信|验证码/.test(reason)) return new Failure('sms-invalid');
  if ([152,20017,20018].includes(code) || /登录失效|未登[录陆]|过期|token/i.test(reason)) return new Failure('auth-required');
  if (/验证/.test(reason)) return new Failure('verify');
  if (/地区|海外|区域/.test(reason)) return new Failure('region-restricted');
  if (code) return new Failure('refused', String(code));
  return new Failure('network');
}

// KuGou may ask which account the verified phone belongs to. Only return
// numeric identifiers to the private dialog, never the complete user objects.
function kgAccountChoice(data) {
  const rows=[data?.userlist,data?.user_list,data?.users,data?.list,data].find(Array.isArray) || [];
  const choices=new Set();
  for(const row of rows) {
    const id=String(row?.userid ?? row?.user_id ?? row?.uid ?? row);
    if(/^[1-9]\d{0,18}$/.test(id)) choices.add(id);
    if(choices.size===20) break;
  }
  const failure=new Failure('multi-account');
  failure.choices=[...choices];
  return failure;
}

async function kugou(q,send,client,wait,appLogin,request) {
  const lite=q.provider==='kg';
  const {sdk,mid}=client ?? kgClient(lite,q.op==='login' && q.loginMethod==='qq');
  const p=parameters(q);
  const c={KUGOU_API_PLATFORM:lite?'lite':'pc',KUGOU_API_GUID:q.device,KUGOU_API_MID:mid(q.device),
    KUGOU_API_DEV:q.device.slice(0,10).toUpperCase(),KUGOU_API_MAC:'02:00:00:00:00:00',
    ...(q.auth?.session || {})};
  async function call(method,args={}) {
    try {
      const {body}=await sdk[method]({...args,cookie:{...c,...args.cookie},timestamp:Date.now()});
      if (body?.ssaCode || body?.ssa_code || body?.data?.ssaCode) throw new Failure('verify');
      if (!body || body.status===0 || body.status==='0' || Number(body.error_code ?? body.errcode)>0) throw {body};
      if (method==='captcha_sent' && +body.status!==1 && !(body.status==null && [0,'0'].includes(body.error_code)))
        throw new Failure('sms-failed');
      return body.data ?? body;
    } catch(e) {
      const failure=kgError(e);
      if(method==='login_cellphone' && failure.code==='multi-account')
        throw kgAccountChoice(e?.body?.data ?? e?.body ?? e);
      throw failure;
    }
  }
  if (q.op==='sms-send') {
    await call('captcha_sent',{mobile:q.phone});
    return {sent:true};
  }
  if (q.op==='login') {
    const reg=await call('register_dev');
    if (!reg.dfid) throw new Failure('verify');
    c.dfid=reg.dfid;
    let account;
    if (q.loginMethod==='sms') {
      const params={mobile:q.phone,code:q.smsCode};
      if(q.accountId) params.userid=q.accountId;
      account=await call('login_cellphone',params);
      if (!account?.token && [account?.userlist,account?.user_list,account?.users].some(Array.isArray))
        throw kgAccountChoice(account);
      if(q.accountId && String(account?.userid)!==q.accountId) throw new Failure('auth-required');
    } else if (q.loginMethod==='qq') {
      // All polling data stays in this short-lived process. Only the image
      // and the final KuGou session are sent to the player.
      const qr=await call('login_qq_qr_create');
      const {qrsig,ptqrtoken,pt_login_sig,pt_openlogin_data,xlogin_url}=qr;
      if (!qrsig || !ptqrtoken || !pt_login_sig || !pt_openlogin_data ||
          !/^https:\/\/xui\.ptlogin2\.qq\.com\//.test(xlogin_url) || !qr.qrcode)
        throw new Failure('invalid-response');
      const cookie={};
      for (const pair of String(qr.cookie||'').split(';')) {
        const i=pair.indexOf('='),key=pair.slice(0,i).trim();
        if (i>0 && /^[a-z0-9_]{1,60}$/.test(key) && !['userid','token','dfid','vip_token'].includes(key))
          cookie[key]=pair.slice(i+1);
      }
      cookie.qrsig=qrsig;
      cookie.pt_login_sig=pt_login_sig;
      const type=qr.qrcode.startsWith('/9j/')?'jpeg':qr.qrcode.startsWith('R0lGOD')?'gif':'png';
      await poll('data:image/'+type+';base64,'+qr.qrcode,send,async()=>{
        const state=await call('login_qq_qr_check',
          {qrsig,ptqrtoken,pt_login_sig,pt_openlogin_data,xlogin_url,cookie});
        if (state.token && +state.userid>0) {account=state;return 'confirmed';}
        const status=String(state.status);
        if (['wait','66'].includes(status)) return 'waiting';
        if (['67','scanned'].includes(status)) return 'scanned';
        if (status==='68') throw new Failure('login-declined');
        if (['65','expired'].includes(status)) return 'expired';
        throw new Failure('verify');
      },wait);
    } else {
      const start=await call('login_qr_key');
      const key=start.qrcode || start.qrkey || start.key;
      if (!key) throw new Failure('invalid');
      const qr=await call('login_qr_create',{key,qrimg:true});
      await poll(qr.base64,send,async()=>{
        const data=await call('login_qr_check',{key});
        if (+data.status===4) {
          account=data;
          return 'confirmed';
        }
        return ({1:'waiting',2:'scanned'})[data.status] || 'expired';
      },wait,appLogin?qr.url:null);
    }
    if (typeof account?.token!=='string' || !account.token || !/^[1-9]\d{0,18}$/.test(String(account.userid)))
      throw new Failure('invalid-response');
    c.userid=String(account.userid);
    c.token=account.token;
    for (const k of ['vip_type','vip_token','t1']) if (account[k]) c[k]=account[k];
    // The documented account refresh may return the membership for this same QR sign-in.
    // If unavailable, stay signed in and use the regular playback operation.
    if (!c.vip_token) {
      const refreshed=await call('login_token').catch(e=>{
        if (e.code==='verify') throw e;
        return null;
      });
      if (refreshed && String(refreshed.userid)===c.userid && refreshed.token) {
        for (const k of ['token','vip_type','vip_token','t1']) if (refreshed[k]) c[k]=refreshed[k];
      }
    }
    return {auth:{name:text(account.nickname || account.nick_name) || '酷狗用户',session:c}};
  }
  if (!c.token && q.op!=='search' && !(q.op==='tracks' && q.item.publicList)) throw new Failure('auth-required');
  if (q.op==='playlist-create') {
    const d=await call('playlist_add',{name:q.name,type:0,source:0,is_pri:1});
    const id=String(d?.listid??d?.list_id??d?.info?.listid??d?.list?.listid);
    if(!transfer.numeric(id)) throw new Failure('invalid-response');
    return {destination:{provider:q.provider,id}};
  }
  if (q.op==='playlist-add') {
    const rows=q.songs.map(s=>{
      const name=[text(s.artist),text(s.title)].filter(Boolean).join(' - ').replace(/[,|]/g,' ');
      return [name,s.id,s.albumId||0,s.audioId||0].join('|');
    });
    const d=await call('playlist_tracks_add',{listid:q.destination.id,data:rows.join(',')});
    if(!d || d.fail_count>0 || d.fail_list?.length) throw new Failure('unavailable');
    return {accepted:rows.length};
  }
  const paging={page:Math.floor(p.offset/limit)+1,pagesize:limit};
  if (q.op==='audio') {
    const s=q.item;
    if (!/^[a-f0-9]{32}$/i.test(s.id)) throw new Failure('invalid');
    const args={hash:s.id.toLowerCase(),album_id:s.albumId || 0,album_audio_id:s.audioId || 0};
    if (c.vip_token) {
      try {
        const best=kgAudio(await call('song_url_new',args),q.quality,true);
        if (best) return best;
      } catch (e) {
        if (e.code!=='network') throw e;
      }
    }
    const fmt={standard:'128',high:'320',lossless:'flac'}[q.quality];
    const data=await call('song_url',{...args,quality:fmt});
    const audio=kgAudio(data,q.quality,false);
    if (!audio) throw new Failure('not-playable');
    return audio;
  }
  let data;
  if (q.op==='search') data=await call('search',{type:'song',keywords:q.query,...paging});
  else if (q.op==='library') data=await call('user_playlist',paging);
  else if (q.op==='tracks') {
    if(q.item.special && q.item.publicList) {
      const {read}=require('./platforms.cjs');
      const r=await (request??read)('https://mobilecdn.kugou.com/api/v3/special/song',
        {specialid:q.item.id,...paging},'https://www.kugou.com/');
      if(!r.data?.data?.info) throw new Failure('unavailable');
      data=r.data.data;
    } else if (q.item.gid) data=await call('playlist_track_all',{id:q.item.gid,...paging});
    else if (q.item.lid) data=await call('playlist_track_all_new',{listid:q.item.lid,...paging});
    else throw new Failure('invalid');
  } else throw new Failure('invalid');
  const rows=kgList(data);
  const items=rows.map(q.op==='library' ? kgPlaylist : kgSong);
  for (const [i,item] of items.entries()) if (item) {
    item.provider=q.provider;
    if(q.op==='library') item.owned=!!item.lid && (String(rows[i].list_create_userid)===String(c.userid)
        || Number(rows[i].list_create_userid)===0 && Number(rows[i].type)===0);
  }
  if (rows.length && !items.some(Boolean)) throw new Failure('invalid');
  return page(items,p.offset,data.total ?? data.total_count ?? data.totalCount,rows.length);
}

async function run(q,send,clients={}) {
  if(q?.op==='playlist-input') return transfer.prepare(q,clients);
  if(q?.op==='playlist-match') return transfer.match(q,request=>run(request,send,clients));
  if (q?.op==='lyrics') return require('./lyrics.cjs').lyrics(q,clients);
  if (q?.op==='lx-import') {
    if (q.provider!=='lx' || Object.keys(q).some(k=>!['op','provider','link'].includes(k)))
      throw new Failure('invalid');
    const bytes=await require('./lx-https.cjs').download(q.link,clients.download);
    const meta=await require('./lx.cjs').run({op:'lx-info',script:bytes.toString('utf8')});
    return {...meta,scriptBase64:bytes.toString('base64')};
  }
  if (!q || (!['lx-info','lx-audio','lx-download','lx-cache'].includes(q.op) && !/^[a-f0-9]{32}$/.test(q.device)) ||
      (!['kg','kugou','bd','tx','wy','bili','mg','kw'].includes(q.provider) && !(q.provider==='lx' && q.op==='lx-info'))
      || !['search','login','sms-send','web-auth','library','tracks','audio','lx-info','lx-audio','lx-download','lx-cache','discover',
           'playlist-create','playlist-add'].includes(q.op)
      || (q.op==='audio' && !quality.includes(q.quality))
      || (['tracks','audio','lx-audio','lx-download','lx-cache'].includes(q.op) && (!q.item?.id || q.item.provider!==q.provider))
      || (q.op==='search' && (typeof q.query!=='string' || !q.query.trim() || q.query.length > 180)))
    throw new Failure('invalid');
  if (q.op.startsWith('lx-')) {
    const offline=q.op==='lx-cache' || q.op==='lx-download';
    const audio=q.op==='lx-audio' || offline;
    const fields=audio?['op','provider','script','quality','item']:['op','provider','script'];
    if (Object.keys(q).some(k=>!fields.includes(k))) throw new Failure('invalid');
    if (audio) {
      const song=['provider','id','title','artist','album','albumId','seconds','audioId','songId','mediaId','contentId'];
      if (!quality.includes(q.quality) || Object.entries(q.item).some(([key,value])=>
        !song.includes(key) || !['string','number'].includes(typeof value))) throw new Failure('invalid');
    }
    return require('./lx.cjs').run(q);
  }
  if(q.op==='playlist-create' || q.op==='playlist-add') transfer.checkWrite(q);
  q={...q,offset:parameters(q).offset};
  if (q.accountId!=null && (q.op!=='login' || q.loginMethod!=='sms' || q.provider!=='kugou'
      || typeof q.accountId!=='string' || !/^[1-9]\d{0,18}$/.test(q.accountId))) throw new Failure('invalid');
  if (q.op==='sms-send' || q.op==='login') {
    delete q.auth;
    if (q.op==='sms-send' || q.loginMethod==='sms') {
      if (!['kugou','wy'].includes(q.provider)) throw new Failure('unsupported');
      if (q.loginMethod!=='sms' || typeof q.phone!=='string' || !/^1[3-9]\d{9}$/.test(q.phone))
        throw new Failure('phone-invalid');
      if (q.op==='login' && (typeof q.smsCode!=='string' || !/^\d{4,8}$/.test(q.smsCode)))
        throw new Failure('sms-invalid');
    } else if (q.loginMethod!=null && !(q.provider==='tx'
        ? ['qq','wx','mobile'] : ['kg','kugou'].includes(q.provider)?['qr','qq']:['qr']).includes(q.loginMethod)) throw new Failure('unsupported');
  }
  if(q.op==='discover' && (q.provider!=='bd' || q.auth || q.session || q.offset))
    throw new Failure('invalid');
  const publicList=q.op==='tracks' && q.item?.publicList===true;
  if(publicList) {
    if(q.auth || q.item.owned || q.item.lid || q.item.kind!=='playlist') throw new Failure('invalid');
    if(['kg','kugou'].includes(q.provider) && !q.item.special) {
      if(q.item.gid!==q.item.id || !/^collection_\d+(?:_\d+){2,5}$/.test(q.item.gid) ||
          q.item.gid.length>96) throw new Failure('invalid');
    } else if(!transfer.numeric(q.item.id)) throw new Failure('invalid');
  }
  if (q.provider==='kw' && q.op!=='search' && !publicList) throw new Failure('unsupported');
  if (q.provider==='mg' && q.op==='login') throw new Failure('unsupported');
  if (q.op==='web-auth') {
    if (!['tx','wy','mg','bili'].includes(q.provider) || !q.session || q.auth) throw new Failure('invalid');
    const value=q.provider==='mg'?q.session.pacmtoken:q.session.cookie;
    if(typeof value!=='string' || !/^[\x20-\x7e]{1,32768}$/.test(value)) throw new Failure('invalid');
    q.auth={session:q.session};
  }
  if (!publicList && !['login','sms-send','search','discover'].includes(q.op) && !q.auth?.session) throw new Failure('auth-required');
  try {
    if (q.provider==='bd') return await bodian(q,send,clients.bd,clients.wait,clients.appLogin);
    if (q.provider==='kg' || q.provider==='kugou')
      return await kugou(q,send,clients.kg,clients.wait,clients.appLogin,clients.request);
    return await require('./platforms.cjs')[q.provider](q,{
      ...clients, poll:(image,check,url)=>poll(image,send,check,clients.wait,clients.appLogin?url:null)
    });
  } catch (e) {
    if (e instanceof Failure || e.code==='MODULE_NOT_FOUND') throw e;
    throw new Failure('network');
  }
}
module.exports={run,kugou,bodian,poll,kgClient};
