#!/bin/sh
set -eu

"$@"
if [ -f build/hold-chat-build ]; then
    printf '%s\n' ready > build/chat-build-held
    remaining=450
    while [ -f build/hold-chat-build ]; do
        if [ "$remaining" -eq 0 ]; then
            printf '%s\n' 'Test did not release the completed chat build' >&2
            exit 1
        fi
        remaining=$((remaining - 1))
        sleep 0.1
    done
fi
