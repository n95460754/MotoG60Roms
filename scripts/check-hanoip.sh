#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Read-only check of a Moto G60 in fastboot mode before any RAM boot. Writes nothing to the phone.
#   ./scripts/check-hanoip.sh
set -euo pipefail

command -v fastboot >/dev/null || { echo "fastboot not found (install Android platform-tools)"; exit 1; }

get() { fastboot getvar "$1" 2>&1 | sed -n "s/^$1: *//p" | head -1; }

product=$(get product)
unlocked=$(get unlocked)
securestate=$(get securestate || true)
maxdl=$(get max-download-size)
slot=$(get current-slot || true)

echo "product            : ${product:-?}"
echo "unlocked           : ${unlocked:-?} ${securestate:+($securestate)}"
echo "current slot       : ${slot:-?}"
echo "max-download-size  : ${maxdl:-?}"

fail=0
case "$product" in
  hanoip*) ;;
  *) echo "!! this is not a Moto G60/G40 Fusion (hanoip). Stop: memory maps differ per phone."; fail=1 ;;
esac
[ "$unlocked" = "yes" ] || { echo "!! bootloader is locked: 'fastboot boot' of an unsigned image will be refused."; fail=1; }

if [ -n "$maxdl" ]; then
  bytes=$((maxdl))
  echo "=> one 'fastboot boot' image can be at most $((bytes / 1048576)) MiB."
  echo "   pass it to: scripts/pack-ramroot.py ... --download-limit $maxdl"
fi
exit $fail
