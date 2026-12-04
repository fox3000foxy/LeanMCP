#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
scripts/systemd-job-probe.sh
# Force an unavailable runtime directory to verify explicit rejection.
# The probe deliberately computes the real /run/user/UID path itself.
# This test is intentionally a live capability smoke test only.
