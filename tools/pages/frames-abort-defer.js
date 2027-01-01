// frames-abort.html's defer script: ready early, but the parse it runs
// after never ends, so it never runs.
ran.defer = true;
