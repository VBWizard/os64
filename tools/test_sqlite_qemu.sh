#!/bin/bash
# Exercise the deployed client and shared library with Husk, then read the
# exported image using an independent SQLite on the host. Run make first.
set -euo pipefail
cd "$(dirname "$0")/.."
port=${1:-$((20000 + RANDOM))}
[[ "$port" =~ ^[1-9][0-9]{3,4}$ && "$port" -le 65535 ]] || exit 2
if [[ -e /tmp/os64-vm-$port ]] || pgrep -f "127.0.0.1:$port,server" >/dev/null; then
    echo "Choose an unused VM port and scratch directory" >&2
    exit 2
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
(cd userland/libsqlite3/upstream && sha256sum -c SHA256SUMS)
mkdir "$tmp/disk"
ln -s "$PWD/tools" "$tmp/tools"
ln -s "$PWD/os64_kernel.iso" "$tmp/os64_kernel.iso"
ln -s "$PWD/disk/os64.img" "$tmp/disk/os64.img"
cp --sparse=always disk/os64_data.img "$tmp/disk/os64_data.img"
sqlite3 "$tmp/host.db" "CREATE TABLE host(x); INSERT INTO host VALUES('from host');"
# Avoid names already present in a developer's data image, even in the copy.
dir=sqltest$port
data="$tmp/disk/os64_data.img?offset=1048576"
# Clear the inherited log in the disposable image so an earlier boot
# cannot satisfy the wait for this boot's test results.
debugfs -w -R "rm /os64.log" "$data" 2>/dev/null
debugfs -w -R "mkdir /$dir" "$data"
printf 'cd /home/%s\n' "$dir" > "$tmp/run"
cat >>"$tmp/run" <<'HUSK'
sqlite3 -header :memory: "select sqlite_version() as version, 6*7 as answer" > result
echo "select 15+2;" | sqlite3 > piped
sqlite3 < script.sql > script.out
sqlite3 -readonly host.db "select * from host" > imported
sqlite3 -readonly guest.db "select * from t order by k" > reopened
sqlite3 -csv -header :memory: "select 'red,blue' as colour, char(34) as q" > csv
sqlite3 :memory: "select nosuchcolumn"
echo $? > bad
sqlite3 :memory: "attach 'no.db' as other"
echo $? > attach
sqlite3 -readonly host.db "delete from host"
echo $? > readonly
sqlite3 :memory: "create table bad(x)" ".save guest.db"
echo $? > overwrite
sqlite3 :memory: "begin" ".save open.db"
echo $? > tx
sqlite3 :memory: "select datetime('now') is not null, length(randomblob(8)), json_array(1,2)" > features
sqlite3 :memory: "select 1; select 2" "select 3" > sequential
sqlite3 -readonly script.sql "select 1"
echo $? > malformed
sqlite3 :memory: "pragma foreign_keys" > constraints
echo done > finished
sync
HUSK
cat >"$tmp/script.sql" <<'SQL'
CREATE TABLE t(k INTEGER PRIMARY KEY, v TEXT) STRICT;
CREATE TRIGGER after_insert AFTER INSERT ON t
BEGIN
  UPDATE t SET v = upper(new.v) WHERE k = new.k;
END;
INSERT INTO t VALUES (1,'one;two'), (2,'three');
BEGIN;
DELETE FROM t;
ROLLBACK;
SELECT count(*), sum(k) FROM t;
.save guest.db
SQL
for file in host.db run script.sql; do
    debugfs -w -R "write $tmp/$file /$dir/$file" "$data"
    debugfs -R "dump /$dir/$file $tmp/verify-$file" "$data"
    cmp "$tmp/$file" "$tmp/verify-$file"
done
"$tmp/tools/vmboot" "$port"
if [[ ${KEEP_VM:-0} != 1 ]]; then
    trap 'tools/vmstop "$port"; rm -rf "$tmp"' EXIT
fi
# The shell comes up before the kernel finishes measuring task teardown.
# Read the log from outside the guest so the check creates no guest tasks.
# Report the kernel result independently of the client assertions.
for i in {1..120}; do
    if tools/vmget /home/os64.log "$tmp/log" "$port" >/dev/null 2>&1 &&
       sed -n '/Running late tests:/,$p' "$tmp/log" | grep 'BUILT-IN TESTS: .* failed'; then break; fi
    sleep 1
done
tools/vmtype "$port" "husk /home/$dir/run"
for i in {1..40}; do
    if tools/vmget "/home/$dir/finished" "$tmp/done" "$port" >/dev/null 2>&1 && grep -qx done "$tmp/done"; then break; fi
    sleep 1
done
grep -qx done "$tmp/done"
check() {
    tools/vmget "/home/$dir/$1" "$tmp/out" "$port"
    printf '%s\n' "$2" | diff -u - "$tmp/out"
}
check result $'version|answer\n3.55.0|42'
check piped 17
check script.out '2|3'
check imported 'from host'
check reopened $'1|ONE;TWO\n2|THREE'
check csv $'colour,q\r\n"red,blue",""""\r'
check features '1|8|[1,2]'
check sequential $'1\n2\n3'
check constraints 1
for file in bad attach readonly overwrite tx malformed; do check "$file" 1; done
tools/vmget "/home/$dir/guest.db" "$tmp/guest.db" "$port"
sqlite3 -readonly "$tmp/guest.db" 'pragma integrity_check; select * from t order by k;' |
    diff -u <(printf 'ok\n1|ONE;TWO\n2|THREE\n') -
echo 'SQLite QEMU tests passed'
