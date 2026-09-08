#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
swift build --package-path "$root" -c release --arch arm64
app="$root/dist/YOU and ME and HER.app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/Licenses"
install -m 755 "$root/.build/arm64-apple-macosx/release/Totono" "$app/Contents/MacOS/Totono"
cp "$root/third_party/squirrel2/COPYRIGHT" "$app/Contents/Resources/Licenses/Squirrel.txt"
cp "$root/third_party/licenses/Zstandard.txt" "$app/Contents/Resources/Licenses/Zstandard.txt"
cp "$root/third_party/licenses/MwareStuff.txt" "$app/Contents/Resources/Licenses/MwareStuff.txt"
cat > "$app/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>YOU and ME and HER</string>
<key>CFBundleDisplayName</key><string>Totono Runtime</string>
<key>CFBundleIdentifier</key><string>local.totono.runtime</string>
<key>CFBundleExecutable</key><string>Totono</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>0.1.0</string>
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
