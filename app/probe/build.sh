#!/bin/bash
# Builds a program that takes the kernel's place in the app into work/build/probe: probe (default) or screen.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
NDK=${ANDROID_NDK:-$HOME/Library/Android/sdk/ndk/28.2.13676358}
mkdir -p "$ROOT/work/build/probe"
"$NDK"/toolchains/llvm/prebuilt/*/bin/aarch64-linux-android31-clang -O2 -Wall -o "$ROOT/work/build/probe/pocketnt" "$ROOT/app/probe/${1:-probe}.c"
