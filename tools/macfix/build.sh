#!/bin/zsh
# GKMacFix.m을 빌드해 js/macfix.js로 저장한다. Xcode가 필요하다.
set -e
cd "${0:A:h}"
out=$(mktemp -d)/GKMacFix.dylib
xcrun --sdk iphoneos clang -target arm64-apple-ios16.0 -dynamiclib -fobjc-arc -Os -Wall -Wextra -Werror \
  -install_name @rpath/GKMacFix.dylib -framework UIKit -framework Foundation -framework CoreGraphics -framework QuartzCore -framework Metal -framework AVFoundation -framework MetricKit -framework OSLog -DGK_VERSION="\"$(date +%Y.%m.%d)\"" -o "$out" GKMacFix.m
xcrun strip -x "$out"
codesign -f -s - "$out"
{
  echo '// GKMacFix.dylib (iOS arm64). Mac·iPad·iPhone Duo의 화면을 맞추고 게임 안 설정을 넣는 트윅. tools/macfix/build.sh로 만든다.'
  echo 'export const MACFIX_NAME = "GKMacFix.dylib";'
  echo "export const MACFIX_B64 = \"$(base64 -i "$out")\";"
} > ../../js/macfix.js
echo "$out"
