#!/usr/bin/env bash
set -euo pipefail
: "${QT_HOST_PATH:?Specify the desktop Qt prefix}"
: "${QT_OHOS:?Specify the HarmonyOS Qt prefix}"
: "${DEVECO_TOOLS:?Specify the command-line-tools directory}"
export DEVECO_SDK_HOME="$DEVECO_TOOLS/sdk"
export OHOS_SDK_ROOT="$DEVECO_SDK_HOME/default/openharmony"
node="${QINGYIN_NODE_EXECUTABLE:-$(command -v node)}"
export DEVECO_NODE_HOME="$DEVECO_TOOLS/tool/node"
export PATH="$DEVECO_TOOLS/bin:$DEVECO_NODE_HOME/bin:$PATH"
build=$(realpath -m "${1:-build-harmony}")
"$QT_OHOS/bin/qt-cmake" -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=OFF -DQT_HOST_PATH="$QT_HOST_PATH" -DOHOS_ARCH=arm64-v8a \
    -DQINGYIN_NODE_EXECUTABLE="$node"
cmake --build "$build" --target qingyin --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
# Stage the Qt runtime first. hvigorw must run even when Qt did not auto-detect it.
deploy="$QT_HOST_PATH/bin/harmonydeployqt"
if [[ ! -x "$deploy" ]]; then deploy=$(command -v harmonydeployqt); fi
"$deploy" --input "$build/qingyin-harmony-deployment-settings.json" --output "$build/hap" --release --no-build
(
    cd "$build/hap"
    ohpm install
    hvigorw assembleHap -p buildMode=release --no-daemon
)
hap="$build/hap/entry/build/default/outputs/default/entry-default-unsigned.hap"
test -s "$hap"
python3 tests/mobile.py "$hap"
cp "$hap" "$build/qingyin-arm64-unsigned.hap"
