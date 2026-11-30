#!/bin/sh
# Offline CLI checks that need no vsock. Usage: tests/test_cli.sh <vtunnel binary>
# -V and -h used to run after the /dev/vsock probe and failed on machines without
# access to it; they are only meaningful to test where /dev/vsock is not usable.
bin="${1:?usage: test_cli.sh <vtunnel binary>}"
fail=0
if [ -r /dev/vsock ] && [ -w /dev/vsock ]; then
    echo "SKIP  -V/-h without /dev/vsock (this machine can open it)"
    exit 0
fi
out=$("$bin" -V 2>&1); rc=$?
case "$out" in *"version "*) [ $rc = 0 ] && echo "PASS  -V prints the version without /dev/vsock" || { echo "FAIL  -V rc=$rc"; fail=1; } ;; *) echo "FAIL  -V: '$out'"; fail=1 ;; esac
out=$("$bin" --version 2>&1)
case "$out" in *"version "*) echo "PASS  --version" ;; *) echo "FAIL  --version: '$out'"; fail=1 ;; esac
out=$("$bin" -h 2>&1); rc=$?
case "$out" in *"Usage:"*) [ $rc = 0 ] && echo "PASS  -h prints usage and exits 0 without /dev/vsock" || { echo "FAIL  -h rc=$rc"; fail=1; } ;; *) echo "FAIL  -h: '$out'"; fail=1 ;; esac
out=$("$bin" -s 2>&1); rc=$?
case "$out" in *"authentication string is required"*) echo "PASS  server without a secret says why (when /dev/vsock is available)" ;; *) echo "INFO  -s stops earlier here: '$(echo "$out" | head -1)'" ;; esac
[ $fail = 0 ] && echo "ALL PASSED (0 failures)" || echo "FAILED"
exit $fail
