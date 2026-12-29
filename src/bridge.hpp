#pragma once
#include <QJsonObject>
using Obj = QJsonObject;
class QProcess;
#ifdef QINGYIN_EMBEDDED
class RequestJob;
#else
using RequestJob=QProcess;
#endif
#ifndef QINGYIN_LOCAL_ONLY
#include <QProcess>
#include <functional>

using Reply = std::function<void(const Obj &)>;
class Bridge final : public QObject {
public:
    explicit Bridge(QObject *parent);
    ~Bridge() override;
    RequestJob *request(Obj request, Reply reply);
    void abort(RequestJob *&process);
#ifdef QINGYIN_KEYRING
    void keyring(QString action, QString provider, const Obj &auth, Reply reply);
#endif
    QString worker() const {return workerPath;}
    static QString errorText(const Obj &obj, const QString &provider);
private:
    friend class GuiTests;
    QString workerPath;
    QString nodeProgram;
#if defined(QINGYIN_KEYRING) && !defined(Q_OS_ANDROID) && !defined(Q_OS_HARMONY) && !defined(Q_OS_WIN)
    QString keyringProgram=QStringLiteral("/usr/bin/secret-tool");
#endif
};
#endif
