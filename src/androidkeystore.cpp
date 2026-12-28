#include "bridge.hpp"
#include <QCoreApplication>
#include <QJniArray>
#include <QJniObject>
#include <QJsonDocument>
#include <QThread>
#include <memory>

namespace {
// Account storage is kept separate from the JavaScript runtime and WebView.
// Only an accepted music platform login may be passed to Android Keystore.
Obj accessLogin(const QString &action,const QString &provider,const Obj &auth) {
    const auto context=QNativeInterface::QAndroidApplication::context();
    if(!context.isValid()) return {};
    QByteArray bytes;
    if(action=="store") {
        if(auth["session"].toObject().isEmpty()) return {};
        const Obj account{{"session",auth["session"]},{"name",auth["name"]}};
        bytes=QJsonDocument(account).toJson(QJsonDocument::Compact);
        if(bytes.size()>128*1024) return {};
    }
    const auto method=QJniObject::fromString(action);
    const auto id=QJniObject::fromString(provider);
    const QJniArray<jbyte> input(bytes);
    bytes.fill(0);
    const auto response=QJniObject::callStaticObjectMethod(
        "org/qingyin/player/LoginStorage","access",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;[B)[B",
        context.object(),method.object<jstring>(),id.object<jstring>(),input.arrayObject());
    if(!response.isValid()) return {};
    if(action!="lookup") return {{"ok",true}};
    bytes=QJniArray<jbyte>(response).toContainer();
    const auto account=QJsonDocument::fromJson(bytes).object();
    bytes.fill(0);
    if(account["session"].toObject().isEmpty()) return {};
    return {{"ok",true},{"auth",account}};
}
}

void Bridge::keyring(QString action,QString provider,const Obj &auth,Reply reply) {
    // Keystore work may block on device hardware. Keep both UI threads free.
    const auto result=std::make_shared<Obj>();
    auto *job=QThread::create([action,provider,auth,result]{
        *result=accessLogin(action,provider,auth);
        if(action!="clear" && !(*result)["ok"].toBool())
            accessLogin("clear",provider,{});
    });
    job->setParent(this);
    connect(job,&QThread::finished,this,[reply,result]{reply(*result);},Qt::QueuedConnection);
    connect(job,&QThread::finished,job,&QObject::deleteLater);
    job->start();
}
