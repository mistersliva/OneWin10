#!/usr/bin/env bash
# Builds a program for ARM64 Windows, as kernel/tests/build.sh does: clang and lld, no SDK, and import libraries from
# the export tables of the DLLs in ROOT. build.sh OUTDIR [NAME]
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
W="$(cd "$HERE/../../.." && pwd)"
ROOT="${ROOT:-$W/work/rootfs/core/c}" LLVM="${LLVM:-/opt/homebrew/opt/llvm@22/bin}" LLD="${LLD:-/opt/homebrew/opt/lld@22/bin}"
OUT="${1:?output directory}" NAME="${2:-provision}"
mkdir -p "$OUT"
libs=()
for dll in $(sed -n 's|^// link: ||p' "$HERE/$NAME.c"); do
    python3 -I "$W/kernel/tools/pe.py" "$ROOT/Windows/System32/$dll" > "$OUT/$dll.def"
    "$LLVM/llvm-dlltool" -m arm64 -d "$OUT/$dll.def" -l "$OUT/$dll.lib"
    libs+=("$OUT/$dll.lib")
done
"$LLVM/clang" --target=aarch64-pc-windows-msvc -O1 -ffreestanding -fshort-wchar -fms-extensions -Wall -Wextra -c "$HERE/$NAME.c" -o "$OUT/$NAME.obj"
"$LLD/lld-link" /nologo /Brepro /machine:arm64 /subsystem:console /entry:start /nodefaultlib "/out:$OUT/$NAME.exe" "$OUT/$NAME.obj" "${libs[@]}"
