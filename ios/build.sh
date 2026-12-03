#!/bin/sh
# Builds the iPad app. With a device id (from `xcrun devicectl list devices`) it also installs it.
#   TOTONO_TEAM=XXXXXXXXXX ios/build.sh [DEVICE_ID]
# Without TOTONO_TEAM it builds for the simulator only.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
icons="$here/Assets.xcassets/AppIcon.appiconset"
mkdir -p "$icons"
printf '{"info":{"author":"xcode","version":1}}\n' > "$here/Assets.xcassets/Contents.json"
# The icon is game art and is not versioned. Without tools/icon/AppIcon.jpg the icon set stays empty.
if [ -f "$here/../tools/icon/AppIcon.jpg" ]; then
  sips -s format png -z 1024 1024 "$here/../tools/icon/AppIcon.jpg" --out "$icons/icon.png" >/dev/null
  printf '{"images":[{"filename":"icon.png","idiom":"universal","platform":"ios","size":"1024x1024"}],"info":{"author":"xcode","version":1}}\n' > "$icons/Contents.json"
else
  rm -f "$icons/icon.png"
  printf '{"images":[{"idiom":"universal","platform":"ios","size":"1024x1024"}],"info":{"author":"xcode","version":1}}\n' > "$icons/Contents.json"
fi
TOTONO_TEAM=${TOTONO_TEAM:-} xcodegen generate --quiet --spec "$here/project.yml" --project "$here"
dd="$here/../.build/ios-app"
if [ -z "${TOTONO_TEAM:-}" ]; then
  xcodebuild -quiet -project "$here/TotonoiOS.xcodeproj" -scheme TotonoiPad -configuration Release -destination 'generic/platform=iOS Simulator' -derivedDataPath "$dd" build
  echo "$dd/Build/Products/Release-iphonesimulator/TotonoiPad.app"
  exit 0
fi
xcodebuild -quiet -project "$here/TotonoiOS.xcodeproj" -scheme TotonoiPad -configuration Release -destination 'generic/platform=iOS' -derivedDataPath "$dd" -allowProvisioningUpdates build
app="$dd/Build/Products/Release-iphoneos/TotonoiPad.app"
echo "$app"
if [ $# -ge 1 ]; then xcrun devicectl device install app --device "$1" "$app"; fi
