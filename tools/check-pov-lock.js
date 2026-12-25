// WindowFromPoint can deliver WM_NCHITTEST to MpUiHandleMessage synchronously.
// Check the actual call site, including the offline call that resets the last POV.
// Run with node tools/check-pov-lock.js.
'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const source = fs.readFileSync(path.resolve(__dirname, '../src/ui/mpui_tick.cpp'), 'utf8');
const tick = source.replace(/\/\/[^\n]*|\/\*[\s\S]*?\*\/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'/g, ' ')
  .split(/\bvoid\s+MpUiGameThreadTick\s*\(\s*\)/)[1];
assert.ok(tick, 'Missing MpUiGameThreadTick');

const scopes = [];
let snapshot = '';
let published = 0;
const tokens = /[{}]|\b(?:lock_guard|unique_lock|scoped_lock)(?:<[^>]+>)?\s+\w+\s*\(\s*g_lock\s*\)|\b(\w+)\s*=\s*g_s\.inOnlineGame\b|\bPublishPlayerPov\s*\(([^;]*)\)\s*;/g;
for (const [token, variable, argument] of tick.matchAll(tokens)) {
  if (token === '{') scopes.push(false);
  else if (token === '}') {
    scopes.pop();
    if (!scopes.length) break;
  } else if (variable) {
    assert.ok(scopes.includes(true), 'Read the online state while holding g_lock');
    snapshot = variable;
  } else if (argument !== undefined) {
    assert.ok(!scopes.includes(true), 'POV capture can reenter the menu while g_lock is held');
    assert.ok(snapshot && argument.trim() === snapshot, 'Pass the protected online state to PublishPlayerPov');
    published++;
  } else scopes[scopes.length - 1] = true;
}
assert.equal(published, 1, 'Expected one POV publication site in MpUiGameThreadTick');
console.log('POV capture runs outside the multiplayer menu lock');
