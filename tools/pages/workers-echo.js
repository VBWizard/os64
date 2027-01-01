// workers.html's echo worker: each message back with its name.
onmessage = e => postMessage('echo:' + e.data + ':' + self.name);
