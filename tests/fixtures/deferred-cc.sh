#!/bin/sh
set -eu
printf 'Deferred compiler started\n' >&2
attempt=0
while [ ! -f build/release-compiler ]; do
    attempt=$((attempt + 1))
    [ "$attempt" -lt 200 ] || exit 1
    sleep 0.05
done
cc -Isrc -shared -fPIC "$1" -o "$2" -lraylib
printf 'Deferred compiler exiting\n' >&2
