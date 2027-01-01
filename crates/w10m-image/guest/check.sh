#!/bin/bash
# Checks the accounts of a built drive on PocketNT: lsass has to find every account and group of accounts.tsv under
# its RID, and a service of .\DefApps has to run as DefApps with just the groups that SAM gives it.
#   check.sh REMOTE [NAME]
# REMOTE is a directory on the device ($SERIAL, default 127.0.0.1:6520) with pocketnt and a fresh drive NAME (c).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
remote=$1 root=${2:-c}
adb="adb -s ${SERIAL:-127.0.0.1:6520}"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
run() { $adb shell "cd $remote && timeout -s KILL 60 ./pocketnt --root $root --log check.log --system $*" < /dev/null; }

"$here/build.sh" "$tmp" check
# want: name, RID, 1 for a user or 4 for a local group. groups: the RIDs of DefApps' groups.
python3 -I - "$here/../accounts.tsv" "$tmp" <<'P'
import re, struct, sys
key, want, groups = '', [], []
for line in open(sys.argv[1]):
    f = line.rstrip('\n').split('\t')
    if f[0] == 'K':
        key = f[1]
    elif f[0] == 'V':
        name = re.search(r'Domains\\Account\\(Users|Aliases)\\Names\\(.*)$', key)
        if name:
            want.append('%s\t%d\t%d\n' % (name[2], int(f[2], 16), 1 if name[1] == 'Users' else 4))
        if key.lower().endswith('\\%08x' % 2781) and 'Account\\Aliases\\Members' in key:
            groups = ['%d\n' % r for r, in struct.iter_unpack('<I', bytes.fromhex(f[3]))]
open(sys.argv[2] + '/want', 'w').writelines(want)
open(sys.argv[2] + '/names.txt', 'w').writelines(w.split('\t')[0] + '\n' for w in want)
open(sys.argv[2] + '/groups', 'w').writelines(sorted(groups))
P
printf '%s\r\n' '@echo off' 'C:\t\check.exe grant DefApps' \
    'C:\Windows\System32\sc.exe create check binPath= "C:\t\check.exe token C:\t\token.out" type= own obj= .\DefApps' \
    'C:\Windows\System32\sc.exe start check' > "$tmp/service.cmd"
$adb shell "mkdir -p $remote/$root/t && rm -f $remote/$root/t/*.out"
$adb push "$tmp/check.exe" "$tmp/names.txt" "$tmp/service.cmd" "$remote/$root/t/" > /dev/null

run "'C:\\t\\check.exe' names 'C:\\t\\names.txt' 'C:\\t\\names.out'"
$adb pull "$remote/$root/t/names.out" "$tmp/have" > /dev/null
diff "$tmp/want" "$tmp/have"
echo "$(wc -l < "$tmp/have") accounts and groups found under their RIDs"

# It says 1053, and rightly so: check.exe ends without ever talking to the service manager.
run "cmd.exe /c 'C:\\t\\service.cmd'" > "$tmp/sc" || true
$adb pull "$remote/$root/t/token.out" "$tmp/token" > /dev/null || { cat "$tmp/sc"; exit 1; }
head -1 "$tmp/token"
grep -q '^user S-1-5-21-.*-2781$' "$tmp/token"
# 513, "None", is everybody's primary group.
sed -n 's/^group S-1-5-21-.*-\([0-9]*\)$/\1/p' "$tmp/token" | grep -v '^513$' | sort | diff "$tmp/groups" -
echo "$(wc -l < "$tmp/groups") groups, all from SAM"
