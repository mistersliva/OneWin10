#!/usr/bin/env bash
# Verifies and uploads windows.w10p + windows.w10p.sha256 to a GitHub Release tag.
#
# Usage:
#   scripts/publish_image.sh <tag> [path/to/image.w10p]
#   scripts/publish_image.sh --build [full|core] <tag>
#
# Examples:
#   scripts/publish_image.sh v0.7.5 work/pack/full.w10p
#   scripts/publish_image.sh --build full v0.7.5
#
# The uploaded asset is always named `windows.w10p` (with `windows.w10p.sha256`), matching
# BuildConfig.IMAGE_ASSET in app/build.gradle.kts so the Android app can auto-download and verify it.
set -euo pipefail

W="$(cd "$(dirname "$0")/.." && pwd)"
cd "$W"

BUILD_PROFILE=""
if [[ "${1:-}" == "--build" ]]; then
  shift
  BUILD_PROFILE="${1:-full}"
  shift
fi

TAG="${1:-}"
SRC="${2:-}"
if [[ -z "$TAG" ]]; then
  echo "Usage: $0 [--build <profile>] <tag> [path/to/image.w10p]" >&2
  exit 1
fi

if [[ -n "$BUILD_PROFILE" ]]; then
  echo "[publish] building image profile=$BUILD_PROFILE ..."
  scripts/build_image.sh "$BUILD_PROFILE"
  SRC="work/pack/${BUILD_PROFILE}.w10p"
elif [[ -z "$SRC" ]]; then
  if [[ -f work/pack/full.w10p ]]; then
    SRC="work/pack/full.w10p"
  elif [[ -f work/pack/core.w10p ]]; then
    SRC="work/pack/core.w10p"
  else
    echo "ERROR: no .w10p file given and neither work/pack/full.w10p nor work/pack/core.w10p exists." >&2
    exit 1
  fi
fi

[[ -f "$SRC" ]] || { echo "ERROR: file not found: $SRC" >&2; exit 1; }

# Warn if app/build.gradle.kts points to a different default tag.
if grep -q 'val appVersion' app/build.gradle.kts; then
  APP_VER="$(sed -nE 's/^val appVersion = .*"([0-9]+\.[0-9]+\.[0-9]+)".*/\1/p' app/build.gradle.kts | head -n1)"
  if [[ -n "$APP_VER" && "v${APP_VER}" != "$TAG" ]]; then
    echo "[publish] NOTE: app/build.gradle.kts appVersion is ${APP_VER}, publishing image to ${TAG}." >&2
  fi
fi

# Verify pack integrity with w10m-pack info if built (or build it quickly).
PACK_BIN="crates/w10m-pack/target/release/w10m-pack"
if [[ ! -x "$PACK_BIN" ]]; then
  cargo build --release --locked --manifest-path crates/w10m-pack/Cargo.toml
fi
echo "[publish] verifying pack: $SRC"
"$PACK_BIN" info "$SRC" | head -n 5

# Stage canonical asset names `windows.w10p` + `windows.w10p.sha256` without copying 500 MB if possible.
STAGE="$(mktemp -d "${TMPDIR:-/tmp}/windroid-publish.XXXXXX")"
trap 'rm -rf "$STAGE"' EXIT
ln -s "$(cd "$(dirname "$SRC")" && pwd)/$(basename "$SRC")" "$STAGE/windows.w10p"

echo "[publish] computing SHA-256 ..."
if command -v sha256sum >/dev/null 2>&1; then
  (cd "$STAGE" && sha256sum windows.w10p) > "$STAGE/windows.w10p.sha256"
else
  HASH="$(shasum -a 256 "$SRC" | awk '{print $1}')"
  printf '%s  windows.w10p\n' "$HASH" > "$STAGE/windows.w10p.sha256"
fi
cat "$STAGE/windows.w10p.sha256"

# Create release if it does not exist yet; otherwise upload/overwrite assets.
if gh release view "$TAG" >/dev/null 2>&1; then
  echo "[publish] uploading windows.w10p and windows.w10p.sha256 to existing release $TAG ..."
  gh release upload "$TAG" "$STAGE/windows.w10p" "$STAGE/windows.w10p.sha256" --clobber
else
  echo "[publish] creating release $TAG with windows.w10p and windows.w10p.sha256 ..."
  gh release create "$TAG" "$STAGE/windows.w10p" "$STAGE/windows.w10p.sha256" \
    --title "WinDroid ${TAG#v}" --generate-notes --verify-tag
fi
echo "[publish] done: https://github.com/${GH_REPO:-$(gh repo view --json nameWithOwner -q .nameWithOwner)}/releases/tag/$TAG"
