#include "bridge.hpp"

QString Bridge::errorText(const Obj &r, const QString &p) {
    const auto c = r["code"].toString();
    if (c == "region-restricted") return p=="bd" ? "波点音乐播放需要中国大陆网络，已停止播放。" : "这首歌在当前地区不可播放。";
    if (c == "auth-required") return "需要登录，或当前登录已失效。请重新登录。";
    if (c == "playlist-input") return "请检查歌单分享链接或曲目格式。每次最多 2,000 首，文本限 512 KiB。";
    if (c == "web-failed") return "网页登录组件未能启动或意外退出。可使用其他登录方式。";
    if (c == "cancelled") return "已取消网页登录。";
    if (c == "phone-invalid") return "请输入 11 位中国大陆手机号。";
    if (c == "edition-mismatch") return "酷狗版本参数不一致，已停止登录。请重新选择渠道。";
    if (c == "sms-invalid") return "验证码不正确或已过期，请检查后重试。";
    if (c == "sms-failed") return "平台没有确认发送验证码。请稍后再试，或选其他登录方式。";
    if (c == "multi-account") return "这个手机号关联多个账号，请指定要登录的酷狗账号。";
    if (c == "sms-limit") return "今天的短信请求已达上限，请明天再试或选择其他登录方式。";
    if (c == "login-declined") return "已在手机上取消授权。可刷新二维码重新登录。";
    if (c == "web-expired") return "网页登录已超时，请重新打开登录窗口。";
    if (c == "rate-limited") return "请求过于频繁，请稍后再试。";
    if (c == "expired") return "二维码已过期，请刷新后扫码。";
    if (c == "verify") return "平台要求额外验证，请在手机官方应用里完成验证。";
    if (c == "preview") return "当前账号只能试听这首歌，请在手机上核对会员权益。";
    if (c == "not-playable") return "没有可播放的完整音频，可能受会员、版权或格式限制。可尝试降低音质。";
    if (c == "refused") return "平台暂未接受请求（" + r["number"].toString() + "），请稍后重试。";
    if (c == "timeout" || c=="network") return "连接平台失败，请检查网络后重试。";
    if (c == "invalid" || c == "invalid-response") return "平台返回的数据无法识别，可能需要更新接口。";
    if (c == "unavailable") return "内容暂时不可用，请检查账号或稍后再试。";
    if (c == "unsupported") return "此平台暂不支持这项操作。请使用平台官方服务。";
    if (c == "lx-invalid") return "音源初始化失败。请选择兼容的 LX Music 桌面版 JavaScript 音源。";
    if (c == "lx-unsupported") return "音源不支持这个平台或所选音质。请在「更多」中更换音源。";
    if (c == "lx-failed") return "音源未返回有效的音频地址。请检查音源是否可用。";
    if (c == "lx-network") return "音源请求失败。只允许访问公网 HTTPS 服务。";
    if (c == "spotify-denied") return "已取消 Spotify 授权。";
    if (c == "spotify-grant") return "Spotify 未接受授权。请核对 Client ID 和不带端口的回调地址。";
    if (c == "spotify-forbidden") return "访问受限，请在 Spotify 开发者面板检查应用权限、Premium 和用户列表。";
    if (c == "spotify-bind") return "无法接收授权，请检查本机是否允许临时监听回环地址。";
    if (c == "spotify-expired") return "Spotify 授权已超时，请重试。";
#ifdef QINGYIN_EMBEDDED
    return "内置曲库未能完成请求。请稍后重试或切换平台。";
#else
    return "音源组件无法运行，请检查 Node.js 24 以上版本和项目依赖。";
#endif
}
