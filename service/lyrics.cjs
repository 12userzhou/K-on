'use strict';

// Anonymous metadata only. No sessions, playback URLs or script requests.
const {randomBytes}=require('node:crypto');
const {Failure}=require('./catalog.cjs');
const {read}=require('./platforms.cjs');

const invalid=()=>new Failure('invalid');
const numeric=id=>/^[1-9]\d{0,19}$/.test(id);
const maxBytes=256*1024;

function normalize(raw) {
  if (raw==null || raw==='') return {lyrics:''};
  if (typeof raw!=='string' || Buffer.byteLength(raw)>maxBytes ||
      /[\0\uFFFD]/.test(raw) || /^\s*<(?:!doctype|html|body)\b/i.test(raw))
    throw new Failure('invalid-response');
  return {lyrics:raw.trim()};
}

async function lyrics(q,{request=read,bd,lyricsFile=require('./lx-https.cjs').http}={}) {
  const {provider,id,contentId}=q;
  if (Object.keys(q).some(k=>!['op','provider','id','contentId'].includes(k)) ||
      typeof id!=='string' || id.length>100) throw invalid();
  try {
    switch (provider) {
      case 'kg':
      case 'kugou': {
        if (!/^[a-f0-9]{32}$/i.test(id)) throw invalid();
        const origin='https://lyrics.kugou.com/';
        const {data}=await request(origin+'v1/search',{hash:id,ver:1,man:'no',client:'pc',lrctxt:1},origin);
        const row=data.candidates?.[0];
        if (!row) return normalize();
        if (!numeric(row.id) || typeof row.accesskey!=='string' || !row.accesskey || row.accesskey.length>256)
          throw new Failure('invalid-response');
        const reply=await request(origin+'download',
          {ver:1,client:'pc',id:row.id,accesskey:row.accesskey,fmt:'lrc',charset:'utf8'},origin);
        const content=reply.data.content;
        if (!content) return normalize();
        if (typeof content!=='string' || content.length>maxBytes*2) throw new Failure('invalid-response');
        return normalize(Buffer.from(content,'base64').toString('utf8'));
      }
      case 'bd': {
        if (!numeric(id)) throw invalid();
        const api=(bd ?? require('bodian-music-api').createBodianApi)({deviceId:randomBytes(16).toString('hex')});
        const result=await api.request('lyrics',{id});
        if (!result.ok) throw new Failure(result.error?.code || 'unavailable');
        return normalize(result.data?.mainText);
      }
      case 'wy': {
        if (!numeric(id)) throw invalid();
        const {data}=await request('https://music.163.com/api/song/lyric',
          {id,lv:-1,kv:-1,tv:-1},'https://music.163.com/');
        if (+data.code!==200) throw new Failure('unavailable');
        return normalize(data.nolyric || data.uncollected ? '' : data.lrc?.lyric);
      }
      case 'tx': {
        if (!/^[a-z0-9]{1,48}$/i.test(id)) throw invalid();
        const {data}=await request('https://c.y.qq.com/lyric/fcgi-bin/fcg_query_lyric_new.fcg',
          {songmid:id,format:'json',nobase64:1},'https://y.qq.com/');
        if (+data.code!==0) throw new Failure('unavailable');
        return normalize(data.lyric);
      }
      case 'kw': {
        if (!numeric(id)) throw invalid();
        const {data}=await request('https://m.kuwo.cn/newh5/singles/songinfoandlrc',
          {musicId:id},'https://m.kuwo.cn/');
        const list=data.data?.lrclist;
        if (!Array.isArray(list)) return normalize();
        if (list.length>4096) throw new Failure('invalid-response');
        return normalize(list.map(v=>{
          const t=Math.round(+v?.time*1000);
          if (!Number.isSafeInteger(t) || t<0 || typeof v.lineLyric!=='string') return '';
          const secs=String(Math.floor(t/1000)%60).padStart(2,'0');
          return '['+Math.floor(t/60000)+':'+secs+'.'+String(t%1000).padStart(3,'0')+']'+v.lineLyric;
        }).join('\n'));
      }
      case 'mg': {
        if (typeof contentId!=='string' || !numeric(contentId)) return normalize();
        const {data}=await request('https://app.u.nf.migu.cn/MIGUM2.0/v1.0/content/resourceinfo.do',
          {resourceId:contentId,resourceType:2},'https://music.migu.cn/');
        const url=data.resource?.[0]?.lrcUrl;
        if (!url) return normalize();
        const file=new URL(url);
        if (file.protocol!=='https:' || !file.hostname.endsWith('.migu.cn') ||
            file.port || file.username || file.password) throw new Failure('unavailable');
        const result=await lyricsFile({url:file.href,options:{json:false}});
        if (result.statusCode!==200) throw new Failure('unavailable');
        return normalize(result.body);
      }
      default: throw new Failure('unsupported');
    }
  } catch (err) {
    throw err instanceof Failure ? err : new Failure('network');
  }
}
module.exports={lyrics};
