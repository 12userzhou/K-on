#pragma once
#include <QJsonObject>
using Obj = QJsonObject;
#ifdef QINGYIN_LOCAL_ONLY
class QProcess;
#else
#include <QProcess>
#include <functional>

using Reply = std::function<void(const Obj &)>;
class Bridge final : public QObject {
public:
    explicit Bridge(QObject *parent);
    ~Bridge() override;
    QProcess *request(Obj request, Reply reply);
    void abort(QProcess *&process);
#ifdef QINGYIN_KEYRING
    void keyring(QString action, QString provider, const Obj &auth, Reply reply);
#endif
    QString worker() const {return workerPath;}
    static QString errorText(const Obj &obj, const QString &provider);
private:
    friend class GuiTests;
    QString workerPath;
    QString nodeProgram;
#ifdef QINGYIN_KEYRING
    QString keyringProgram=QStringLiteral("/usr/bin/secret-tool");
#endif
};
#endif
