#!/bin/sh
# Capability probe: never treats PID 1 or the presence of systemd-run as sufficient.
set -eu
command -v systemd-run >/dev/null 2>&1 || { echo 'unsupported: systemd-run missing'; exit 69; }
command -v systemctl >/dev/null 2>&1 || { echo 'unsupported: systemctl missing'; exit 69; }
uid=$(id -u)
[ -S "/run/user/$uid/bus" ] || { echo 'unsupported: user bus missing'; exit 69; }
export XDG_RUNTIME_DIR="/run/user/$uid"
export DBUS_SESSION_BUS_ADDRESS="unix:path=$XDG_RUNTIME_DIR/bus"
systemctl --user show-environment >/dev/null 2>&1 || { echo 'unsupported: user manager inaccessible'; exit 69; }
# Actual transient unit execution is required: availability is not capability.
systemd-run --user --wait --collect --quiet /usr/bin/true >/dev/null 2>&1 || { echo 'unsupported: transient user services unavailable'; exit 69; }
echo 'supported: systemd user transient services'
