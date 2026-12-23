// workers.html's network worker: each of its requests answered to the
// page as [line, passed, what it saw].
const say = (line, ok, said) => postMessage([line, ok, String(said)]);
const own = text => text.startsWith("// workers.html's echo worker");

fetch('workers-echo.js').then(r => r.text().then(t => say('fetch', r.ok && own(t), r.status + ' ' + t.length + ' bytes')),
                              e => say('fetch', false, e));

fetch('workers-echo.js').then(async r => {
  const reader = r.body.getReader(), parts = [];
  for (let got = await reader.read(); !got.done; got = await reader.read()) parts.push(got.value);
  const text = new TextDecoder().decode(new Uint8Array(parts.flatMap(p => [...p])));
  say('stream', own(text), parts.length + ' pieces, ' + text.length + ' bytes');
}).catch(e => say('stream', false, e));

{
  const x = new XMLHttpRequest();
  x.open('GET', 'workers-echo.js');
  x.onload = () => say('xhr', x.status === 200 && own(x.responseText), x.status);
  x.onerror = () => say('xhr', false, 'error');
  x.send();
}

try {
  const x = new XMLHttpRequest();
  x.open('GET', 'workers-echo.js', false);
  x.send();
  say('sync', x.status === 200 && own(x.responseText), x.status);
} catch (e) {
  say('sync', false, e);
}

try {
  importScripts('workers-lib.js');
  say('import', self.libSays === 'from the library', self.libSays);
} catch (e) {
  say('import', false, e);
}

try {
  importScripts('workers-not-there.js');
  say('missing', false, 'no exception');
} catch (e) {
  say('missing', e.name === 'NetworkError', e.name);
}
