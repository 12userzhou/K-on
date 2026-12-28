# 轻音 Qingyin

轻音是一个使用 Qt 6 Widgets 和 Multimedia 的音乐播放器。在 Linux 和 Windows 上，可以按渠道搜索歌曲、打开个人歌单或收藏夹、管理 LX Music 音源。Android 和 HarmonyOS 提供触屏版的本地播放、队列和歌词。桌面网络请求由短时 Node.js 进程处理。

**[下载最新正式版](https://github.com/12userzhou/qingyin/releases/latest)**。Android 9 及以上设备请在发布页选择已签名的 `.apk`。大多数手机和平板选 ARM64，64 位 x86 系统或模拟器选 x86_64，32 位 x86 系统选 x86。打开一个匹配的 APK 即可安装。Actions 里的 `unsigned` 构建包只供开发和签名使用。各版本的校验值见发布页的 `SHA256SUMS`。

| 版本 | 可用功能 | 运行条件 |
| --- | --- | --- |
| Linux 桌面 | 在线曲库、原生登录、LX Music、独立 Spotify 登录、本地播放和歌词 | 可选 WebEngine 官网窗口、Secret Service、MPRIS |
| Windows x64 桌面 | 在线曲库、原生登录、LX Music、独立 Spotify 登录、本地播放和歌词 | 需要 Node.js 24+。没有内嵌官网窗口、密钥环或 MPRIS |
| Android ARM64、x86_64、x86 | 系统文件选择器、本地音频、队列、歌词和横竖屏 | Android 9 起，使用系统文档授权。正式版 APK 已签名 |
| HarmonyOS ARM64 | 系统文件选择器、本地音频、队列和歌词 | 原生 HAP，需兼容 SDK 的设备和签名。尚待真机验收 |

移动版与桌面纯本地版均不包含 Node.js、账号、在线搜索、在线歌词和 LX 脚本。跨平台构建命令和制品说明见[构建指南](docs/BUILDING.md)。

## 开始使用

1. 桌面版运行 `qingyin` 或 `bin/qingyin.exe`。在左上角选择平台，右上角点“登录”。多数平台可以未登录搜索。选中 **LX Music** 后，右上角变为 **添加 LX Music 音源**。Spotify 的入口在“更多”菜单。
2. 酷狗两版初次默认显示“手机号登录”。输入已绑定的中国大陆手机号，点“获取验证码”，填入短信验证码后点“登录”。验证码可以有前导零。发送后倒计时 60 秒。若同一手机号关联多个账号，请选择目标酷狗 ID；平台没返回账号列表时可以直接填 ID。需要额外验证时请在官方客户端完成。
3. 酷狗的“QQ 登录”需要用手机 QQ 扫码并确认。“扫码登录”使用酷狗 App。概念版 App 可以扫标准版登录码。轻音分别保存两版会话，是否共享歌单与会员权益由平台决定。
4. 装有官网组件的 Linux 版可在哔哩哔哩选择手机号、QQ 或微信。进入官网临时窗口，完成验证，核对账号后点右上角“授权轻音使用本次登录”。QQ 授权页可选账号密码，页面功能和安全验证以平台实际展示为准。官网可能会为未注册手机号创建账号。若官网改版没有定位到目标面板，请在页面中手动选择。
5. 成功登录后打开歌单，双击曲目或点左侧播放图标。右侧加号会把歌曲加入队列。接近列表底部会自动加载下一页，出错时才显示重试按钮。曲目右键菜单也能播放、加入或移出队列。
6. 要播放本地音乐，可将文件从文件管理器拖进轻音、按 Ctrl+O 选择文件，或运行 `qingyin "/路径/音频.flac"`。菜单里的“用文件管理器打开音乐文件夹”使用系统默认文件管理器。文件选择框由桌面门户或 Qt 提供，具体外观取决于桌面环境。无需把本地音频上传到服务端。
7. 在移动版点“选择音频”，可一次选择多个文件。轻触一行即可播放。右侧的加号将歌曲加入队列，队列中的叉号移除该曲目。格式和定位能力取决于系统及多媒体后端。

## 歌词

播放或暂停时点底部歌名、歌手或图标，或按 **Ctrl+I**，即可打开歌词页。再次点击、点“返回”或按 Esc 可回到之前的页面。队列、选中行和播放状态会保留。时间轴、暂停和上下首按钮在歌词页也可使用。

- 本地文件优先加载旁边的同名 `.lrc` 或 `.LRC`。对于 Android 系统文档，请点“打开歌词…”单独授权选择歌词文件。也可手动选择 UTF-8 的 LRC 或纯文本，最大 256 KiB。手选歌词仅用于当前曲目，按 F5 重新加载默认歌词。
- LRC 支持多时间标签、偏移量和同一时间的多行文本。当前行自动高亮并滚动。点带时间的行可定位，纯文本可以手动滚动。
- 打开桌面在线曲目的歌词页才会按曲目标识向对应平台匿名请求歌词，不附带账号、本机设备标识或音源脚本。关闭页面、切歌或手动打开文件会取消未完成的查询。哔哩哔哩及无可用歌词的曲目可手动打开本地歌词。

## 平台能力

| 平台 | 登录入口 | 曲库和播放 | 已知限制 |
| --- | --- | --- | --- |
| 酷狗概念版、酷狗音乐 | 手机验证码、手机 QQ 授权、酷狗 App 扫码 | 个人歌单、按账号权益请求播放 | 手机 QQ 仍需扫码，两版会话独立 |
| 波点音乐 | 波点 App 扫码 | 个人歌单、按账号权益请求播放 | 播放需要中国大陆网络，未接入短信及 QQ |
| 哔哩哔哩音乐 | App 扫码、官网短信、QQ、微信 | 收藏夹、音乐区搜索、BV 和 AU 链接、音频播放 | 关键词搜索可能要求验证，可输入 BV 或 AU 号 |
| QQ 音乐 | 手机 QQ、微信、QQ 音乐 App 扫码，官网 QQ 账密 | 个人歌单、按账号权益请求播放 | 官网窗口里选择“账密登录” |
| 网易云音乐 | App 扫码、手机验证码、官网 QQ 或微信 | 个人歌单、按账号权益请求播放 | 需本人阅读并同意官网协议，可能要求安全验证 |
| 咪咕音乐 | 官网短信、密码、SIM 登录 | 搜索、实验性账号同步和播放、独立官网 | 账号同步依赖官网提供有效会话，未用真实账号确认 |
| 酷我音乐 | 独立官网窗口 | 搜索、公开歌单链接、LX 自定义音源 | 个人歌单和会员播放仅在官网使用，不同步到主播放器 |
| LX Music | 添加 LX Music 音源 | 在已启用音源支持的公开曲库中搜索并播放 | 不附带音源，不读取平台账号或个人歌单 |

可以把形如 `https://www.kuwo.cn/playlist_detail/数字ID` 的公开链接粘到酷我搜索框。表中的官网授权与同步需要 Linux 的 `qingyin-login`。内嵌官网窗口和系统浏览器不共享登录状态。酷我、咪咕的独立官网窗口可以在“更多”里打开，关闭后结束该窗口的会话。未启用 WebEngine 时，可在系统浏览器使用官网，浏览器登录不会同步回轻音。

这些平台的接口会变化。请只使用本人获授权的账号和音源。轻音不会提供会员权益，也不解密受保护音频。音质选项作用于下次播放，受账号、地区、格式和曲目可用性影响。网站、商标与内容属于各自权利人。

## 登录和隐私

- 默认只在内存里保留当前登录。Linux 版勾选“记住登录”或从账号菜单选择“记在系统密钥环”时，轻音通过 `secret-tool` 使用 Secret Service。不可用时回到临时登录。退出当前账号会请求清除相应条目。系统密钥环的属性为 `application=local.qingyin.player` 和 `provider=<平台 ID>`。
- 手机号和验证码通过进程管道传给相应平台的登录流程，不写入配置或命令行。密码请只在核对域名后的官方页面输入。轻音不读取其他浏览器或音乐客户端的账号数据。
- 官网登录组件使用临时内存配置。本人确认后，只传递该平台允许的会话字段，再由平台接口核实。登录窗口限时五分钟，切换方式或关闭会取消。独立官网使用窗口不回传账号，不受登录窗口的五分钟限制。
- Linux 默认设置位于 `~/.config/qingyin/qingyin.conf`，Windows 使用当前用户的 Qt 设置。设置包含平台偏好、随机设备标识、登录方式、音量、窗口尺寸和音源索引等。修改 XDG 目录会改变 Linux 存储位置。MPRIS 会在当前桌面会话公开正在播放的标题、歌手等元数据，不公布播放地址。
- 反馈问题时请移除手机号、验证码、二维码、Cookie、令牌、完整播放地址和含有私密参数的音源链接。不要上传账号设置或本地音源目录。

## Spotify 登录

1. 在桌面版打开 **更多 → Spotify 登录…**，也可单独运行 `qingyin-spotify`。点击“开发者面板”，在你有权使用的 Spotify 应用中登记重定向地址 `http://127.0.0.1/callback`，不写端口。系统每次授权会临时分配一个可用端口。
2. 填写该应用的 32 位 **Client ID**，或在启动前设置 `QINGYIN_SPOTIFY_CLIENT_ID`。请勿填写 Client Secret。请确认账号有权访问该应用。
3. 点“在浏览器中授权”，在 Spotify 官网确认后返回独立窗口查看账号名称。可随时取消。五分钟内未确认会超时。授权失败时检查应用的回调地址、开发模式和账号权限。

登录使用授权码和 PKCE，临时回调仅监听 IPv4 回环地址。进程校验授权状态后查询当前用户，不申请额外的私有权限。独立窗口只显示名称，最长一小时，退出或关闭即清除。不会保存访问或刷新令牌，也不会把 Spotify 的身份或音频接入其他平台的播放队列。歌单和播放请使用 Spotify 官方服务。浏览器自身的登录状态由浏览器和 Spotify 管理。

官方说明见 [PKCE](https://developer.spotify.com/documentation/web-api/tutorials/code-pkce-flow)、[重定向地址](https://developer.spotify.com/documentation/web-api/concepts/redirect_uri)和[用户资料](https://developer.spotify.com/documentation/web-api/reference/get-current-users-profile)。

## LX Music 音源

1. 左上角选 **LX Music**，点 **添加 LX Music 音源**，也可从“更多 → LX Music 音源…”进入。
2. 选“导入 .js…”或粘贴公网 HTTPS 直链并点“从链接导入”。只接受不超过 1 MiB 的 UTF-8 桌面版 JavaScript。下载只走 HTTPS 默认端口，最多跟随三次重定向。导入会检查脚本能力，不会自动启用。
3. 可添加多份音源。选中一份，核对支持的曲库、音质与摘要后点“使用所选音源”。相同内容只保留一份。回到主界面，在右侧选择曲库后搜索。搜索词只发往对应曲库，脚本仅在请求播放时获取所需的曲目信息。
4. 新用户从 LX Music 渠道导入时默认仅在该渠道生效。要在其他受支持的平台使用同一音源，勾选“在音源支持的其他平台也使用它播放”并确认。既有选择保持原来的适用范围。改选音源下次播放生效。选“平台默认”停用音源。删除只移除轻音保存的副本。

链接不会写入配置。脚本副本保存在 Qt 应用数据目录的 `sources/` 下，Linux 默认为 `~/.local/share/qingyin/qingyin/sources/`。脚本自身可能带私密参数，请像保护个人配置一样保护它。播放前会核对 SHA-256，文件丢失或被改动时请重新导入。

LX Music 渠道查询公开曲库时不附带账号或原平台的设备标识。每个曲库单独使用一个临时随机标识，翻页时保持一致，退出轻音后清除。音源脚本不会收到这些标识。

- 兼容 [LX Music 桌面版自定义源](https://lxmusic.toside.cn/desktop/custom-source) 的 `inited`、`request` 和 `musicUrl`，平台键为 `kg`（酷狗两版）、`kw`、`tx`、`wy`、`mg`，支持 `128k`、`320k`、`flac`、`flac24bit`。只对脚本声明支持的平台生效。
- 导入时断开脚本网络能力。运行时脚本在独立 QuickJS WASM 上下文中读取歌曲标识、标题、专辑、歌手和目标音质。它可以向公网 HTTPS 服务发送这些信息。轻音不向脚本提供账号、设备标识、Node.js 或文件系统。只启用可信脚本。
- 支持常用请求、文本表单、缓冲区、MD5、随机字节、zlib 和定时器。每次解析至多 8 个请求，单次响应上限 1 MiB，脚本堆上限 32 MiB。仅接受公网 HTTPS 音频地址。需要 HTTP、登录凭据、完整 Node.js、其他加密工具、歌词、封面或自动更新的脚本可能无法使用。

## 快捷键和桌面集成

| 操作 | 快捷键 |
| --- | --- |
| 选择音频 / 搜索 / 显示或隐藏队列 | Ctrl+O / Ctrl+F / Ctrl+L |
| 打开或关闭歌词 / 重新加载歌词 | Ctrl+I / 歌词页按 F5 |
| 播放或暂停 / 上一首或下一首 | 空格 / Ctrl+← 或 Ctrl+→ |
| 返回 / 刷新 | Alt+← 或 Esc / F5 |
| 打开或播放选中行 / 入队 / 移出队列 | Enter / + / Delete |

Linux 在会话 D-Bus 上提供 `org.mpris.MediaPlayer2.qingyin`，其他实例追加 `.instance<PID>`。支持播放、暂停、停止、切歌、定位、循环、随机、音量、元数据及窗口控制。OpenUri 只接受可读的本地音频文件。例如 `playerctl --player=qingyin play-pause`。如窗口管理器没有绑定媒体键，可把媒体键绑定到对应的 playerctl 命令。

## Linux 构建和安装

需要 C++17、CMake 3.21 以上、Qt 6.6 以上的 Widgets、Multimedia、Svg、DBus 和测试用的 Test，以及系统路径 `/usr/bin/node` 的 Node.js 24 以上版本。可选 Qt WebEngineWidgets 负责官网窗口。Arch Linux 可使用 `qt6-base qt6-svg qt6-multimedia qt6-multimedia-ffmpeg qt6-webengine nodejs npm cmake ninja`，密钥环需要 `libsecret` 和可用的 Secret Service。Wayland 建议启用桌面提供的 xdg-desktop-portal 文件选择后端。

```bash
cd ~/Projects/qingyin
PATH=/usr/bin:/bin /usr/bin/npm --prefix service ci --ignore-scripts --no-fund --no-audit
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DCMAKE_INSTALL_PREFIX="$HOME/.local"
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
cmake --install build
```

首次构建或依赖变化时执行 npm 安装。可直接运行 `./build/qingyin`。安装后请确保 `~/.local/bin` 在桌面会话 PATH 中。精简构建使用独立构建目录并加 `-DQINGYIN_WEB_LOGIN=OFF`，仍支持原生登录、播放和外部浏览器入口，不提供内嵌官网登录。构建产物应保持 bin 和 share 的相对目录结构。

## 验证

默认测试使用临时 Qt 配置、模拟平台和生成的静音 WAV。MPRIS 测试需要 `dbus-run-session`、Python 的 `dbus` 与 `gi` 模块，安装 `playerctl` 后还会检查命令行控制。以下命令可单独执行。

```bash
/usr/bin/node --test tests/providers.test.cjs tests/spotify.test.cjs
/usr/bin/python3 tests/mpris.py build/qingyin
desktop-file-validate assets/qingyin.desktop
```

安装后运行 `/usr/bin/python3 tests/desktop.py "$HOME/.local"`。测试在独立的 D-Bus 会话里用 GIO 启动安装目录中的桌面入口，检查图标、带空格的中文文件名、播放状态和退出。测试自行生成静音 WAV。若使用临时安装目录，请将路径替换为对应前缀。

下面的可选检查会访问平台，测试公开目录、生成二维码或关闭未登录的临时官网窗口，不发送短信、不读取个人歌单、不请求音乐流。

```bash
/usr/bin/node tests/live.cjs
/usr/bin/node tests/live.cjs kg/qq kugou/qq tx/wx kw-list kw-tracks kw-next
/usr/bin/python3 tests/helper-lifecycle.py build/qingyin-login
```

本项目使用 GNU AGPL v3，详见 [LICENSE](LICENSE) 和 [第三方许可说明](THIRD_PARTY.md)。
