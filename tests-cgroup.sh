#!/bin/sh
set -eu
pid="$(systemctl show -P MainPID leanmcp)"
[ "$pid" -gt 0 ]
printf 'leanmcp pid=%s cgroup=' "$pid"
cat "/proc/$pid/cgroup"
printf 'leanmcp RSS KiB='; awk '/VmRSS:/{print $2}' "/proc/$pid/status"
printf 'service MemoryCurrent='; systemctl show -P MemoryCurrent leanmcp
