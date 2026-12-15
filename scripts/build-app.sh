#!/bin/zsh
# Package the outfit border daemon as a proper menu bar app bundle.
# LSUIElement keeps it out of the Dock. Ad-hoc signing verifies the local
# bundle; it is not Developer ID signing or notarization for distribution.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APP="$ROOT/outputs/Window Xmas.app"
STAGE="$(mktemp -d /tmp/window-xmas-build.XXXXXX)"
trap 'rm -rf "$STAGE"' EXIT

make -C "$ROOT" >/dev/null

STAGED="$STAGE/Window Xmas.app/Contents"
mkdir -p "$STAGED/MacOS"
cp -f "$ROOT/bin/borders"     "$STAGED/MacOS/WindowXmas"
cp -f "$ROOT/AppInfo.plist"   "$STAGED/Info.plist"
mkdir -p "$STAGED/Resources" "$STAGE/AppIcon.iconset"
clang -O2 -fobjc-arc -I"$ROOT/src" "$ROOT/scripts/build-icon.m" -framework Cocoa -o "$STAGE/build-icon"
"$STAGE/build-icon" "$STAGE/AppIcon.iconset"
iconutil -c icns "$STAGE/AppIcon.iconset" -o "$STAGED/Resources/AppIcon.icns"
chmod +x "$STAGED/MacOS/WindowXmas"

xattr -cr "$STAGE/Window Xmas.app"
codesign --force --deep --sign - "$STAGE/Window Xmas.app"
codesign --verify --deep --strict "$STAGE/Window Xmas.app"

mkdir -p "$ROOT/outputs"
rm -rf "$APP"
ditto "$STAGE/Window Xmas.app" "$APP"
echo "$APP"
