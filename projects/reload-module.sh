#!/bin/sh
set -eu

module=$1
source=$2
output=$3
shift 3

mkdir -p build
# Let the build and its children hold the lock until they finish or are stopped.
exec flock --no-fork build/module-build.lock make --no-print-directory -s -j2 \
    "RELOAD_MODULE=$module" "RELOAD_SOURCE=$source" "RELOAD_OUTPUT=$output" "$@" reload-module
