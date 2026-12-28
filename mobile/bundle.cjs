'use strict';
// Build one trusted, offline resource. No script fetched at runtime is bundled
// into, or evaluated in, the provider runtime.
const fs=require('node:fs');
const {resolve,join}=require('node:path');
const esbuild=require('esbuild');
const output=resolve(process.argv[2]);
const here=__dirname;
const service=join(here,'../service');
const local=name=>join(here,name+'.cjs');
const sdk=join(service,'node_modules/kugoumusicapi');
const modules=['search','register_dev','captcha_sent','login_cellphone','login_token',
  'login_qr_key','login_qr_create','login_qr_check','login_qq_qr_create','login_qq_qr_check',
  'song_url','song_url_new','user_playlist','playlist_track_all','playlist_track_all_new',
  'playlist_add','playlist_tracks_add'];
const adapter={
  'node:module':'runtime','node:timers/promises':'runtime','node:https':'runtime','node:http':'runtime',
  'node:zlib':'runtime','node:crypto':'runtime',crypto:'runtime',url:'runtime',qrcode:'runtime',
  axios:'http','./kg-bindings.cjs':'kg','./lx-https.cjs':'lx-net','./lx.cjs':'lx-host'
};
const bindings={name:'embedded',setup(build) {
  build.onResolve({filter:/.*/},args=>{
    if(Object.hasOwn(adapter,args.path)) return {path:local(adapter[args.path])};
    if(args.path==='kg-modules') return {path:'kg-modules',namespace:'modules'};
    if(args.path==='lx-bootstrap') return {path:join(service,'lx-runtime.js'),namespace:'source'};
  });
  build.onLoad({filter:/.*/,namespace:'modules'},()=>({
    resolveDir:sdk,
    contents:'module.exports={'+modules.map(name=>name+':require("./module/'+name+'.js")').join(',')+'};'
  }));
  build.onLoad({filter:/.*/,namespace:'source'},args=>({contents:fs.readFileSync(args.path,'utf8'),loader:'text'}));
}};
(async()=>{
  const result=await esbuild.build({entryPoints:[local('main')],bundle:true,platform:'browser',format:'iife',
    target:'es2022',minify:true,legalComments:'eof',metafile:true,plugins:[bindings],
    nodePaths:[join(here,'node_modules'),join(service,'node_modules')],outfile:output,
    define:{'process.env.NODE_ENV':'"production"'}});
  const inputs=Object.keys(result.metafile.inputs);
  if(inputs.some(p=>p.includes('quickjs-emscripten') || p.includes('/kugoumusicapi/server'))) throw Error('unexpected module');
  fs.writeFileSync(output+'.inputs',inputs.join('\n'));
  fs.writeFileSync(output+'.ca',require('node:tls').rootCertificates.join('\n'));
})().catch(()=>{process.exitCode=1;});
