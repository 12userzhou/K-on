'use strict';
const {Failure,text}=require('./catalog.cjs');
const sources=['tx','kg','wy','kw','mg'];
const qualities=['128k','320k','flac','flac24bit'];
const qualityNames=['standard','high','lossless','lossless'];

function metadata(script) {
  const header=script.match(/^\s*\/\*\*([\s\S]{0,5000}?)\*\//)?.[1] || '';
  const info={};
  for (const [,key,value] of header.matchAll(/@(name|description|author|version|homepage)[ \t]+([^\r\n]*)/g))
    info[key]=text(value).slice(0,128);
  if (!info.name) info.name='LX Music 音源';
  return info;
}
function supported(data) {
  const result={};
  if (!data || data.status===false) return result;
  for (const id of sources) {
    const s=data.sources?.[id];
    if (!Array.isArray(s?.actions) || !s.actions.includes('musicUrl') || !Array.isArray(s.qualitys)) continue;
    const list=qualities.filter(q=>s.qualitys.includes(q));
    if (list.length) result[id]=list;
  }
  return result;
}

function offlineAction(q,data,source) {
  const entry=data.sources[source];
  const caching=q.op==='lx-cache';
  if(caching && entry.cache!==false) {
    if(entry.actions.includes('cacheUrl')) return 'cacheUrl';
    if(entry.cache===true && !entry.actions.includes('downloadUrl')) return 'musicUrl';
  }
  if((!caching || entry.cache!==false) && entry.download!==false) {
    if(entry.actions.includes('downloadUrl')) return 'downloadUrl';
    if(entry.download===true) return 'musicUrl';
  }
  if(caching && entry.cache===true) return 'musicUrl';
  return null;
}

function offlineInfo(data,abilities) {
  const result={};
  for(const [op,key] of [['lx-download','downloads'],['lx-cache','caches']]) {
    const ids=Object.keys(abilities).filter(id=>offlineAction({op},data,id));
    if(ids.length || (key==='caches' && result.downloads)) result[key]=ids;
  }
  return result;
}

// Only catalog fields cross this boundary. Never pass a provider request, account or device id.
function parameters(q,abilities) {
  const source=q.provider==='kugou'?'kg':q.provider;
  const available=abilities[source] || [];
  const rank={standard:0,high:1,lossless:3}[q.quality];
  const type=qualities.slice(0,rank+1).reverse().find(t=>available.includes(t));
  if (!type) throw new Failure('lx-unsupported');
  const s=q.item;
  const songmid=source==='kg'?(s.audioId || s.id):s.id;
  const types=available.map(type=>({type}));
  const info={
    source,name:text(s.title),singer:text(s.artist),albumName:text(s.album),
    albumId:text(s.albumId),songmid,interval:[Math.floor((s.seconds||0)/60),String((s.seconds||0)%60).padStart(2,'0')].join(':'),
    types,_types:Object.fromEntries(types.map(t=>[t.type,t]))
  };
  if (source==='kg') Object.assign(info,{hash:s.id,album_audio_id:s.audioId,album_id:s.albumId});
  if (source==='tx') Object.assign(info,{songId:s.songId,strMediaMid:s.mediaId,mid:s.id});
  if (source==='mg') Object.assign(info,{copyrightId:s.id,contentId:s.contentId,songId:s.songId});
  return {source,action:q.op==='lx-download'?'downloadUrl':'musicUrl',info:{type,musicInfo:info}};
}

module.exports={metadata,supported,offlineAction,offlineInfo,parameters,qualityNames,qualities};
