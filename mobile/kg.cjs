'use strict';
function bindings() {
  const util=require('kugoumusicapi/util/index.js');
  const modules=require('kg-modules');
  const sdk={createRequest:util.createRequest};
  for(const [name,fn] of Object.entries(modules))
    sdk[name]=params=>fn(params,util.createRequest);
  const fromSdk=key=>({'./util':util,'./module/captcha_sent':modules.captcha_sent,axios:require('axios')})[key];
  return {sdk,fromSdk};
}
module.exports={bindings};
