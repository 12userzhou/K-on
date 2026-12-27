#include "bridge.hpp"
#include "widgets.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QTimer>

Bridge::Bridge(QObject *parent) : QObject(parent) {
    QDir bin(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
    // Never search the current directory for a runtime that handles credentials.
    nodeProgram=bin.filePath("node.exe");
    const auto programFiles=qEnvironmentVariable("ProgramFiles");
    if(!QFileInfo(nodeProgram).isFile() && !programFiles.isEmpty() && QDir::isAbsolutePath(programFiles))
        nodeProgram=QDir(programFiles).filePath("nodejs/node.exe");
#else
    nodeProgram=QStringLiteral("/usr/bin/node");
#endif
    for (const auto &rel : {"../share/qingyin/service/worker.cjs","service/worker.cjs"}) {
        QFileInfo info(bin.filePath(rel));
        if (info.isFile()) {workerPath = info.canonicalFilePath(); break;}
    }
}

Bridge::~Bridge() {
    for(auto *p:findChildren<QProcess *>(Qt::FindDirectChildrenOnly)) {
        p->disconnect(this);
        if(p->state()!=QProcess::NotRunning) {
            if(p->property("web").toBool()) {
                p->closeWriteChannel();
                if(p->waitForFinished(900)) continue;
            }
            p->kill();
            p->waitForFinished(1000);
        }
    }
}

QString Bridge::errorText(const Obj &r, const QString &p) {
    const auto c = r["code"].toString();
    if (c == "region-restricted") return p=="bd" ? "波点音乐播放需要中国大陆网络，已停止播放。" : "这首歌在当前地区不可播放。";
    if (c == "auth-required") return "需要登录，或当前登录已失效。请重新登录。";
    if (c == "web-failed") return "网页登录组件未能启动或意外退出。可使用其他登录方式。";
    if (c == "cancelled") return "已取消网页登录。";
    if (c == "phone-invalid") return "请输入 11 位中国大陆手机号。";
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
    return "音源组件无法运行，请检查 Node.js 24 以上版本和项目依赖。";
}

void Bridge::abort(QProcess *&p) {
    if (!p) return;
    p->setProperty("done",true);
    if (p->state()==QProcess::NotRunning) p->deleteLater();
    else if(p->property("web").toBool()) {
        p->closeWriteChannel();
        QTimer::singleShot(1400,p,[job=p]{if(job->state()!=QProcess::NotRunning) job->kill();});
    } else p->kill();
    p=nullptr;
}

QProcess *Bridge::request(Obj q, Reply callback) {
    auto *p = new QProcess(this);
    const bool web=q["op"]=="web-login";
    p->setProperty("web",web);
    p->setProgram(web ? QCoreApplication::applicationDirPath()+"/qingyin-login" : nodeProgram);
    p->setArguments(web?QStringList{q["provider"].toString(),q["loginMethod"].toString("web")}:QStringList{workerPath});
    p->setWorkingDirectory(QFileInfo(workerPath).absolutePath());
    auto env=QProcessEnvironment::systemEnvironment();
    for (const auto &s : {"NODE_OPTIONS","NODE_PATH","NODE_DEBUG","NODE_DEBUG_NATIVE","NODE_TLS_REJECT_UNAUTHORIZED",
                         "NODE_V8_COVERAGE","SSLKEYLOGFILE","QINGYIN_SPOTIFY_CLIENT_ID"}) env.remove(s);
    p->setProcessEnvironment(env);
    p->setStandardErrorFile(QProcess::nullDevice());
    auto complete=[p, callback](Obj object) {
        if (p->property("done").toBool()) return;
        p->setProperty("done",true);
        if (p->state()==QProcess::NotRunning) p->deleteLater();
        else if (!object.contains("ok")) p->kill();
        callback(object);
    };
    auto read=[p,callback,complete]() {
        if (p->property("done").toBool()) return;
        if (p->bytesAvailable()>4*1024*1024) {complete({{"code","invalid"}});return;}
        while (!p->property("done").toBool() && p->canReadLine()) {
            Obj data=QJsonDocument::fromJson(p->readLine()).object();
            if (data.contains("event")) callback(data);
            else if (data.contains("ok")) {complete(data);return;}
        }
    };
    connect(p,&QProcess::readyReadStandardOutput,this,read);
    const QString failure=web?"web-failed":"internal";
    connect(p,&QProcess::finished,this,[p,read,complete,failure](int,QProcess::ExitStatus){
        p->deleteLater();
        read(); complete({{"code",failure}});
    });
    connect(p,&QProcess::errorOccurred,this,[p,complete,failure](auto error){
        if(error==QProcess::FailedToStart) {p->deleteLater();complete({{"code",failure}});}
    });
    auto *timer = new QTimer(p);
    timer->setSingleShot(true);
    connect(timer,&QTimer::timeout,this,[complete]{complete({{"code","timeout"}});});
    timer->start(q["op"]=="spotify-login"?330000:web?310000:q["op"]=="login" && q["loginMethod"]!="sms"?195000:35000);
    // Defer startup so failure can't race the caller assigning its job handle.
    QTimer::singleShot(0,p,[p,q,complete,web]{
        if (p->property("done").toBool()) return;
        if (p->arguments().first().isEmpty()) {complete({{"code","internal"}});return;}
        p->start();
        if(!web) {
            p->write(QJsonDocument(q).toJson(QJsonDocument::Compact));
            p->closeWriteChannel();
        }
    });
    return p;
}

#ifdef QINGYIN_KEYRING
void Bridge::keyring(QString action, QString provider, const Obj &auth, Reply callback) {
    auto p = new QProcess(this);
    QStringList args{action};
    if (action=="store") args << "--label=轻音 · " + nameOf(provider);
    args << "application" << "local.qingyin.player" << "provider" << provider;
    p->setStandardErrorFile(QProcess::nullDevice());
    auto complete=[p,callback](bool ok) {
        if(p->property("finished").toBool()) return;
        p->setProperty("finished",true);
        const auto result=QJsonDocument::fromJson(p->readAllStandardOutput()).object();
        p->deleteLater();
        callback({{"ok",ok},{"auth",result}});
    };
    connect(p,&QProcess::finished,this,[complete](int code,QProcess::ExitStatus status){complete(!code && status==QProcess::NormalExit);});
    connect(p,&QProcess::errorOccurred,this,[complete](auto e){if(e==QProcess::FailedToStart) complete(false);});
    QTimer::singleShot(30000,p,[p]{if(p->state()!=QProcess::NotRunning) p->kill();});
    p->start(keyringProgram,args);
    if (action=="store") p->write(QJsonDocument(auth).toJson(QJsonDocument::Compact));
    p->closeWriteChannel();
}
#endif
