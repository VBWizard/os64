#!/bin/bash
# The libjs runtime suite's join cases alone (CHROME_LIKE.md CL.41): the
# cycle check's rows beside Chrome's, and a join ended by what no script
# can catch, on the plain and the sanitized build. The whole suite,
# tools/test_js_runtime_host.sh, runs them too.
set -eu
cd "$(git rev-parse --show-toplevel)"
JS_RUNTIME_FOCUSED_SELECTOR=--join exec bash tools/test_js_runtime_host.sh
