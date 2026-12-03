#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
swift build --package-path "$root" -c release --arch arm64
bin=$(swift build --package-path "$root" -c release --arch arm64 --show-bin-path)
app="$root/dist/YOU and ME and HER.app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/Licenses"
install -m 755 "$bin/Totono" "$app/Contents/MacOS/Totono"
cp "$root/third_party/squirrel2/COPYRIGHT" "$app/Contents/Resources/Licenses/Squirrel.txt"
cp "$root/third_party/licenses/Zstandard.txt" "$app/Contents/Resources/Licenses/Zstandard.txt"
cp "$root/third_party/licenses/MwareStuff.txt" "$app/Contents/Resources/Licenses/MwareStuff.txt"
# The icon is game art, so it is not versioned. Without tools/icon/AppIcon.jpg the app uses the default icon.
icon="$root/tools/icon/AppIcon.jpg"
if [ -f "$icon" ]; then
  iconset=$(mktemp -d)/AppIcon.iconset
  mkdir -p "$iconset"
  for size in 16 32 128 256 512; do
    sips -s format png -z $size $size "$icon" --out "$iconset/icon_${size}x${size}.png" >/dev/null
    sips -s format png -z $((size * 2)) $((size * 2)) "$icon" --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
  done
  iconutil -c icns "$iconset" -o "$app/Contents/Resources/AppIcon.icns"
  rm -rf "$(dirname "$iconset")"
fi
cat > "$app/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>YOU and ME and HER</string>
<key>CFBundleDisplayName</key><string>Totono Runtime</string>
<key>CFBundleIdentifier</key><string>local.totono.runtime</string>
<key>CFBundleExecutable</key><string>Totono</string>
<key>CFBundleIconFile</key><string>AppIcon</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>0.1.1</string>
<key>CFBundleVersion</key><string>1</string>
<key>LSMinimumSystemVersion</key><string>26.0</string>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST
plutil -lint "$app/Contents/Info.plist"
codesign --force --sign - --timestamp=none "$app"
codesign --verify --strict "$app"
file "$app/Contents/MacOS/Totono"
otool -L "$app/Contents/MacOS/Totono"
