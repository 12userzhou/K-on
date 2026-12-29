#include "bridge.hpp"
#include "widgets.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QTimer>
#include <QThread>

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
    for(auto *thread:findChildren<QThread *>(Qt::FindDirectChildrenOnly)) thread->wait();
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

#if defined(QINGYIN_KEYRING) && !defined(Q_OS_WIN)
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
