#!/bin/sh
# test_send.sh
#
# Checks the drawing page's "Send" logic without touching the real GitHub.
# It takes the GitHub code out of web/index.html and runs it against a small
# pretend GitHub that lives in memory (see the script below).
#
#     sh tools/test_send.sh

set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

JSC=/System/Library/Frameworks/JavaScriptCore.framework/Versions/Current/Helpers/jsc
if command -v node >/dev/null 2>&1; then
  JS=node
elif [ -x "$JSC" ]; then
  JS=$JSC
else
  echo "Need Node.js (or macOS's built-in jsc) to run the page's JavaScript." >&2
  exit 2
fi

sed -n '/=== GITHUB-BEGIN/,/=== GITHUB-END/p' "$ROOT/web/index.html" > "$WORK/send.js"
cat >> "$WORK/send.js" <<'EOF'
var out = (typeof print === 'function') ? print : console.log;
var failures = 0;
function check(name, pass) { if (!pass) failures++; out((pass ? '  ok   ' : '  FAIL ') + name); }

function base64ToBytes(text) {
  var A = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
  var bytes = [], buffer = 0, bitCount = 0;
  for (var i = 0; i < text.length && text[i] !== '='; i++) {
    buffer = (buffer << 6) | A.indexOf(text[i]);
    bitCount += 6;
    if (bitCount >= 8) { bitCount -= 8; bytes.push((buffer >> bitCount) & 0xFF); }
  }
  return bytes;
}
function same(a, b) {
  if (a.length !== b.length) return false;
  for (var i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
  return true;
}

// ---- A pretend GitHub --------------------------------------------------------
var repo, log, nextSha, behaviour;
function resetRepo() {
  repo = {};            // file name -> { sha, bytes }
  log = [];             // every request made, in order
  nextSha = 1;
  behaviour = { token: 'good-token', repoExists: true, offline: false, staleOnce: null };
}
function reply(status, body) {
  return Promise.resolve({ status: status, json: function () { return Promise.resolve(body); } });
}
function fetch(url, options) {
  var path = url.replace('https://api.github.com', '');
  log.push(options.method + ' ' + path);
  if (behaviour.offline) return Promise.reject(new TypeError('Failed to fetch'));
  if (options.cache !== 'no-store') return reply(500, { message: 'test: request could be served from cache' });
  if (options.headers['Authorization'] !== 'Bearer ' + behaviour.token) return reply(401, { message: 'Bad credentials' });
  if (!behaviour.repoExists) return reply(404, { message: 'Not Found' });

  if (options.method === 'GET' && path === '/repos/me/notes') return reply(200, { name: 'notes' });
  if (options.method === 'GET' && path === '/repos/me/notes/contents/display?ref=main') {
    var names = Object.keys(repo);
    if (!names.length) return reply(404, { message: 'Not Found' });
    return reply(200, names.map(function (n) { return { name: n, sha: repo[n].sha }; }));
  }
  var put = /^\/repos\/me\/notes\/contents\/display\/([\w.]+)$/.exec(path);
  if (options.method === 'PUT' && put) {
    var name = put[1], body = JSON.parse(options.body), existing = repo[name];
    if (body.branch !== 'main') return reply(404, { message: 'Branch not found' });
    if (behaviour.staleOnce === name) {
      // Someone else changed the file between the lookup and the save.
      behaviour.staleOnce = null;
      existing.sha = 'sha' + nextSha++;
    }
    if (existing && !body.sha) return reply(422, { message: '"sha" wasn\'t supplied.' });
    if (existing && body.sha !== existing.sha) return reply(409, { message: 'does not match' });
    if (!existing && body.sha) return reply(422, { message: 'sha given for a new file' });
    repo[name] = { sha: 'sha' + nextSha++, bytes: base64ToBytes(body.content), message: body.message };
    return reply(existing ? 200 : 201, {});
  }
  return reply(500, { message: 'test: unexpected request ' + options.method + ' ' + path });
}

var cfg = { owner: 'me', repo: 'notes', branch: 'main', token: 'good-token' };
var bin = new Uint8Array(48000); for (var i = 0; i < bin.length; i++) bin[i] = (i * 7 + 3) & 0xFF;
var png = new Uint8Array([137, 80, 78, 71, 13, 10, 26, 10, 0, 255]);
var meta = new Uint8Array([123, 125, 10]);
function files() {
  return [
    { name: 'message.bin', bytes: bin, message: 'm1' },
    { name: 'message.png', bytes: png, message: 'm2' },
    { name: 'meta.json', bytes: meta, message: 'm3' }
  ];
}
function puts() { return log.filter(function (l) { return l.indexOf('PUT') === 0; }).map(function (l) { return l.split('/').pop(); }); }
async function failure(run) { try { await run(); return null; } catch (e) { return e; } }

(async function () {
  out('Base64 (how file contents are sent):');
  var vectors = { '': '', 'f': 'Zg==', 'fo': 'Zm8=', 'foo': 'Zm9v', 'foob': 'Zm9vYg==', 'fooba': 'Zm9vYmE=', 'foobar': 'Zm9vYmFy' };
  Object.keys(vectors).forEach(function (text) {
    var bytes = text.split('').map(function (c) { return c.charCodeAt(0); });
    check('"' + text + '" -> ' + vectors[text], bytesToBase64(bytes) === vectors[text]);
  });
  check('all 256 byte values survive', same(base64ToBytes(bytesToBase64(bin.slice(0, 256))), bin.slice(0, 256)));

  out('First ever send (display/ folder does not exist yet):');
  resetRepo();
  var steps = [];
  await sendNote(cfg, files(), function (step, total, name) { steps.push(step + '/' + total + ' ' + name); });
  check('saves the three files, picture first and meta.json last',
    puts().join(',') === 'message.bin,message.png,meta.json');
  check('message.bin arrives byte-for-byte (48,000 bytes)', same(repo['message.bin'].bytes, bin));
  check('message.png and meta.json arrive intact', same(repo['message.png'].bytes, png) && same(repo['meta.json'].bytes, meta));
  check('reports progress 1/3, 2/3, 3/3', steps.join(';') === '1/3 message.bin;2/3 message.png;3/3 meta.json');

  out('Second send (files already exist, so each save must name the old version):');
  var before = repo['meta.json'].sha;
  log = [];
  await sendNote(cfg, files());
  check('all three are replaced', puts().length === 3 && repo['meta.json'].sha !== before);

  out('A file changed elsewhere just before saving:');
  log = []; behaviour.staleOnce = 'message.png';
  await sendNote(cfg, files());
  check('looks the version up again and retries once', puts().join(',') === 'message.bin,message.png,message.png,meta.json');

  out('Problems are explained in plain words:');
  resetRepo(); behaviour.token = 'something-else';
  var e = await failure(function () { return sendNote(cfg, files()); });
  check('wrong or expired token', e && e.status === 401 && /token/i.test(explainGhError(e)) && puts().length === 0);

  resetRepo(); behaviour.repoExists = false;
  e = await failure(function () { return sendNote(cfg, files()); });
  check('repo not found', e && e.status === 404 && /repo not found/i.test(explainGhError(e)) && puts().length === 0);

  resetRepo(); behaviour.offline = true;
  e = await failure(function () { return sendNote(cfg, files()); });
  check('no internet', e && e.status === 0 && /internet/i.test(explainGhError(e)));

  check('read-only token', /read and write/i.test(explainGhError(new GhError(403, 'Resource not accessible by personal access token'))));
  check('rate limit', /slow down/i.test(explainGhError(new GhError(403, 'API rate limit exceeded'))));

  out(failures ? 'RESULT: ' + failures + ' FAILED' : 'RESULT: ALL PASSED');
})().catch(function (err) { out('RESULT: CRASHED ' + err); });
EOF

"$JS" "$WORK/send.js" | tee "$WORK/out.txt"
grep -q '^RESULT: ALL PASSED' "$WORK/out.txt"
