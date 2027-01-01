importScripts("/resources/testharness.js");
test(function() {
  assert_equals(typeof document, "undefined");
  assert_equals(typeof GLOBAL, "undefined");
}, "a .worker.js runs in WPT's worker page as it is written, which sets no GLOBAL");
done();
