#!/bin/sh
# Tests for scripts/vtunnel-create-secret (no network, no root, no /dev/vsock).
# Usage: sh tests/test_secret.sh [path to vtunnel-create-secret]
helper="${1:-$(dirname "$0")/../scripts/vtunnel-create-secret}"
fails=0
pass() { echo "PASS  $1"; }
fail() { echo "FAIL  $1"; fails=$((fails + 1)); }
check() { if [ "$1" = 0 ]; then pass "$2"; else fail "$2"; fi; }

T=$(mktemp -d /tmp/vtunnel-secret-test.XXXXXX)
trap 'chmod -R u+rwx "$T" 2>/dev/null; rm -rf "$T"' EXIT
F="$T/etc/vtunnel/auth"

out=$(VTUNNEL_AUTH_FILE="$F" sh "$helper" 2>&1); rc=$?
check $rc "creates the secret and exits 0"
[ -f "$F" ]; check $? "the file exists"
[ "$(wc -c <"$F")" -eq 33 ]; check $? "32 characters plus a newline"
[ -z "$(head -n1 "$F" | tr -d 'A-Za-z0-9')" ]; check $? "only letters and digits"
[ "$(stat -c %a "$F")" = 600 ]; check $? "mode 600"
[ "$(stat -c %a "$T/etc/vtunnel")" = 700 ]; check $? "directory mode 700"
case "$out" in *"copy this file"*) pass "tells the admin to copy it to the clients" ;; *) fail "tells the admin to copy it to the clients" ;; esac
ls "$T/etc/vtunnel" | grep -q 'tmp'; [ $? -ne 0 ]; check $? "no temporary file left behind"

before=$(cksum <"$F")
out2=$(VTUNNEL_AUTH_FILE="$F" sh "$helper" 2>&1); rc=$?
[ $rc = 0 ] && [ "$(cksum <"$F")" = "$before" ]; check $? "an existing secret is left alone"
[ -z "$out2" ]; check $? "and the second run says nothing"

: >"$F"
VTUNNEL_AUTH_FILE="$F" sh "$helper" >/dev/null 2>&1
[ "$(wc -c <"$F")" -eq 33 ]; check $? "an empty file is replaced"

G="$T/other/auth"
VTUNNEL_AUTH_FILE="$G" sh "$helper" >/dev/null 2>&1
[ "$(cat "$F")" != "$(cat "$G")" ]; check $? "two runs give different secrets"

mkdir -p "$T/ro" && chmod 500 "$T/ro"
if [ "$(id -u)" = 0 ]; then
    echo "SKIP  unwritable directory (running as root)"
else
    VTUNNEL_AUTH_FILE="$T/ro/sub/auth" sh "$helper" >/dev/null 2>&1; rc=$?
    [ $rc -ne 0 ] && [ ! -e "$T/ro/sub" ]; check $? "an unwritable directory fails with a non-zero exit"
fi

[ $fails = 0 ] && echo "ALL PASSED (0 failures)" || echo "FAILED ($fails failures)"
[ $fails = 0 ]
