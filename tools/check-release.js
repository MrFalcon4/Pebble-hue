// Fails if the built pbw's PKJS mentions the sample fixture, or doesn't pin
// the real Hue plugin. Run after a plain `pebble build`.
'use strict';
var fs = require('fs');
var path = require('path');
var js = fs.readFileSync(path.join(__dirname, '..', 'build', 'pebble-js-app.js'), 'utf8');
var problems = [];
if (js.indexOf('6f9c1a44-3d1e-4b8a-9c2f-0d5e7a1b3c40') === -1) problems.push('Hue plugin uuid missing');
if (js.indexOf('290994a5-b06a-417e-b75f-a80ed573a96b') !== -1) problems.push('sample fixture uuid present');
if (/\(sample\)|SAMPLE fixture|EMULATOR BUILD/.test(js)) problems.push('sample text present');
if (problems.length) {
  console.error('release check FAILED: ' + problems.join('; '));
  process.exit(1);
}
console.log('release check OK: pins Hue ' + '6f9c1a44-…3c40' + ', no sample fixture references');
