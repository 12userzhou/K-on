# 轻音（K-on）构建指南

在项目根目录执行以下命令。各平台用独立的构建目录。完整的工具安装和制品检查步骤见 [GitHub Actions 工作流](../.github/workflows/build.yml)。`main` 分支推送、拉取请求和手动触发均会运行构建。工作流只读仓库内容，制品保留七天，移动制品不包含签名。

## 用手机启动云端构建

在手机浏览器登录有仓库写入权限的 GitHub 账号，打开 [Actions → Build K-on](https://github.com/12userzhou/K-on/actions/workflows/build.yml)，点 **Run workflow**，选择 `main` 并确认。任务提交后可以关电脑。打开对应运行记录就能看各平台进度、取消任务或重跑失败项。推送到 `main` 后会自动构建，无需重复点击。

云端只处理已推送的代码。安卓正式签名在发布机器上完成，签名材料留在仓库外。需要安装时从 [Releases](https://github.com/12userzhou/K-on/releases/latest) 下载已签名的 APK。

## 共同要求

- CMake 3.21 或更新版本、C++17、Qt Widgets、Multimedia、Svg。桌面 Qt 最低 6.6。测试需要 Qt Test。Qt 的多媒体和平台插件必须与目标运行库版本一致。
- 桌面联网版使用 Node.js 24 或更新版本。首次构建和锁文件变化后在配置 CMake 前运行 `npm --prefix service ci --ignore-scripts --no-fund --no-audit`。保留锁文件引用的 `service/vendor/KuGouMusicApi-v1.6.3.tgz`。无需执行依赖包的安装脚本。
- `QINGYIN_NODE_EXECUTABLE` 指定测试与移动构建使用的主机 Node.js。播放器只查找 Linux 的 `/usr/bin/node`，或 Windows 程序旁的 `node.exe` 和 `Program Files/nodejs/node.exe`。从安装目录运行时保留 `bin`、`share` 和平台插件的相对位置。
- `QINGYIN_LOCAL_ONLY=ON` 只构建本地音频、队列和歌词，可省略 npm 步骤。此模式限桌面。
- Android 和 HarmonyOS 自动使用 `QINGYIN_EMBEDDED=ON`。主机还需 Node.js 24+、npm、C11 编译器、Perl、make 和目标 zlib。下面两条安装命令在项目根目录执行一次，锁文件变化后重跑。CMake 会按 SHA-256 校验 QuickJS-NG 源码。移动端内置原生运行时和固定版本的服务脚本，无需在手机安装 Node.js。

```bash
npm --prefix service ci --ignore-scripts --no-fund --no-audit
npm --prefix mobile ci --ignore-scripts --no-fund --no-audit
```

## Linux

常规安装见 [README](../README.md)。完整构建建议确认存在 `qingyin-login`、`qingyin-spotify`、`qingyin` 三个文件和下列六组测试。

| CTest 组 | 覆盖范围 |
| --- | --- |
| `local` | 自生成静音音频、LRC 解析、歌词定位、手动文件和快捷键 |
| `window` | 模拟登录、独立 Spotify 窗口、LX 音源管理、搜索、分页、队列和取消 |
| `providers` | 模拟接口、平台限制、脚本隔离、HTTPS 链接导入和匿名歌词 |
| `spotify` | 真实回环 HTTP 回调、模拟授权服务器、PKCE 和最小资料返回 |
| `playlist` | 多平台链接、文本和文件解析、匹配评分、分页、模拟账号写入和权限检查 |
| `mpris` | 独立 D-Bus、播放控制、元数据、多实例和退出 |

在线重连测试只使用回环地址和生成的静音 WAV。常规测试模拟 503、切歌时地址缺失、网络错误和取消重连。有音频输出时还会实测响应提前截断。Linux CI 使用虚拟输出并设置 QINGYIN_REQUIRE_AUDIO=1，缺少输出时会报告失败。长测会在 970 秒音频处截断响应，检查恢复后进度超过 20 分钟。Linux 下单独运行长测，避免常规 CTest 的超时限制。

```bash
QT_QPA_PLATFORM=offscreen QT_LOGGING_RULES='qt.multimedia.*=false;qt.network.*=false' QTEST_FUNCTION_TIMEOUT=1600000 QINGYIN_STREAM_SOAK=1 build/gui_tests reconnectStream
```

`QINGYIN_WEB_LOGIN=OFF` 可关闭官网组件。未找到 WebEngineWidgets 时也会关闭它。关闭 `QINGYIN_MPRIS` 和 `QINGYIN_KEYRING` 可去掉会话 D-Bus 和密钥环依赖。MPRIS 测试还需要 dbus-run-session、Python dbus 和 gi。安装 playerctl 可以附带验证命令行控制。纯本地版只注册 `local`。

```bash
cmake -S . -B build-local -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DQINGYIN_LOCAL_ONLY=ON
cmake --build build-local --parallel 4
ctest --test-dir build-local --output-on-failure --no-tests=error

# 以下命令使用已完成的 Linux 完整版构建
desktop-file-validate assets/qingyin.desktop
cmake --install build --prefix "$PWD/build/stage"
/usr/bin/python3 tests/desktop.py "$PWD/build/stage"
/usr/bin/python3 tests/mpris.py "$PWD/build/stage/bin/qingyin"
```

Linux 构建包保留桌面入口、图标和服务依赖。目标系统仍需可用的 Qt 运行库、平台及多媒体插件，以及符合版本要求的 Node.js。跨发行版建议重新从源码构建。

## 在 Linux 上验证移动端

安装 Qt Network、zlib 开发文件并完成两组 npm 安装后，可以直接编译移动版的同一套 C++ 与服务代码。默认测试不联网。

```bash
cmake -S . -B build-embedded -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
  -DQINGYIN_EMBEDDED=ON -DQINGYIN_NODE_EXECUTABLE="$(command -v node)"
cmake --build build-embedded --parallel 4
ctest --test-dir build-embedded --output-on-failure --no-tests=error
```

可选的 `QT_QPA_PLATFORM=offscreen QINGYIN_LIVE=1 build-embedded/embedded_tests` 会访问公开目录、读取波点推荐歌单、测试网易云歌单向 QQ 音乐匹配、初始化登录并取消。不会发送短信或写入真实歌单。平台可能限流或要求额外验证。这项检查无法代替 Android 应用跳转、官网授权或鸿蒙真机测试。额外设置 `QINGYIN_CHECK_ART=1` 可在 `publicCatalog` 中检查公开封面下载和解码。请勿在联网登录测试中开启截图。

## Windows x64

示例使用 PowerShell、Visual Studio 2022 的 C++ 桌面工作负载、Qt 6.10.3 MSVC 2022 x64 和 Node.js 24。确保 Qt 已安装 Multimedia 和 ShaderTools。

```powershell
$qt = 'C:/Qt/6.10.3/msvc2022_64'
$env:PATH = "$qt/bin;$env:PATH"
$node = (Get-Command node.exe).Source
npm.cmd --prefix service ci --ignore-scripts --no-fund --no-audit
cmake -S . -B build-win -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$qt" -DBUILD_TESTING=ON "-DQINGYIN_NODE_EXECUTABLE=$node"
cmake --build build-win --config Release --parallel 4
ctest --test-dir build-win -C Release --output-on-failure --no-tests=error
cmake --install build-win --config Release --prefix "$PWD/stage"
```

安装阶段运行 Qt 部署工具。MSVC 构建使用 CMake 的 `InstallRequiredSystemLibraries` 将 Visual C++ 运行库部署到 `bin`。请检查 `bin/qt.conf`、`plugins/platforms/qwindows.dll`、`plugins/multimedia`、配套的 FFmpeg 库和 Visual C++ 运行库。使用 `stage/bin/K-on.exe` 启动。在打包 Node.js 时，需要同时保存对应版本的许可，详见工作流。Windows 的 CTest 有五组，仅 Linux 官网组件相关的界面用例会跳过。MinGW 构建须使用与目标 Qt 匹配的编译器运行库。

Windows 工作流还会解压最终的 ZIP，在独立步骤中使用包内的 Qt、Node.js 和服务脚本检查本地播放、音源和 Spotify 回环授权。测试程序、Qt Test 和离屏插件只加到临时验证目录。授权测试拦截浏览器打开动作，由本机回送拒绝结果，全程不使用真实账号。

## Android 手机、平板与电视

示例使用 Linux 主机、JDK 21、Android SDK 平台 36、Build Tools 36.0.0、NDK 30.0.16248370、Qt 6.12.1 的 Linux 和 Android 套件。配置好 `JAVA_HOME`、`ANDROID_HOME` 和 `PATH`。Qt Android 需包含 Svg、Multimedia、ShaderTools，主机 Qt 需包含 ShaderTools。按目标设备选择一行，把下方的 `abi` 和 `kit` 改成对应值。

| 设备 | abi | kit |
| --- | --- | --- |
| 64 位 ARM 手机、平板或电视 | `arm64-v8a` | `android_arm64_v8a` |
| 32 位 ARM 手机或电视盒子 | `armeabi-v7a` | `android_armv7` |
| 64 位 x86 安卓系统 | `x86_64` | `android_x86_64` |
| 32 位 x86 安卓系统 | `x86` | `android_x86` |

```bash
export ANDROID_SDK_ROOT="$ANDROID_HOME"
export ANDROID_NDK_ROOT="$ANDROID_HOME/ndk/30.0.16248370"
qt="$HOME/Qt/6.12.1"
abi=arm64-v8a
kit=android_arm64_v8a
build="build-android-$abi"
bash ci/android-tls.sh "$abi"
# 部分 Qt 6.12.1 的 ARMv7 安装包缺少执行权限
test -x "$qt/$kit/bin/qt-cmake" || chmod u+x "$qt/$kit/bin/qt-cmake"
"$qt/$kit/bin/qt-cmake" -S . -B "$build" -G Ninja \
  -DQT_HOST_PATH="$qt/gcc_64" -DANDROID_SDK_ROOT="$ANDROID_SDK_ROOT" \
  -DANDROID_NDK_ROOT="$ANDROID_NDK_ROOT" -DANDROID_ABI="$abi" \
  -DQINGYIN_NODE_EXECUTABLE="$(command -v node)" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build "$build" --target apk --parallel 4
python3 tests/mobile.py --abi "$abi" "$build/android-build/qingyin.apk"
```

`$build/android-build/qingyin.apk` 是未签名发布包。各架构使用独立目录。调试版请另建目录并使用 `-DCMAKE_BUILD_TYPE=Debug`。不要把调试密钥、调试包或本机配置纳入发布。

### Android 登录存储测试

在不含个人数据的 Android 9 或更高版本模拟器中运行。需要 JDK 21、Android SDK 的 platform 36 与 build-tools 36.0.0，把 `adb`、`aapt`、`d8`、`zipalign` 和 `apksigner` 所在目录加入 PATH，并设置 `ANDROID_HOME`。

```bash
python3 tests/android_storage.py emulator-5554
```

脚本编译实际使用的 `LoginStorage.java`，用临时签名安装独立测试应用。只写入虚构数据，验证跨进程恢复、替换、平台隔离、异常记录和删除，最后卸载测试应用。整个过程不访问轻音的数据、正式签名或真实账号。

### Android 后台播放测试

在无个人账号的专用 Android 模拟器中安装签名包。将 `emulator-5554` 替换成该模拟器的序列号。确保 SDK 的 `adb` 在 PATH 中。

```bash
python3 tests/android_playback.py emulator-5554 --prepare
```

打开轻音的“更多 → 选择本地音频…”，在下载目录选择生成的 `K-on-test.wav`，确认开始播放后运行下条命令。脚本会回到桌面，检查前台播放服务，通过系统媒体按键暂停、恢复和停止，核对播放在同一进程中前进、停止后服务退出。该测试不需要登录。

```bash
python3 tests/android_playback.py emulator-5554
```

### Android TV 遥控器测试

手机和电视共用同一套 APK。构建检查会从合并后的清单验证手机和电视两个入口、可选的触屏及 Leanback 特性，并读取横幅检查尺寸。若修改 `assets/tv-banner.svg`，使用 `rsvg-convert -o android/res/drawable-xhdpi/tv_banner.png assets/tv-banner.svg` 更新 320 × 180 的资源。

在没有个人数据的 Android TV 模拟器中安装签名包。以下命令查询电视入口，并在应用专用的 Music 目录创建两段静音 WAV 和一份定时歌词，文件已存在时会停止。

```bash
adb -s emulator-5554 shell cmd package resolve-activity --brief \
  -a android.intent.action.MAIN -c android.intent.category.LEANBACK_LAUNCHER -p org.qingyin.player
python3 tests/android_playback.py emulator-5554 --prepare-tv
```

用遥控器进入“更多 → 电视音乐目录”，选中 `K-on-test.wav`，按确定播放。按左跳至播放控制，按上选中正在播放区域，按确定打开歌词。等待歌词加载，确认焦点进入当前歌词。第一行播放期间按一次下键，再按确定，应跳到 60 秒并继续播放。手动选择其他行时，播放进度不应抢走选择。返回列表，用上一首和下一首在两段静音间切换，再运行 `python3 tests/android_playback.py emulator-5554` 检查后台和媒体按钮。也请验证搜索框、子菜单和弹窗的退出行为。模拟器测试不能替代实际电视上的音频输出、输入法及遥控器兼容性测试。

### Android 发布签名和校验

安装请到 [Releases](https://github.com/12userzhou/K-on/releases/latest) 下载签名版 APK。轻音的 Android 包名为 `org.qingyin.player`，正式版签名证书的 SHA-256 指纹为 `091b2e437a9719ae18b71a443e6d88c4d90e3d3a29d9a4c94e1d642e887b5623`。可用以下命令核对下载的 APK，替换文件名即可。

```bash
python3 tests/mobile.py --abi arm64-v8a --signer-sha256 091b2e437a9719ae18b71a443e6d88c4d90e3d3a29d9a4c94e1d642e887b5623 K-on-1.2.1-android-arm64.apk
```

验证其他架构时同步调整 `--abi` 和文件名。发布者应先核对构建提交和制品摘要，再运行未签名包检查。测试会使用 readelf 或 llvm-readelf 检查 C++ 运行库符号，并检查 ZIP 对齐和所有原生库的 ELF 加载段。打包时保留 Qt 自带的 `libavformat.so`，以避免 NDK 27 的二次剥离破坏段对齐。使用受控环境中的发布密钥签名，密码由工具交互读取。

```bash
tools="$ANDROID_HOME/build-tools/36.0.0"
"$tools/apksigner" sign --ks "$KEYSTORE" --ks-key-alias "$KEY_ALIAS" \
  --v4-signing-enabled false --out "$SIGNED_APK" "$UNSIGNED_APK"
python3 tests/mobile.py --abi "$abi" --signer-sha256 "$CERT_SHA256" "$SIGNED_APK"
```

`CERT_SHA256` 应来自预先确认的发布证书。签名后勿重新压缩或对齐 APK。只上传验签通过的成品，按最终文件生成 `SHA256SUMS`。私钥和密码保留在发布者本机并加密备份，后续版本沿用该密钥并递增 Android 版本号。若设备上装过其他签名的同包名版本，请先备份所需数据，再卸载旧版并安装正式版。

## HarmonyOS ARM64

这是使用 Qt OHOS 平台插件、ArkTS 入口和系统多媒体后端的原生 HAP。构建主机为 Linux x64，使用 Qt 6.12.1 主机包、HarmonyOS 6.1.1 命令行工具、JDK 21、Ninja、Meson、pkg-config、Python 3、curl、tar 和 xz。主机 Qt 必须提供 `harmonydeployqt`、`moc`、`qsb`。无桌面环境的 Ubuntu 24.04 也要安装 `libegl1 libgl1 libxkbcommon0 libfontconfig1 libdbus-1-3`，才能运行着色器工具。根据本机安装位置调整前两行路径。

```bash
export QT_HOST_PATH="$HOME/Qt/6.12.1/gcc_64"
export DEVECO_TOOLS="$HOME/command-line-tools"
export OHOS_SDK_ROOT="$DEVECO_TOOLS/sdk/default/openharmony"
export QT_OHOS="$PWD/build-harmony-qt/Qt"
export CMAKE_BUILD_PARALLEL_LEVEL=4
"$QT_HOST_PATH/bin/qsb" --version
bash ci/qt-harmony.sh
bash ci/build-harmony.sh
python3 tests/mobile.py build-harmony/K-on-arm64-unsigned.hap
```

第一个脚本按 SHA-256 校验源归档，构建 OpenSSL、Qt、Svg、ShaderTools、多媒体和必要的字体依赖。已有对应目标 Qt 时可跳过，调整 `QT_OHOS`。第二个脚本调用 `harmonydeployqt`、`ohpm` 和 `hvigorw`，生成 `build-harmony/K-on-arm64-unsigned.hap`。首次构建需要下载依赖。CI 通过 SDL 项目提供的镜像下载命令行工具并核对校验值。本机构建可使用自己的 DevEco 命令行工具。目标手机、平板或二合一设备需与生成包标注的 API 版本兼容。

Actions 只缓存鸿蒙的目标 Qt、编译依赖和许可归档。Qt 或 SDK 版本、依赖构建脚本、许可收集脚本和项目许可声明的变化会使缓存失效。每次运行都重新构建并检查轻音 HAP。缓存中没有设备签名、SDK、应用成品或用户配置。

## 制品核验与设备测试

`tests/mobile.py` 对实际发布包检查 ZIP 完整性、应用标识、入口、ELF 架构、多媒体插件和合并后的权限清单。AndroidX 自用的签名保护权限允许存在。移动版要求网络权限。安卓后台播放还使用 `FOREGROUND_SERVICE` 和 `FOREGROUND_SERVICE_MEDIA_PLAYBACK`，包检查会验证媒体播放服务与官网登录窗口均未导出。文件通过系统选择器授权，不申请广泛的存储、麦克风或相机权限。按工作流先运行 `ci/notices.py` 生成对应 Qt 的声明，再用 `ci/mobile-notices.py` 追加 OpenSSL、QuickJS-NG、证书来源和实际打包的服务依赖许可。签名、商店发布和真机测试独立完成，签名材料始终留在发布方控制的环境中。

手工检查本地播放时，用系统文件选择器选择自制静音 WAV，检查进度，从“更多 → 选择本地歌词…”选择自写 LRC，点底部曲名打开歌词，暂停并点另一行核对定位，再旋转屏幕、打开队列和逐级返回。验证暂停状态、选中曲目和位置保持一致。使用真实账号时只在本人设备和官方页面完成授权，不要将验证材料或完整地址放入日志、截图、工单或仓库。
