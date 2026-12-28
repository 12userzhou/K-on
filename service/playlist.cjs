'use strict';
// Only identifiers, never an arbitrary pasted URL, reach catalog adapters.
const {Failure,text}=require('./catalog.cjs');
const numeric=id=>typeof id==='string' && /^[1-9]\d{0,18}$/.test(id);
const safeId=id=>numeric(id) && Number.isSafeInteger(+id);
const fail=()=>{throw new Failure('playlist-input');};
const dataFields=['title','artist','album','seconds'];
const targets=['wy','tx','kg','kugou','bd','kw','mg','bili'];
const maxSongs=2000;
const hosts={
  wy:['music.163.com','y.music.163.com','163cn.tv','163cn.com'],
  tx:['y.qq.com','i.y.qq.com','i2.y.qq.com','c.y.qq.com','c6.y.qq.com','u6.y.qq.com'],
  kw:['kuwo.cn','m.kuwo.cn','www.kuwo.cn','t.kuwo.cn'],
  bd:['h5app.kuwo.cn','bodian.kuwo.cn'],
  mg:['music.migu.cn'],
  kugou:['www.kugou.com','kugou.com','m.kugou.com','activity.kugou.com','t.kugou.com','t1.kugou.com'],
  bili:['www.bilibili.com','space.bilibili.com','m.bilibili.com','b23.tv']
};
const shortHosts=new Set(['163cn.tv','163cn.com','c6.y.qq.com','u6.y.qq.com','t.kuwo.cn','t.kugou.com','t1.kugou.com','b23.tv']);
async function shortLink(url) {
  const r=await fetch(url,{redirect:'manual',signal:AbortSignal.timeout(8000)});
  await r.body?.cancel();
  if(r.status===429) throw new Failure('rate-limited');
  if(![301,302,303,307,308].includes(r.status)) fail();
  return r.headers.get('location');
}
async function parseLink(value,resolve=shortLink) {
  if(typeof value!=='string' || value.length>4096 || /[\0\\]/.test(value)) fail();
  const links=value.match(/https?:\/\/[^\s<>"'，。；！、（）【】《》,;!()\]]+/gi);
  if(links && links.length!==1) fail();
  let raw=links?.[0] || 'https://'+value.trim().replace(/^\/\//,'');
  let origin;
  for(let hop=0;hop<=3;hop++) {
    let url;
    try {url=new URL(raw);} catch {fail();}
    const h=url.hostname;
    const p=Object.keys(hosts).find(k=>hosts[k].includes(h));
    if(!p || (origin && origin!==p) || !['http:','https:'].includes(url.protocol)
      || url.username || url.password || url.port || raw.length>4096) fail();
    origin=p;
    const route=url.hash.startsWith('#/')?new URL(url.hash.slice(1),url.origin):url;
    if(route.origin!==url.origin) fail();
    const path=route.pathname.replace(/\/$/,'');
    const get=k=>route.searchParams.get(k);
    const list=(id,extra={})=>{
      if(!numeric(id) && !extra.gid) fail();
      return {kind:'playlist',provider:p,id,publicList:true,...extra};
    };
    if(p==='wy' && /^\/(?:m\/)?playlist(?:\/\d+)?$/.test(path))
      return list(get('id')||path.split('/').pop());
    if(p==='tx') {
      const match=path.match(/^\/(?:n\/ryqq(?:_v2)?\/|portal\/)?playlist(?:\/|_)(\d+)(?:\.html)?$/i);
      if(match) return list(match[1]);
      if(/\/(?:playlist|taoge|playsquare|diss)(?:\/|\.|$)/i.test(path) || /\/(?:taoge|playlist)_?detail(?:\.html)?$/i.test(path))
        return list(get('id')||get('disstid')||get('dissid')||get('tid'));
    }
    if(p==='kw') {
      const match=path.match(/\/(?:playlist_detail|playlist|playlistcontent)\/(\d+)$/i);
      if(match) return list(match[1]);
      if(/\/playlist(?:\/index)?$/i.test(path)) return list(get('pid')||get('id'));
    }
    if(p==='mg' && /\/playlist(?:\/\d+)?$/i.test(path))
      return list(get('playlistId')||get('id')||path.split('/').pop());
    if(p==='bd' && /\/(?:collection|playlist)(?:\.html)?$/i.test(path)) {
      const source=Number(get('source')||5);
      if(![1,2,3,4,5,6].includes(source)) fail();
      return list(get('playlistId')||get('id'),{source});
    }
    if(p==='bili' && /\/(?:favlist|medialist\/detail)(?:\/\d+)?$/i.test(path))
      return list(get('fid')||get('media_id')||path.split('/').pop());
    if(p==='kugou') {
      const gid=get('global_specialid')||get('global_collection_id')||path.match(/\/songlist\/(collection_[0-9_]+)(?:\.html)?$/)?.[1];
      if(/^collection_\d+(?:_\d+){2,5}$/.test(gid) && gid.length<=96) return list(gid,{gid});
      const special=path.match(/\/(?:special\/single|special)\/([1-9]\d{0,18})(?:\.html)?$/);
      if(special) return list(special[1],{special:true});
    }
    const qqCode=(h==='c6.y.qq.com' || h==='u6.y.qq.com') && path==='/base/fcgi-bin/u';
    if(hop===3 || !(shortHosts.has(h) || h==='kuwo.cn' && path.startsWith('/s/')) ||
       !(qqCode || /^\/(?:s\/)?[a-zA-Z0-9_-]{2,100}$/.test(path))) fail();
    // Keep only the opaque share code. Never send copied account/tracking parameters.
    const share=new URL('https://'+h+path);
    if(qqCode) {
      if(!/^[\w-]{2,100}$/.test(get('__') || '')) fail();
      share.searchParams.set('__',get('__'));
    }
    const location=await resolve(share.href);
    if(typeof location!=='string' || !location || /[\s\\]/.test(location)) fail();
    try {raw=new URL(location,share).href;} catch {fail();}
  }
  fail();
}

function parseText(input,format) {
  if(typeof input!=='string' || Buffer.byteLength(input)>512*1024 || input.includes('\0')) fail();
  const lines=input.replace(/^\uFEFF/,'').split(/\r\n?|\n/).map(s=>s.trim()).filter(Boolean);
  const rows=[];
  const m3u=lines.some(line=>line.startsWith('#EXTINF:'));
  let columns;
  for(let line of lines) {
    if(m3u && !line.startsWith('#EXTINF:')) continue; // No file names or media URLs.
    if(line.length>2048) fail();
    let title,artist,album,seconds=0;
    if(m3u) {
      const m=line.match(/^#EXTINF:(-?\d+)[^,]*,(.+)$/);
      if(!m) continue;
      line=m[2].trim(); seconds=Math.max(0,+m[1]);
    }
    if(!m3u && (columns || line.includes('\t') || line.includes(','))) {
      const fields=[];
      let quoted=false,s='';
      for(let i=0;i<line.length;i++) {
        const c=line[i];
        if(c==='"' && quoted && line[i+1]==='"') {s+='"';i++;}
        else if(c==='"') quoted=!quoted;
        else if(!quoted && c===(columns?.sep || (line.includes('\t')?'\t':','))) {fields.push(s.trim());s='';}
        else s+=c;
      }
      fields.push(s.trim());
      if(!columns && !rows.length) {
        const index=regex=>fields.findIndex(v=>regex.test(v));
        const t=index(/^(歌名|歌曲名|歌曲名称|标题|title|name|track name)$/i);
        if(t>=0) {
          columns={sep:line.includes('\t')?'\t':',',title:t,
            artist:index(/^(艺人|歌手名?|歌手名称|artists?|artist name\(s\)|artist name)$/i),
            album:index(/^(专辑名?|专辑名称|album|album name)$/i),
            ms:index(/^(duration \(ms\)|duration_ms)$/i)};
          continue;
        }
      }
      if(columns || !line.includes(' - ')) {
        if(quoted) fail();
        title=fields[columns?.title??0];
        artist=fields[columns?.artist??1];
        album=fields[columns?.album??2];
        seconds=columns?.ms>=0?Math.round(+fields[columns.ms]/1000)||0:0;
      }
    }
    if(title===undefined && !columns) {
      const split=line.indexOf(' - ');
      title=split<0?line:line.slice(0,split);
      artist=split<0?'':line.slice(split+3);
    }
    if(!columns && (m3u || format==='artist') && artist) [title,artist]=[artist,title];
    if(!text(title) || rows.length>=maxSongs || [title,artist,album].some(v=>v && (v.length>240 ||
      /(?:\w+:\/\/|^[a-z]:[\\/]|^\/|^\.{1,2}\/|^(?:cookie|token|authorization)[=:])/i.test(v)))) fail();
    rows.push({title:text(title),artist:text(artist),album:text(album),seconds:Math.min(86400,Math.max(0,seconds))});
  }
  if(!rows.length) fail();
  return {items:rows};
}

const fold=v=>String(v||'').normalize('NFKC').toLowerCase().replace(/[\s\p{P}\p{S}]/gu,'');
const version=/\b(?:live|demo|remix|cover|karaoke|instrumental|acoustic|dj|sped up|slowed)\b|现场|伴奏|翻唱|纯音乐|加速|降调|升调|慢速|钢琴版|重制版/gi;
const base=v=>fold(String(v).replace(/[（(【\[][^()（）【】\[\]]{1,60}[\]】)）]/g,''));
const artists=v=>String(v||'').split(/\s*(?:[、&,，;；/]|(?:feat\.?|ft\.?)\s+)\s*/i).map(fold).filter(Boolean).sort();
function rate(from,to) {
  const t=fold(from.title), u=fold(to.title);
  const a=artists(from.artist),b=artists(to.artist);
  const same=a.length>0 && a.join('|')===b.join('|');
  const shared=a.some(x=>b.includes(x));
  const exact=t && t===u;
  const related=!exact && base(from.title) && base(from.title)===base(to.title);
  const diff=from.seconds && to.seconds?Math.abs(from.seconds-to.seconds):null;
  const album=fold(from.album) && fold(from.album)===fold(to.album);
  const kinds=v=>(String(v).match(version)||[]).map(fold).sort().join('|');
  const conflict=kinds(from.title)!==kinds(to.title);
  const score=(exact?60:related?42:0)+(same?32:shared?18:0)+(album?6:0)+
    (diff===null?0:diff<=3?6:diff<=8?1:-15)-(conflict?40:0);
  return {score,exact:Boolean(exact && same && !conflict && (diff===null || diff<=6))};
}
async function match(q,search) {
  if(!targets.includes(q.provider) || !/^[a-f0-9]{32}$/.test(q.device) || !q.song ||
    Object.keys(q).some(k=>!['op','provider','song','device','term'].includes(k)) ||
    (q.term!=null && (typeof q.term!=='string' || q.term.length>180 || !q.term.trim() || /(:\/\/|[\0\r\n])/.test(q.term))) ||
    (q.song.seconds!=null && (!Number.isFinite(q.song.seconds) || q.song.seconds<0 || q.song.seconds>86400)) ||
    Object.keys(q.song).some(k=>!dataFields.includes(k)) || typeof q.song.title!=='string' ||
    !q.song.title.trim() || !dataFields.slice(0,3).every(k=>q.song[k]==null ||
      typeof q.song[k]==='string' && q.song[k].length<=512 && !/(:\/\/|[\0\r\n])/.test(q.song[k])))
    throw new Failure('invalid');
  const term=(q.term || [q.song.title,q.song.artist].filter(Boolean).join(' ')).slice(0,180).trim();
  const {items}=await search({op:'search',query:term,provider:q.provider,device:q.device});
  const seen=new Set(),results=[];
  for(const item of items) {
    if(!item.id || item.provider!==q.provider || item.kind || seen.has(item.id)) continue;
    seen.add(item.id);
    results.push({item,...rate(q.song,item)});
  }
  results.sort((a,b)=>b.score-a.score);
  const auto=!!results[0]?.exact && !results.some((r,i)=>i>0 && r.exact && r.score===results[0].score &&
    fold(r.item.album)!==fold(results[0].item.album));
  return {items:results.slice(0,8).map(r=>r.item),auto};
}

function checkWrite(q) {
  const invalid=()=>{throw new Failure('invalid');};
  if(!q.auth?.session) throw new Failure('auth-required');
  const create=q.op==='playlist-create';
  if(!targets.includes(q.provider) || q.provider==='kw' ||
      q.confirmed!==true || Object.keys(q).some(k=>!['op','provider','device','auth','confirmed',
        ...(create?['name']:['destination','songs'])].includes(k))) invalid();
  if(create) {
    if(!['tx','wy','kg','kugou','mg'].includes(q.provider) || typeof q.name!=='string' ||
      !q.name.trim() || q.name!==text(q.name) || q.name.length>40) invalid();
    return;
  }
  const dest=q.destination;
  if(!dest || dest.provider!==q.provider || !numeric(dest.id) ||
    Object.keys(dest).some(k=>!['provider','id','dirId'].includes(k)) ||
    !Array.isArray(q.songs) || !q.songs.length || q.songs.length>(q.provider==='bili'?1:50)) invalid();
  if(q.provider==='tx' && (!safeId(dest.dirId) || !safeId(dest.id))) invalid();
  const ids=new Set();
  for(const s of q.songs) {
    if(!s || s.provider!==q.provider || !s.id || typeof s.id!=='string' ||
        Object.keys(s).some(k=>!['provider','id','title','artist','albumId','audioId','songId','songType','contentId','aid'].includes(k))) invalid();
    let key=s.id;
    switch(q.provider) {
      case 'tx':
        if(!safeId(s.songId) || !/^[A-Za-z0-9]{1,48}$/.test(s.id) ||
            (s.songType!=null && (!Number.isInteger(s.songType) || s.songType<0 || s.songType>999))) invalid();
        key=s.songId; break;
      case 'kg': case 'kugou':
        if(!/^[A-Fa-f0-9]{32}$/.test(s.id) || !text(s.title) ||
          [s.albumId,s.audioId].some(k=>k && k!=='0' && !safeId(k))) invalid();
        break;
      case 'mg': if(!numeric(s.contentId)) invalid(); key=s.contentId; break;
      case 'bili':
        if(!/^(?:BV[a-z0-9]{10}|(?:av|au)\d{1,18})$/i.test(s.id) ||
          (!s.id.startsWith('au') && !numeric(s.aid))) invalid();
        break;
      default: if(!numeric(s.id)) invalid();
    }
    if(ids.has(key)) invalid();
    ids.add(key);
  }
}
async function prepare(q,clients) {
  if(Object.keys(q).some(k=>!['op','input','format'].includes(k)) ||
    !['link','title','artist'].includes(q.format)) throw new Failure('invalid');
  if(q.format==='link') return {item:await parseLink(q.input,clients.resolveLink)};
  return parseText(q.input,q.format);
}
module.exports={prepare,match,checkWrite,parseLink,parseText,rate,numeric,safeId};
