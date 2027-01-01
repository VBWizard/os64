#!/bin/bash
# The libjs runtime suite's console cases alone (CHROME_LIKE.md CL.37 to
# CL.40): the console's lines, its hooks counted against Chrome's, and the
# uncaught report, on the plain and the sanitized build. The whole suite,
# tools/test_js_runtime_host.sh, runs them too.
set -eu
cd "$(git rev-parse --show-toplevel)"
JS_RUNTIME_FOCUSED_SELECTOR=--console exec bash tools/test_js_runtime_host.sh
