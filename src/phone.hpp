#pragma once
#include "bridge.hpp"
#include <QDir>
#include <memory>
#include <functional>
#include <QHostAddress>
#include <QNetworkReply>
#include <QPointer>
#include <QTcpServer>
#include <QTimer>

namespace Phone {
constexpr qint64 MiB=1024*1024;
QByteArray encode(QString quality,int mode,int limit);
bool valid(const Obj &data);
bool local(const QHostAddress &address);
QList<QHostAddress> interfaces(const QHostAddress &peer={});
Obj decode(const QByteArray &bytes);
class Share final: public QObject {
    QTcpServer server;
    QTimer expiry;
    QPointer<QTcpSocket> client;
public:
    explicit Share(QObject *parent);
    bool listen(const QHostAddress &address);
    void close();
    std::function<void(QString)> requested;
    bool approve(QByteArray data);
    std::function<void()> expired;
};
void clearLegacyCache();
QString audioType(QByteArrayView header);
class Transfer final: public QObject {
    class State;
    std::unique_ptr<State> state;
public:
    explicit Transfer(QObject *parent);
    Transfer(QObject *parent,std::unique_ptr<QNetworkAccessManager> network);
    ~Transfer() override;
    std::function<void(qint64,qint64)> progress;
    void fetch(QUrl url,QString path,qint64 limit,std::function<void(QString)> done,QString pin);
};
}
