#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
(cd kernel && cc -c src/driver/net/ax210_firmware.S -o "$work/firmware.o")
cc -std=c11 -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I kernel/include tools/test_ax210_fw_host.c \
    kernel/src/driver/net/ax210_fw.c "$work/firmware.o" -o "$work/ax210-fw"
"$work/ax210-fw"
cc -std=gnu11 -pthread -D_POSIX_C_SOURCE=200809L -fno-builtin-strnlen -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I kernel/include -I kernel/include/driver/system -I kernel/include/memory \
    -I abi/include -include tools/test_ax210_host_lock.h tools/test_ax210_boot_host.c \
    kernel/src/driver/net/ax210.c kernel/src/driver/net/ax210_reorder.c kernel/src/driver/net/ax210_boot.c kernel/src/driver/net/ax210_scan.c \
    kernel/src/driver/net/ax210_fw.c kernel/src/driver/net/net_checksum.c kernel/src/driver/net/dhcp.c \
    "$work/firmware.o" -o "$work/ax210-boot"
for scenario in p5-pnvm cold d3 pending clock-timeout early-stop shutdown bad-token unsafe-stop \
    bad-pnvm command-reject early-init stale-reply coex-reject coex-timeout msix msix-fault \
    scan-prepare scan-bad-mcc scan-no-channel scan-passive scan-passive-timeout scan-passive-rfkill \
    assoc-prepare assoc-prepare-timeout assoc-bind assoc-bind-missing assoc-bind-retry assoc-bind-rejected \
    assoc-queue assoc-queue-peer-rejected assoc-queue-invalid \
    assoc-auth assoc-auth-wrong-peer assoc-auth-country-denied assoc-auth-channel-denied \
    assoc-auth-notice assoc-auth-notice-conflict assoc-auth-notice-denied \
    assoc-join assoc-join-rejected assoc-join-retry assoc-join-no-reply \
    wpa2-probe wpa2-probe-missing wpa2-handshake wpa2-handshake-owner-exit wpa2-handshake-cancel \
    wpa2-keys wpa2-keys-reject wpa2-keys-owner-exit wpa2-rx wpa2-rx-duplicate wpa2-traffic wpa2-traffic-no-offer \
    wifi-dhcp wifi-dhcp-busy-scan wifi-dhcp-reconnect wifi-dhcp-fault wifi-dhcp-rfkill-irq wifi-dhcp-rfkill-backstop wifi-dhcp-auth-retry wifi-dhcp-auth-no-reply \
    wifi-dhcp-5g wifi-dhcp-5g-absent wifi-dhcp-5g-fallback wifi-dhcp-5g-indoor-denied wifi-dhcp-5g-refresh \
    wifi-dhcp-passive-client wifi-dhcp-passive-client-late-country wifi-dhcp-passive-client-no-width \
    wifi-dhcp-passive-client-outdoor wifi-dhcp-passive-client-tx-burst wifi-dhcp-passive-client-vht wifi-dhcp-passive-client-vht-retry \
    wifi-dhcp-passive-client-vht-reconnect wifi-dhcp-passive-client-vht-timeout wifi-dhcp-passive-client-vht-compat wifi-dhcp-passive-client-vht-reject wifi-dhcp-passive-client-vht-single \
    wifi-dhcp-passive-client-vht-zero wifi-dhcp-passive-client-vht-rank wifi-dhcp-passive-client-vht-missing wifi-dhcp-passive-client-vht-incompatible \
    wifi-dhcp-passive-client-vht-fault wifi-dhcp-passive-client-ht40 wifi-dhcp-passive-client-ht40-tx-timeout wifi-dhcp-passive-client-ht40-ba \
    wifi-dhcp-passive-client-rx-ba wifi-dhcp-passive-client-rx-ba2 wifi-dhcp-passive-client-rx-64k wifi-dhcp-passive-client-rx-ba-reject wifi-dhcp-passive-client-rx-ba-timeout \
    wifi-dhcp-passive-client-ht40-rx-debug wifi-dhcp-passive-client-phy-test; do
    "$work/ax210-boot" "$scenario"
done
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I kernel/include -I kernel/include/memory tools/test_ax210_reorder_host.c kernel/src/driver/net/ax210_reorder.c -o "$work/reorder"
"$work/reorder"
