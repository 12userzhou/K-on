'use strict';
const {createRequire}=require('node:module');
function bindings() {
  const fromSdk=createRequire(require.resolve('kugoumusicapi'));
  return {fromSdk,sdk:Object.create(require('kugoumusicapi'))};
}
module.exports={bindings};
