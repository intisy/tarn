#!/bin/sh
# The hook runs in a process group of its own so the kill reaches its command substitutions, which would spin on.
# The watchdog polls rather than sleeping the whole limit, since its sleep holds the output pipe open on Windows.
hook=$1
walk_from=$2
limit=$3
[ -n "$walk_from" ] && PWD=$walk_from
set -m
( . "$hook" ) &
hook_group=$!
set +m
(
    deadline=$(($(date +%s) + limit))
    while kill -0 "$hook_group" 2>/dev/null; do
        if [ "$(date +%s)" -ge "$deadline" ]; then
            kill -KILL -- "-$hook_group"
            exit
        fi
        sleep 1
    done
) > /dev/null 2>&1 &
wait "$hook_group"
