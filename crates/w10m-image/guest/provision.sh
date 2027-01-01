#!/bin/bash
# Makes accounts.tsv: runs provision.exe once on PocketNT in an Android device.
#   provision.sh REMOTE [PROFILE]
# REMOTE is a directory on the device ($SERIAL, default 127.0.0.1:6520) with pocketnt and a fresh drive c, which may
# be one built with --without-accounts. The drive is used up: do not run anything else on it afterwards.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
remote=$1 profile=${2:-$here/../profiles/full.toml}
adb="adb -s ${SERIAL:-127.0.0.1:6520}"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cd "$here/../../.."
cargo run --quiet --release --manifest-path "$here/../Cargo.toml" -- accounts --profile "$profile" --out "$tmp"
"$here/build.sh" "$tmp"
$adb shell "mkdir -p $remote/c/t && rm -f $remote/c/t/accounts.out"
$adb push "$tmp/provision.exe" "$tmp/accounts.in" "$remote/c/t/"
# PocketNT's exit status is the program's.
$adb shell "cd $remote && timeout -s KILL 100 ./pocketnt --root c --log provision.log -v --system 'C:\\t\\provision.exe' 'C:\\t\\accounts.in' 'C:\\t\\accounts.out'"
$adb pull "$remote/c/t/accounts.out" "$tmp/"
[ "$(tail -1 "$tmp/accounts.out" | tr -d '\r')" = end ]
cat "$tmp/inputs.tsv" "$tmp/accounts.out" > "$here/../accounts.tsv"
wc "$here/../accounts.tsv"
