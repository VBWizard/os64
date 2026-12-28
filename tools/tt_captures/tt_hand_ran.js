(function (where) {
    // Later, so that what the policy's answer raised is told before it.
    setTimeout(function () { top.TTS.log('the file ran in ' + where); }, 100);
})(document.where);
