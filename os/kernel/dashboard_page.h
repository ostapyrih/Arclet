#pragma once

namespace arclet::dashboard {
constexpr char kPage[] = R"html(<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Arclet · Emulated games</title>
<style>
body{font:16px system-ui;margin:0;background:#141922;color:#edf2ff}main{max-width:38rem;margin:auto;padding:1.25rem}
section{background:#232c3c;border-radius:.8rem;padding:1rem;margin:1rem 0}h1,h2,p{margin:.3rem 0 .8rem}
button,input,select{font:inherit;margin:.35rem 0;padding:.5rem;max-width:100%;box-sizing:border-box}
button{cursor:pointer;border:0;border-radius:.4rem}li{margin:.6rem 0}small,code{overflow-wrap:anywhere}
</style>
<main><h1>Arclet · Emulated games</h1><p id="space"></p>
<section><h2>Install</h2><form id="install">
<label>Emulator <select id="emulator"></select></label><br>
<label>Game file <input type="file" id="file" required></label><br>
<label id="screen-row" hidden>Virtual phone screen
<input id="screen" placeholder="Auto" list="screen-sizes" size="10" maxlength="9"
 pattern="[1-9][0-9]{0,3}[xX][1-9][0-9]{0,3}" title="Width x height, e.g. 128x128, or leave blank for Auto">
<datalist id="screen-sizes"><option value="128x128"><option value="176x208"><option value="240x320"></datalist>
<small>Optional. Used only when the JAR does not declare a screen size.</small><br></label>
<button>Install</button><progress id="progress" hidden></progress></form>
<p id="help"></p><small>For a JAR, your browser downloads the converter and prepares the game locally.
Offline, upload a <code>.j2p</code> prepared with <code>./arclet j2me game.jar --no-flash</code>.</small>
</section><section><h2>Installed</h2><div id="games"></div></section>
<p id="status" role="status">Connecting…</p></main>
<script>
const byId = id => document.getElementById(id);
const base = location.pathname.replace(/\/$/, '');
const status = byId('status');
const form = byId('install');
const select = byId('emulator');
const file = byId('file');
const progress = byId('progress');
let formats = [], busy = false;
const headers = {'Content-Type': 'application/octet-stream'};
function hint() {
  const format = formats.find(f => f.id === select.value);
  file.accept = format ? format.extension : '';
  const jar = format?.id === 'j2me' && file.files[0]?.name.toLowerCase().endsWith('.jar');
  byId('screen-row').hidden = !jar;
  byId('screen').disabled = !jar;
  if (!jar) byId('screen').value = '';
  byId('help').textContent = format ? 'Accepts ' + format.extension + ' files.' : 'No emulators available.';
}
async function refresh() {
  const response = await fetch(base + '/api');
  if (!response.ok) throw Error('Open the dashboard again from the console.');
  const data = await response.json();
  byId('space').textContent = Math.floor(data.free / 1024) + ' KiB free of ' + Math.floor(data.total / 1024) + ' KiB';
  const current = select.value;
  formats = data.formats;
  select.replaceChildren(...formats.map(f => new Option(f.name, f.id)));
  if (formats.some(f => f.id === current)) select.value = current;
  hint();
  const games = byId('games');
  games.replaceChildren();
  for (const format of formats) {
    const h = document.createElement('h3'), list = document.createElement('ul');
    h.textContent = format.name;
    games.append(h, list);
    for (const game of data.games.filter(g => g.emulator === format.id)) {
      const row = document.createElement('li'), remove = document.createElement('button');
      row.textContent = game.title + ' · ' + Math.ceil(game.size / 1024) + ' KiB ';
      remove.type = 'button';
      remove.textContent = 'Remove';
      remove.onclick = async () => {
        if (busy || !confirm('Remove ' + game.title + '? Its saves will be kept.')) return;
        busy = true;
        try {
          const r = await fetch(base + '/remove/' + encodeURIComponent(game.id), {method:'POST', headers});
          if (!r.ok) throw Error(await r.text());
          await refresh();
          status.textContent = 'Removed.';
        } catch (e) { status.textContent = e.message; }
        finally { busy = false; }
      };
      row.append(remove);
      list.append(row);
    }
    if (!list.children.length) list.textContent = 'No games installed.';
  }
}
async function prepareJar(file, screen) {
  const [width, height] = screen ? screen.toLowerCase().split('x').map(Number) : [0, 0];
  if (screen && ![width, height].every(n => Number.isInteger(n) && n >= 1 && n <= 1024))
    throw Error('Use a screen size from 1x1 to 1024x1024.');
  const root = 'https://cdn.jsdelivr.net/gh/ostapyrih/Arclet@v0.1.8/apps/j2me/web/';
  status.textContent = 'Loading the Java ME converter…';
  const [module, archive] = await Promise.all([import(base + '/j2me.js'), fetch(root + 'j2me-classes.zip')]);
  if (!archive.ok) throw Error('Could not load the Java ME class library.');
  const vm = await module.default({locateFile: name => base + '/' + name});
  const library = new Uint8Array(await archive.arrayBuffer()), jar = new Uint8Array(await file.arrayBuffer());
  const libPtr = vm._malloc(library.length), jarPtr = vm._malloc(jar.length);
  let prepared;
  try {
    if (!libPtr || !jarPtr) throw Error('Not enough browser memory to prepare this game.');
    vm.HEAPU8.set(library, libPtr);
    vm.HEAPU8.set(jar, jarPtr);
    status.textContent = 'Preparing ' + file.name + '…';
    const size = vm._convert_web(libPtr, library.length, jarPtr, jar.length, width, height);
    if (!size) throw Error(vm.UTF8ToString(vm._conversion_error()) || 'Could not convert this JAR.');
    const start = vm._converted_web();
    prepared = vm.HEAPU8.slice(start, start + size);
  } finally {
    vm._free(jarPtr);
    vm._free(libPtr);
  }
  const cacheSize = 112, blockSize = 8192;
  const header = new Uint8Array(16 + cacheSize), fields = new DataView(header.buffer);
  header.set([74, 50, 80, 75]); // J2PK
  fields.setUint32(4, 1, true);
  fields.setUint32(12, new DataView(prepared.buffer).getUint32(cacheSize + 4, true), true);
  header.set(prepared.subarray(0, cacheSize), 16);
  const parts = [header];
  let length = header.length;
  for (let pos = cacheSize; pos < prepared.length; pos += blockSize) {
    let block = prepared.subarray(pos, pos + blockSize);
    if (typeof CompressionStream !== 'undefined') {
      const stream = new Blob([block]).stream().pipeThrough(new CompressionStream('deflate'));
      const zlib = new Uint8Array(await new Response(stream).arrayBuffer());
      const compressed = zlib.subarray(2, -4); // strip the zlib wrapper around DEFLATE
      if (compressed.length < block.length) block = compressed;
    }
    const prefix = new DataView(new ArrayBuffer(4));
    prefix.setUint32(0, block.length, true);
    parts.push(prefix, block);
    length += 4 + block.length;
  }
  fields.setUint32(8, length, true);
  return new Blob(parts);
}
select.onchange = hint;
file.onchange = () => { byId('screen').value = ''; hint(); };
form.onsubmit = async event => {
  event.preventDefault();
  if (busy || !file.files.length) return;
  const format = formats.find(f => f.id === select.value);
  let payload = file.files[0];
  const filename = payload.name.toLowerCase();
  if (!format || !format.extension.split(',').some(ext => filename.endsWith(ext))) {
    status.textContent = 'Choose a ' + (format ? format.extension : 'supported') + ' file.';
    return;
  }
  busy = true;
  if (format.id === 'j2me' && filename.endsWith('.jar')) {
    try { payload = await prepareJar(payload, byId('screen').value); }
    catch (e) { status.textContent = 'JAR preparation failed: ' + e.message; busy = false; return; }
  }
  progress.hidden = false;
  progress.value = 0;
  status.textContent = 'Uploading…';
  const request = new XMLHttpRequest();
  request.open('POST', base + '/install/' + format.id);
  request.setRequestHeader('Content-Type', headers['Content-Type']);
  request.timeout = 90000;
  request.upload.onprogress = e => { if (e.lengthComputable) progress.value = e.loaded / e.total; };
  request.upload.onload = () => { status.textContent = 'Verifying and installing…'; };
  request.onloadend = async () => {
    busy = false;
    progress.hidden = true;
    try {
      if (request.status !== 200) throw Error(request.responseText || 'Transfer interrupted. Try again.');
      file.value = '';
      await refresh();
      status.textContent = 'Installed. Close this screen on the console to play.';
    } catch (e) { status.textContent = e.message; }
  };
  request.send(payload);
};
refresh().then(() => { status.textContent = 'Ready.'; }).catch(e => { status.textContent = e.message; });
</script></html>)html";
}  // namespace arclet::dashboard
