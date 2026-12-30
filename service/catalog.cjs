'use strict';

// Only the fields needed by the list and the next playback request survive here.
const present = (...values) => values.find(v => v != null && v !== '');
const text = v => String(v ?? '').replace(/<\/?(?:em|em\s+[^>]*)>/gi,'')
  .replace(/&amp;/g, '&').replace(/&lt;/g, '<').replace(/&gt;/g, '>')
  .replace(/[\u0000-\u001f]/g, ' ').trim().slice(0, 512);
const list = v => Array.isArray(v) ? v : [];
const names = arr => list(arr).map(v => text(v?.name ?? v?.author_name ?? v)).filter(Boolean).join(' / ');
const seconds = n => Math.max(0, Math.round(Number(n) || 0));
const limit = 50;
const quality = ['standard', 'high', 'lossless'];
class Failure extends Error {
  constructor(code, message = '') { super(message); this.code = code; }
}

function kgList(data) {
  if (Array.isArray(data)) return data;
  for (const key of ['lists','list','info','songs','file','files','songlist','song_list','items','records','data']) {
    const v = data?.[key];
    if (Array.isArray(v)) return v;
    if (v && typeof v === 'object') {
      const nested = kgList(v);
      if (nested.length) return nested;
    }
  }
  return [];
}

// Keep only public static image paths. The UI also enforces a provider-specific host list.
function artwork(value) {
  if(typeof value!=='string' || value.length>512) return {};
  const cover=value.replace(/^(?:http:)?\/\//,'https://').replace('{size}','400').split(/[?#]/)[0];
  return /^https:\/\/[a-z0-9.-]+\/[a-z0-9_.~=/-]+\.(?:jpg|jpeg|png|webp)$/i.test(cover) && !cover.includes('..')
    ? {cover} : {};
}
function kgSong(s) {
  if (!s || typeof s !== 'object') return;
  const a = s.audio_info ?? {}, b = s.base ?? {};
  const id = text(present(s.FileHash,s.hash,s.Hash,s.fileHash,s.audio_hash,a.hash,a.hash_128,b.hash)).toUpperCase();
  if (!/^[A-F0-9]{32}$/.test(id)) return;
  const file = text(present(s.FileName,s.filename,s.fileName,s.name,s.audio_name,b.audio_name));
  const split = file.indexOf(' - ');
  const artist = text(present(s.SingerName,s.singername,s.singerName,s.singer,s.author_name,
    names(s.Singers), names(s.authors), names(s.author), names(s.author_info), b.singername,
    split > -1 ? file.slice(0,split) : ''));
  const title = text(present(s.SongName,s.songname,s.songName,s.ori_audio_name,a.ori_audio_name,
    b.songname,a.audio_name,split > -1 ? file.slice(split+3) : file));
  if (!title) return;
  const d = seconds(present(s.Duration,s.duration,s.timelen,a.duration,b.duration));
  return { provider:'kg', id, title, artist,
    ...artwork(present(s.AlbumImage,s.Image,s.trans_param?.union_cover,s.album_info?.cover,s.album_img,s.img)), album:text(present(s.AlbumName,s.album_name,s.albumname,s.album_info?.album_name)),
    seconds:d>=10000 ? Math.round(d/1000) : d,
    albumId:text(present(s.AlbumID,s.album_id,s.albumId,s.album_info?.album_id,b.album_id)),
    audioId:text(present(s.AlbumAudioID,s.album_audio_id,s.MixSongID,s.mixsongid,s.mixSongId,b.mixsongid)) };
}
function kgPlaylist(v) {
  if (!v) return;
  const gid = text(v.global_collection_id ?? v.globalCollectionId ?? v.gid);
  const lid = text(v.listid ?? v.list_id);
  const title = text(present(v.name,v.listname,v.specialname));
  if ((!gid && !lid) || !title || Number(v.list_create_userid) < 0) return;
  return {provider:'kg', kind:'playlist', id:gid || lid, gid, lid, title, ...artwork(present(v.pic,v.img,v.imgurl,v.cover,v.flexible_cover)),
    count:seconds(present(v.song_count,v.count,v.m_count,v.total,v.music_num))};
}
function bdSong(s) {
  if (!s || !s.id || !(s.songName || s.name)) return;
  return {provider:'bd', ...artwork(s.albumPic || s.albumPic120), id:text(s.id), title:text(s.songName || s.name),
    artist:text(names(s.artists) || s.artist), album:text(s.album), seconds:seconds(s.duration),
    freeSign:String(s.freeSign || s.fsig || '').slice(0,4096)};
}
function bdPlaylists(data, first) {
  const result = [];
  const add = (item, source, isLiked = false) => {
    if (!item?.id || result.some(row=>row.id===String(item.id))) return;
    result.push({provider:'bd', kind:'playlist', id:String(item.id), ...artwork(item.pic || item.cover || item.img),
      title:text(isLiked ? '我喜欢' : item.name) || '未命名歌单',
      count:seconds(item.musicCount ?? item.musicCnt), source:Number(item.sourceType) || source,
      owned:source===5});
  };
  if (first) {
    add(data.liked,5,true);
    list(data.owned?.playLists ?? data.owned).forEach(v=>add(v,5));
  }
  list(data.collected?.playLists).forEach(v=>add(v,4));
  return result;
}

function page(rows, offset, total, rawCount, cursor) {
  const next = cursor ? Number(cursor.nextOffset) : offset+limit;
  const more = cursor ? cursor.hasMore : rawCount >= limit && (!Number(total) || next < Number(total));
  const result={items:rows.filter(Boolean), next:more && next>offset ? next : -1};
  if(total!=null && Number.isSafeInteger(+total) && +total>=0) result.total=+total;
  return result;
}

function mediaUrl(s) {
  if (typeof s !== 'string' || s.length > 16384) return;
  try {
    const u = new URL(s);
    if (!['https:','http:'].includes(u.protocol) || u.username || u.password) return;
    if (/\.(?:kgma?|mflac|mgg|vpr|m3u8?|pls|xspf|mpd)$/i.test(u.pathname)) return;
    if (u.port || !/\.[a-z]{2,}$/i.test(u.hostname) || /\.(?:localhost|local|internal)$/i.test(u.hostname)) return;
    return u.href;
  } catch { return; }
}
function kgAudio(result, desired, vip) {
  const d = Array.isArray(result) ? result[0] : result;
  if (!d || (vip && !(Number(d.priv_status)>0)) || Number(d.priv_status) < 0) return;
  const failed = Array.isArray(d.fail_process) ? d.fail_process.length : d.fail_process && d.fail_process !== '0';
  const size = Number(d.fileSize || d.filesize || d.file_size);
  if (failed || d.preview || d.is_trial || (size>0 && size<204800)) return;
  const urls = d.url ?? d.play_url;
  const many = Array.isArray(urls) ? urls : [urls];
  const indexed = vip && many.length>1;
  if (!indexed && /^(kgma?|mflac|mgg|vpr)$/i.test(d.extName ?? d.extname)) return;
  const max = indexed ? Math.min(quality.indexOf(desired), many.length-1) : many.length-1;
  for (let n=0;n<=max;n++) {
    const i = indexed ? max-n : n;
    const url = mediaUrl(many[i]);
    if (url) {
      const reported = ({128:'standard',320:'high',flac:'lossless'})[d.quality];
      return {url, quality:indexed ? quality[i] : reported || desired};
    }
  }
}
module.exports = {artwork,Failure,limit,quality,text,kgSong,kgPlaylist,kgList,kgAudio,bdSong,bdPlaylists,page,mediaUrl};
