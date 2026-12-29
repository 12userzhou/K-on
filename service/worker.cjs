'use strict';
// A single private stdin request. Never log API data, account state or playback URLs.
const write=process.stdout.write.bind(process.stdout);
for (const k of ['log','debug','info','error','warn']) console[k]=()=>{};
function send(data) { write(JSON.stringify(data)+'\n'); }
// Some SDKs leave a QR polling socket open. The final line ends the worker even then.
function finish(data) { write(JSON.stringify(data)+'\n',()=>process.exit(0)); }
async function main() {
  try {
    let raw='';
    process.stdin.setEncoding('utf8');
    for await (const part of process.stdin) {
      raw+=part;
      if (raw.length>2*1024*1024) throw {code:'invalid'};
    }
    let request;
    try { request=JSON.parse(raw); } catch { throw {code:'invalid'}; }
    const data=['spotify-login','spotify-refresh'].includes(request?.op)
      ? await require('./spotify.cjs').signIn(request,send)
      : await require('./providers.cjs').run(request,send);
    finish({ok:true,...data});
  } catch(e) {
    const code=['network','invalid','expired','auth-required','not-playable','region-restricted','unsupported',
      'lx-invalid','lx-unsupported','lx-failed','lx-network',
      'spotify-denied','spotify-grant','spotify-bind','spotify-expired','spotify-forbidden',
      'edition-mismatch','phone-invalid','sms-invalid','rate-limited','multi-account','sms-failed','sms-limit','login-declined',
      'playlist-input','unavailable','preview','refused','verify','invalid-response'].includes(e?.code) ? e.code : 'internal';
    const result={ok:false,code,number:code==='refused' && /^\d{1,10}$/.test(e.message) ? e.message : ''};
    if(code==='multi-account' && Array.isArray(e.choices)) result.choices=e.choices;
    finish(result);
  }
}
main();
