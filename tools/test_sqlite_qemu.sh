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
sqlite3 -snapshot host.db "select * from host" > snapshot
sqlite3 live.db "create table fruit(x); insert into fruit values('Apple'),('Pear')"
echo $? > created
sqlite3 live.db "begin; delete from fruit; rollback; insert into fruit values('Plum')"
echo $? > edited
sqlite3 live.db "create table large(x); insert into large values(zeroblob(400000)); drop table large; vacuum"
echo $? > shrunk
sqlite3 -readonly live.db "pragma integrity_check; select * from fruit order by x" > live
sqlite3 live.db "pragma journal_mode=off"
echo $? > unsafe
sqlite3 /dev/null "select 1"
echo $? > device
/tests/sqlitetest > killed
echo $? > fixture
sqlite3 -readonly scratch/crash.db "select * from t" > dirty
echo $? > hot
sqlite3 scratch/crash.db "pragma integrity_check; select * from t" > recovered
echo $? > replay
sqlite3 -readonly scratch/crash.db "select * from t" > clean
echo $? > cleanexit
sqlite3 invalid.db "create table guarded(x)"
echo $? > collision
sqlite3 -readonly scratch/first.db "select count(*) from sqlite_schema" > firstdirty
echo $? > firsthot
sqlite3 scratch/first.db "pragma integrity_check; select count(*) from sqlite_schema; pragma page_count" > firstclean
echo $? > firstreplay
sqlite3 reuse.db "create table t(x); insert into t values(1)"
echo $? > initial
rm reuse.db
echo $? > removed
sqlite3 reuse.db "create table t(x); insert into t values(2); select * from t; pragma integrity_check" > reuse
sqlite3 wal.db "select 1"
echo $? > wal
sqlite3 orphan.db "create table t(x)"
echo $? > orphan
/tests/sqlitetest --timing > timed
echo $? > timedexit
sqlite3 -readonly timing/run.db "pragma integrity_check; select count(*) from t; pragma page_count" > timedcheck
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
cp "$tmp/host.db" "$tmp/invalid.db"
# A zero prefix alone cannot identify a cold journal.
truncate -s 4096 "$tmp/invalid.db-journal"
printf 'not a journal' >> "$tmp/invalid.db-journal"
cp "$tmp/host.db" "$tmp/wal.db"
printf '\002\002' | dd of="$tmp/wal.db" bs=1 seek=18 conv=notrunc status=none
cp "$tmp/host.db" "$tmp/orphan.db-journal"
# A published zero-page rollback header must not excuse a WAL main header.
# Magic, zero records, checksum seed, zero original pages, 4 KiB sector/page.
printf '\331\325\005\371\040\241\143\327' > "$tmp/wal.db-journal"
truncate -s 20 "$tmp/wal.db-journal"
printf '\000\000\020\000\000\000\020\000' >> "$tmp/wal.db-journal"
truncate -s 4096 "$tmp/wal.db-journal"
guarded=(invalid.db invalid.db-journal wal.db wal.db-journal orphan.db-journal)
for file in host.db run script.sql "${guarded[@]}"; do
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
for i in {1..90}; do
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
check snapshot 'from host'
check created 0
check edited 0
check shrunk 0
check live $'ok\nApple\nPear\nPlum'
check unsafe 1
check device 1
tools/vmget "/home/$dir/live.db" "$tmp/live.db" "$port"
sqlite3 -readonly "$tmp/live.db" 'pragma integrity_check; select * from fruit order by x;' |
    diff -u <(printf 'ok\nApple\nPear\nPlum\n') -
check fixture 0
check killed 'spilled and killed'
check hot 1
check replay 0
check recovered $'ok\ncommitted'
check cleanexit 0
check clean committed
check collision 1
check firsthot 1
check firstreplay 0
check firstclean $'ok\n0\n0'
for file in first.db first.db-journal; do
    tools/vmget "/home/$dir/scratch/$file" "$tmp/out" "$port"
    [[ ! -s "$tmp/out" ]]
done
check initial 0
check removed 0
check reuse $'2\nok'
check wal 1
check orphan 1
if tools/vmget "/home/$dir/orphan.db" "$tmp/unexpected" "$port" 2>/dev/null; then
    echo "Created a main file beside a nonempty orphan journal" >&2
    exit 1
fi
check timedexit 0
check timedcheck $'ok\n100\n2'
for file in "${guarded[@]}"; do
    tools/vmget "/home/$dir/$file" "$tmp/out" "$port"
    cmp "$tmp/$file" "$tmp/out"
done
tools/vmget "/home/$dir/scratch/crash.db" "$tmp/recovered.db" "$port"
sqlite3 -readonly "$tmp/recovered.db" 'pragma integrity_check; select * from t;' |
    diff -u <(printf 'ok\ncommitted\n') -
# A valid SQLite image can coexist with leaked or miscounted ext2 blocks.
# Inspect a stopped scratch partition, leaving KEEP_VM guests available.
if [[ ${KEEP_VM:-0} != 1 ]]; then
    tools/vmstop "$port"
    trap 'rm -rf "$tmp"' EXIT
    dd if="/tmp/os64-vm-$port/os64_data.img" of="$tmp/home.img" bs=1M skip=1 conv=sparse status=none
    e2fsck -fn "$tmp/home.img"
fi
echo 'SQLite QEMU tests passed'
