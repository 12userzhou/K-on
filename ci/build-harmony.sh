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
    cp harmonyos/Playback.ets "$build/hap/entry/src/main/ets/qability/"
    for media in AppScope/resources/base/media/app_icon.png entry/src/main/resources/base/media/{startIcon,foreground,background}.png; do
        cp harmonyos/qingyin.png "$build/hap/$media"
    done
    cd "$build/hap"
    # Qt writes the default launcher name into every locale during deployment.
    python3 - <<'PY'
import json
from pathlib import Path

ability = Path("entry/src/main/ets/qability/QAbility.ets")
source = ability.read_text()
if "updatePlayback(" not in source:
    if source.count("  onCreate(") != 1 or source.count("return qpa.handleAbilityOnDestroy(this);") != 1:
        raise SystemExit("Unexpected Qt ability template")
    source = "import { Playback } from './Playback';\n" + source.replace("  onCreate(", """
  private playback: Playback = new Playback();

  updatePlayback(state: string, title: string, command: (action: string) => void): void {
    this.playback.update(this.context, state, title, command);
  }

  onCreate(""").replace("return qpa.handleAbilityOnDestroy(this);",
                       "return this.playback.close(this.context).then(() => qpa.handleAbilityOnDestroy(this));")
    ability.write_text(source)

# Avoid logging launch parameters on cold starts and when returning from another app.
for template in (ability, Path("entry/src/main/ets/qabilitystage/QAbilityStage.ets")):
    lines = template.read_text().splitlines(keepends=True)
    template.write_text("".join(line for line in lines if not ("hilog." in line and "JSON.stringify" in line)))

# Remove the previous SVG with the same resource ID on incremental builds.
for scope in ("AppScope", "entry/src/main"):
    (Path(scope) / "resources/base/media/qingyin.svg").unlink(missing_ok=True)

for root, key in (("AppScope", "app_name"), ("entry/src/main", "QAbility_label")):
    resources = Path(root) / "resources"
    base = resources / "base/element/string.json"
    english = resources / "en_US/element/string.json"
    data = json.loads((english if english.exists() else base).read_text(encoding="utf-8"))
    names = [item for item in data["string"] if item["name"] == key]
    if len(names) != 1:
        raise SystemExit(f"Missing or ambiguous launcher label {key}")
    names[0]["value"] = "K-on"
    english.parent.mkdir(parents=True, exist_ok=True)
    english.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
PY
    ohpm install
    hvigorw assembleHap -p buildMode=release --no-daemon
)
hap="$build/hap/entry/build/default/outputs/default/entry-default-unsigned.hap"
test -s "$hap"
python3 tests/mobile.py "$hap"
cp "$hap" "$build/K-on-arm64-unsigned.hap"
