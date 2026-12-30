#pragma once
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryFile>
#include <QPointer>
#include <QTimer>

// One playback session. The decoder can only request bytes from this stream.
// The local URL contains neither the upstream URL nor any account information.
class ReadAhead final : public QObject {
    QTcpServer server;
    QNetworkAccessManager network;
    QTemporaryFile spool;
    QTimer stalled;
    qint64 pendingCapacity=-1;
    QUrl origin;
    QByteArray route;
    QPointer<QTcpSocket> reader;
    QNetworkReply *reply=nullptr;
    qint64 capacity=0, head=0, tail=0, offset=0, end=-1, total=-1;
    bool headers=false, ranges=false, partial=false, complete=false;
    int retries=0;
    void acceptReader(QTcpSocket *socket);
    void fetch();
    void resume();
    void cancel();
    void fail();
    void pump();
public:
    explicit ReadAhead(QObject *parent);
    ~ReadAhead() override;
    QUrl open(const QUrl &url,qint64 bytes);
    void resizeBuffer(qint64 bytes);
    qint64 available() const {return tail-head;}
    QUrl direct() const {return origin;}
};
