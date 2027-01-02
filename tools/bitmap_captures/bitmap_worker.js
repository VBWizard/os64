// bitmap_worker.js: the worker of bitmap_clones.html. Asked, it answers the
// questions of both scripts; handed a bitmap, it hands it back.
importScripts('bitmap_worker_answers.js', 'bitmap_clones.js');
onmessage = function (e) {
    if (e.data === 'ask') {
        bitmap_worker_answers('worker', function (first) { bitmap_clones('worker', function (rows) { postMessage(first.concat(rows)); }); });
        return;
    }
    var b = e.data.echo;
    postMessage({back: b, was: b.width + 'x' + b.height}, e.data.back ? [b] : []);
};
