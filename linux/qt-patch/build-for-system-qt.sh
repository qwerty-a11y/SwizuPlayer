#!/usr/bin/env bash
# Build libQt6Quick.so with the glyph-cache resize fix against the installed Qt.
# Usage: build-for-system-qt.sh [output-lib]
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
QT_VERSION="${QT_VERSION:-$(qmake6 -query QT_VERSION)}"
QT_MAJOR_MINOR="$(printf '%s' "$QT_VERSION" | cut -d. -f1-2)"
QT_TAG="v${QT_VERSION}"
WORK="${QT_PATCH_WORK:-/tmp/swizu-qtquick-patch-${QT_VERSION}}"
OUT="${1:-$WORK/libQt6Quick.so.${QT_VERSION}}"
SRC="${QT_SOURCE_DIR:-$WORK/qtdeclarative-${QT_VERSION}}"
mkdir -p "$WORK"

if [ ! -f "$SRC/src/quick/scenegraph/qsgrhidistancefieldglyphcache.cpp" ]; then
    echo "Downloading qtdeclarative $QT_TAG ..."
    curl -L --fail --max-time 180 -o "$WORK/qtdeclarative-${QT_VERSION}.tar.gz" \
        "https://codeload.github.com/qt/qtdeclarative/tar.gz/refs/tags/${QT_TAG}"
    tar -xzf "$WORK/qtdeclarative-${QT_VERSION}.tar.gz" -C "$WORK"
fi

# Apply the version-insensitive patcher (replaces resizeTexture in place).
python3 "$HERE/apply-glyph-cache-patch.py" "$SRC"

cmake -S "$SRC" -B "$WORK/build-${QT_VERSION}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:-/usr}" \
    -DQT_BUILD_TESTS=OFF -DQT_BUILD_EXAMPLES=OFF
ninja -C "$WORK/build-${QT_VERSION}" -j "$(nproc)" lib/libQt6Quick.so.6
cp "$WORK/build-${QT_VERSION}/lib/libQt6Quick.so.${QT_VERSION}" "$OUT"
patchelf --remove-rpath "$OUT"
echo "Built $OUT for Qt $QT_VERSION"