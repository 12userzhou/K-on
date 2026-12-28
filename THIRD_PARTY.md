# K-on 第三方组件说明

K-on 使用 GNU Affero General Public License 第 3 版。项目的 LICENSE 是该许可全文。下表记录直接依赖，完整版本和间接依赖以 `service/package-lock.json` 和 `mobile/package-lock.json` 为准。安装时保留各包随附的许可、版权声明及说明文件。

| 依赖 | 版本 | 许可 | 用途 |
| --- | --- | --- | --- |
| [KuGouMusicApi](https://github.com/MakcRe/KuGouMusicApi/tree/v1.6.3) | 1.6.3 | MIT | 酷狗两版账号、目录与播放请求 |
| [bodian-music-api](https://github.com/Mintcolour/bodian-music-api) | 0.1.2 | AGPL-3.0 | 波点音乐 |
| [qqmusic-api-enhanced](https://www.npmjs.com/package/qqmusic-api-enhanced) | 1.0.11 | MIT AND Apache-2.0 | QQ 音乐 |
| [migu-api-enhanced](https://github.com/Domdkw/migu-api-enhanced) | 2.28.3 | MIT | 咪咕音乐 |
| [qrcode](https://www.npmjs.com/package/qrcode) | 1.5.4 | MIT | 登录二维码 |
| [json5](https://github.com/json5/json5) | 2.2.3 | MIT | 解析目录响应 |
| [ipaddr.js](https://github.com/whitequark/ipaddr.js) | 2.5.0 | MIT | 检查音源网络目标 |
| [quickjs-emscripten-core](https://github.com/justjake/quickjs-emscripten) | 0.32.0 | MIT | 脚本宿主 |
| [@jitl/quickjs-wasmfile-release-sync](https://github.com/justjake/quickjs-emscripten) | 0.32.0 | MIT | QuickJS WASM 运行时 |
| [QuickJS-NG](https://github.com/quickjs-ng/quickjs/tree/v0.19.0) | 0.19.0 | MIT | 移动端 JavaScript 运行时 |
| [OpenSSL](https://github.com/openssl/openssl/tree/openssl-3.5.10) | 3.5.10 | Apache-2.0 | 移动端 TLS |
| [buffer](https://github.com/feross/buffer) | 6.0.3 | MIT | 移动端字节缓冲区 |
| [core-js-pure](https://github.com/zloirock/core-js) | 3.46.0 | MIT | 移动端 URL 解析 |
| [esbuild](https://github.com/evanw/esbuild) | 0.28.2 | MIT | 仅构建时打包 |

## 随包文件

- 酷狗依赖由本地归档 `service/vendor/KuGouMusicApi-v1.6.3.tgz` 提供，版权属 MakcRe。运行时的设备字段适配和 HTTPS 策略位于 K-on 自己的 providers.cjs。
- 更多来源见 `bodian-music-api/NOTICE`。该包由 Mintcolour/folia-major 的代码提取而来，保留上游 AGPL-3.0 许可与作者声明。
- QQ 音乐依赖的 `THIRD_PARTY_NOTICES.md` 和 `LICENSES/Apache-2.0.txt` 说明其包含的 LX Music 桌面版代码。K-on 的脚本适配参考 [LX Music 桌面版文档](https://lxmusic.toside.cn/desktop/custom-source)，不附带第三方播放音源。
- 安装后各包的原始声明在 `share/qingyin/service/node_modules/<包名>/` 下，文件为 LICENSE、NOTICE、LICENSES 或 README 的 License 小节。agent-base、https-proxy-agent 的声明位于 README.md，cookie-signature 位于 Readme.md。
- Linux 使用系统的 Qt、Qt WebEngine、Chromium、多媒体后端、Node.js 和桌面工具。请参照发行版所安装版本的版权和许可文件。
- Windows 包含 Qt 动态库、Qt 多媒体插件及配套 FFmpeg，随附 Node.js 时保留 `Node-LICENSE.txt`。MSVC 构建附带 Microsoft Visual C++ 可再发行运行库，适用 Microsoft 的许可条款。本地 MinGW 构建附带 GCC 运行库及 MinGW-w64 的声明。Spotify 登录使用 Node.js 标准库和官方授权端点，不包含 Spotify 播放 SDK。
- Android 的 APK 使用 Qt Android 运行库、AndroidX 和 Qt 多媒体插件。HarmonyOS 的 HAP 使用 Qt 的 ArkTS 模板、平台插件和系统多媒体后端。两种移动包仅含运行所需的脚本模块，使用系统 zlib。各移动版许可包内 `providers/packages.json` 记录实际打包依赖，`providers/` 附许可、版权和来源声明。QuickJS-NG、OpenSSL 来源与校验值见 `mobile/embedded.cmake`、`ci/android-tls.sh` 和 `ci/qt-harmony.sh`。缺少系统证书列表时使用构建用 Node.js 提供的 Mozilla 根证书列表（MPL 2.0）。
- `ci/notices.py` 从匹配版本的 Qt 源码和目标安装目录收集许可文本、第三方声明和组件清单。Windows 包内附 `Qt-notices.zip`，移动包另附相应的 notices 压缩包。Qt 源码和构建说明可从 [Qt 官方归档](https://download.qt.io/official_releases/qt/) 获取。FFmpeg 版本与源地址见对应 Qt Multimedia 清单。
- HarmonyOS 的 Qt 构建还使用 FreeType 2.15.0、Expat 2.11.0、Fontconfig 2.16.0 和 node-addon-api 8.9.2 的头文件。来源和校验值见 `ci/qt-harmony.sh`，许可与署名随构建记录提供。此软件的部分内容使用 FreeType 项目成果，版权归 The FreeType Project 作者所有。

使用的服务、名称、商标和内容属于各自的权利人。公开分发时请核对所有依赖的许可、对应源代码、可替换动态库、设备签名和平台条款。随包清单用于追溯组件，不能代替完整的再分发审核。
