#!/bin/zsh
# GKExtras를 빌드해 js/extras-lib.js로 저장한다. Xcode가 필요하다. 인자를 주면 그 SDK(iphonesimulator)로 빌드해 그 자리에 둔다.
set -e
cd "${0:A:h}"
sdk=iphoneos target=arm64-apple-ios16.0 out=$(mktemp -d)/GKExtras.dylib
[[ -n $1 ]] && { sdk=iphonesimulator target=arm64-apple-ios16.0-simulator out=$1; }
xcrun --sdk $sdk clang++ -target $target -std=c++20 -dynamiclib -fobjc-arc -Os -fvisibility=hidden -Wall -Wno-unused-function -Wno-unused-const-variable \
  -Ishim -Igkms-local -install_name @rpath/GKExtras.dylib -framework Foundation -framework UIKit -framework CoreGraphics -framework QuartzCore -framework GameController -o "$out" Extras.mm Runtime.mm
xcrun strip -x "$out"
codesign -f -s - "$out"
[[ -n $1 ]] && exit
{
  echo '// GKExtras.dylib (iOS arm64). gkms-local(GPL-3.0)의 기능을 옮긴 라이브러리. 소스는 tools/extras, 만드는 법은 tools/extras/build.sh.'
  echo 'export const EXTRAS_NAME = "GKExtras.dylib";'
  echo "export const EXTRAS_B64 = \"$(gzip -9 -n -c "$out" | base64)\";"
} > ../../js/extras-lib.js
echo "$out"; ls -la "$out" ../../js/extras-lib.js
