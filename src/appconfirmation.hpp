#pragma once

#include <QCoreApplication>
#include <QRegularExpression>
#include <QUrlQuery>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

// Only dispatch the platform's own, short-lived approval URL to its app.
// In particular, no URL from a source script, a playlist or a browser is used.
struct AppConfirmation {
    QString package;
    QUrl url;
    static QString clientPackage(const QString &provider) {
        if(provider=="kg") return "com.kugou.android.lite";
        if(provider=="kugou") return "com.kugou.android";
        if(provider=="bd") return "cn.wenyu.bodian";
        if(provider=="wy") return "com.netease.cloudmusic";
        if(provider=="tx") return "com.tencent.qqmusic";
        if(provider=="bili") return "tv.danmaku.bili";
        if(provider=="mg") return "cmccwm.mobilemusic";
        if(provider=="kw") return "cn.kuwo.player";
        return {};
    }
    // Launch the normal front door without sending an approval URL or user input.
    static bool launchClient(const QString &provider) {
#ifdef Q_OS_ANDROID
        const auto pkg=clientPackage(provider);
        if(pkg.isEmpty() || !QNativeInterface::QAndroidApplication::isActivityContext()) return false;
        const auto context=QNativeInterface::QAndroidApplication::context();
        const auto target=QJniObject::fromString(pkg);
        return QJniObject::callStaticMethod<jboolean>("org/qingyin/player/PlatformLogin","launchClient",
            "(Landroid/content/Context;Ljava/lang/String;)Z",context.object(),target.object());
#else
        Q_UNUSED(provider);
        return false;
#endif
    }
    static AppConfirmation parse(const QString &provider,const QString &text) {
        const QUrl url(text,QUrl::StrictMode);
        if(text.size()>2048 || !url.isValid() || url.scheme()!="https" || url.hasFragment() ||
           url.authority().contains('@') || url.port()!=-1) return {};
        const auto host=url.host(),path=url.path();
        const QUrlQuery query(url);
        auto key=[&](const QString &name) {
            static const QRegularExpression token(R"(^[a-zA-Z0-9._~+/=-]{4,512}$)");
            const auto values=query.allQueryItemValues(name,QUrl::FullyDecoded);
            return values.size()==1 && token.match(values.first()).hasMatch();
        };
        const auto count=query.queryItems().size();
        if(provider=="bd" && host=="bodian-oia.kuwo.cn" && path=="/bodian/download.html" &&
           count==3 && query.queryItemValue("pageName")=="login_pc" && query.queryItemValue("pt")=="3" && key("id")) {
            // The same app route used by the official Bodian download page.
            QUrl deep("bodian.kuwo.cn://play");
            deep.setQuery(query);
            return {clientPackage(provider),deep};
        }
        if(provider=="wy" && host=="music.163.com" && path=="/login" && count==1 && key("codekey"))
            return {clientPackage(provider),url};
        if((provider=="kg" || provider=="kugou") && host=="h5.kugou.com" &&
           path=="/apps/loginQRCode/html/index.html" && count==1 && key("qrcode"))
            return {clientPackage(provider),url};
        if(provider=="bili" && key("qrcode_key") &&
           ((host=="passport.bilibili.com" && path=="/h5-app/passport/login/scan") ||
            (host=="account.bilibili.com" && path=="/h5/account-h5/auth/scan-web"))) {
            for(const auto &pair:query.queryItems()) {
                if(pair.first=="callback") continue;
                if(pair.first!="qrcode_key" && pair.first!="navhide" && pair.first!="from") return {};
            }
            auto clean=url;
            auto limited=query;
            limited.removeAllQueryItems("callback");
            clean.setQuery(limited);
            return {clientPackage(provider),clean};
        }
        return {};
    }
    bool open() const {
#ifdef Q_OS_ANDROID
        if(package.isEmpty() || !url.isValid() || !QNativeInterface::QAndroidApplication::isActivityContext()) return false;
        const auto context=QNativeInterface::QAndroidApplication::context();
        const auto target=QJniObject::fromString(package);
        const auto uri=QJniObject::fromString(url.toString(QUrl::FullyEncoded));
        return QJniObject::callStaticMethod<jboolean>("org/qingyin/player/PlatformLogin","confirmInApp",
            "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Z",
            context.object(),target.object(),uri.object());
#else
        return false;
#endif
    }
};
