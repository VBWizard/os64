#!/bin/bash
# The libjs runtime suite's stack overflow cases alone (libjs patches 0075 and
# 0076): where a stack runs out and how many arguments a call takes, in both
# error dialects, on the plain and the sanitized build. The whole suite, tools/test_js_runtime_host.sh, runs them
# too.
set -eu
cd "$(git rev-parse --show-toplevel)"
JS_RUNTIME_FOCUSED_SELECTOR=--overflow exec bash tools/test_js_runtime_host.sh
