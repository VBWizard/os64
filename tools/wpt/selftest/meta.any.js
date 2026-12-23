// META: title=The runner's own: a script test
// META: script=support/helper.js
'use strict';
test(function() {
  assert_equals(GLOBAL.isWindow(), typeof document !== "undefined");
  assert_equals(GLOBAL.isWorker(), typeof document === "undefined");
  assert_array_equals(loaded, ["helper"]);
}, "a .any.js runs in each page WPT makes for it, its META scripts first");
