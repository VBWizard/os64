#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -std=gnu11 -D_POSIX_C_SOURCE=200809L -O1 -g -Wall -Wextra -Werror -fno-builtin -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I kernel/include -I kernel/include/driver/system \
    -I kernel/include/memory -I abi/include -include tools/test_ax210_host_lock.h \
    tools/test_dual_nic_host.c kernel/src/driver/net/{arp,ethernet,ipv4,net_device,net_checksum}.c \
    -o "$work/dual-nic"
"$work/dual-nic"
cc -std=gnu11 -D_POSIX_C_SOURCE=200809L -O1 -g -Wall -Wextra -Werror -fno-builtin -masm=intel \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I kernel/include -I kernel/include/driver/system -I kernel/include/memory -I abi/include \
    -include tools/test_ax210_host_lock.h tools/test_datagram_write_host.c \
    kernel/src/driver/net/{udp_conn,icmp_conn}.c -o "$work/datagram-write"
"$work/datagram-write"
