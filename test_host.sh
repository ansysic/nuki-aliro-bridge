#!/bin/sh
# Runs the tests that need no hardware. Requires a C compiler and libsodium
# (macOS: brew install libsodium pkg-config, Debian: apt install libsodium-dev pkg-config).
set -eu
cd "$(dirname "$0")/components"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
build="${CC:-cc} -Wall -Wextra -Werror -fsanitize=address,undefined -o $out/test"

$build -Iecp/include ecp/ecp.c ecp/test_host/test_ecp.c
"$out/test"
$build -Ipn532/include pn532/pn532_frame.c pn532/test_host/test_frame.c
"$out/test"
$build -Ipn532/include pn532/pn532_chain.c pn532/test_host/test_chain.c
"$out/test"
$build -Iremote_log/include remote_log/remote_log_format.c remote_log/test_host/test_format.c
"$out/test"
$build -Istandby/include standby/standby_logic.c standby/test_host/test_logic.c
"$out/test"
sodium=${SODIUM_FLAGS:-$(pkg-config --cflags --libs libsodium)}
# shellcheck disable=SC2086
$build -Inuki/include nuki/nuki_proto.c nuki/test_host/test_proto.c $sodium
"$out/test"
# shellcheck disable=SC2086
$build -Iupdater/include updater/update_format.c updater/test_host/test_update.c $sodium
"$out/test"
