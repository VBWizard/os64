// META: global=dedicatedworker
test(function() {
  assert_true(GLOBAL.isWorker());
}, "a .any.js whose globals name only a dedicated worker runs there alone");
