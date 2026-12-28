#!/bin/bash
# tt_cap.sh <out file> <secure|plain> [mode...]: Chrome 159 headless captures
# of tt_page.html, one Chrome per mode (tt_serve.py's
# MODES; all of them when none is named), served by tt_serve.py on
# 127.0.0.1:8811. secure = http://127.0.0.1:8811/<mode>/ (a secure
# context); plain = http://a.test:8811/<mode>/ with a.test mapped to
# 127.0.0.1. Each load is held by /hold until the page has reported. A fresh
# profile each run, removed by name after; Chrome is stopped (by its own
# PID) two seconds after the mode's report came. Rows (mode|realm|section|name|
# key|value) go to <out> in report order, not sorted: a sink's rows read in
# the order the probe ran them. PAGE=<tt_* file> captures another page
# that reports the same way (the hand pages that post a DONE line).
OUT=$1; HOST=$2; shift 2
K=$(cd "$(dirname "$0")" && pwd)
S=${CAPDIR:?CAPDIR: a scratch folder of your own for the server, profile and dumps}
C=${CHROME:?CHROME: the Chrome 159 binary to run}
mkdir -p $S
if ss -ltn | grep -q ":8811 "; then echo "port 8811 is taken: no run"; exit 1; fi
MODES=("$@")
[ ${#MODES[@]} -eq 0 ] && MODES=(none req req_ro meta_req list list_req list_req_nodefault dup none_kw empty star two list_ro req_and_ro)
case "$HOST" in
secure) BASE=http://127.0.0.1:8811; MAP=() ;;
plain) BASE=http://a.test:8811; MAP=(--host-resolver-rules="MAP a.test 127.0.0.1") ;;
*) echo "host: secure or plain"; exit 2 ;;
esac
REP=$S/report.txt; : > $REP
timeout 1500 python3 -I $K/tt_serve.py $REP 8811 > $S/serve.out 2>&1 &
SP=$!
sleep 1
for M in "${MODES[@]}"; do
  PROF=$S/chrome-profile
  N=$(grep -c '^DONE$' $REP)
  timeout 120 taskset -c 4-23 nice -n 19 "$C" --headless=new \
    --disable-gpu --no-first-run --password-store=basic --use-mock-keychain --window-size=1000,700 \
    "${MAP[@]}" --user-data-dir=$PROF --dump-dom "$BASE/$M/${PAGE:-tt_page.html}" > $S/dom_$M.html 2>$S/chrome_$M.err &
  CP=$!
  # The report is what is wanted, not the dump: once this mode's DONE
  # line came, give Chrome two seconds to finish its load and stop it.
  for i in $(seq 1 100); do
    [ "$(grep -c '^DONE$' $REP)" -gt "$N" ] && break
    kill -0 $CP 2>/dev/null || break
    sleep 1
  done
  sleep 2
  kill $CP 2>/dev/null; wait $CP 2>/dev/null
  echo "$M reported=$(( $(grep -c '^DONE$' $REP) - N ))"
  rm -rf -- "$S/chrome-profile"
done
kill $SP 2>/dev/null; wait $SP 2>/dev/null
grep -v '^DONE$' $REP > "$OUT"
wc -l "$OUT"
