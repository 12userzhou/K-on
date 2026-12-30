#include "readahead.hpp"
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>
#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace {
constexpr qint64 chunk=64*1024;
constexpr int maxHeader=16384;
}
ReadAhead::ReadAhead(QObject *parent):QObject(parent) {
    stalled.setSingleShot(true);
    stalled.setInterval(12000);
    connect(&stalled,&QTimer::timeout,this,&ReadAhead::resume);
    server.setProxy(QNetworkProxy::NoProxy);
    connect(&server,&QTcpServer::newConnection,this,[this]{
        while(auto *socket=server.nextPendingConnection()) {
            socket->setReadBufferSize(maxHeader);
            connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QTcpSocket::readyRead,this,[this,socket]{acceptReader(socket);});
            QTimer::singleShot(4000,socket,[socket]{
                if(!socket->property("accepted").toBool()) socket->abort();
            });
        }
    });
}
ReadAhead::~ReadAhead() {
    cancel();
    if(reader) reader->abort();
}
QUrl ReadAhead::open(const QUrl &url,qint64 bytes) {
    if(bytes<=0 || (url.scheme()!="https" && url.scheme()!="http") ||
       url.path().endsWith(".m3u8",Qt::CaseInsensitive) || url.path().endsWith(".mpd",Qt::CaseInsensitive)
       || !server.listen(QHostAddress::LocalHost) || !spool.open()) return {};
#ifdef Q_OS_UNIX
    // Keep only the open descriptor, even in the event of a crash.
    if(::unlink(QFile::encodeName(spool.fileName()).constData())!=0) return {};
    spool.setAutoRemove(false);
#endif
    origin=url;
    capacity=bytes;
    route="/"+QUuid::createUuid().toByteArray(QUuid::Id128);
    return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())+QString::fromLatin1(route));
}
void ReadAhead::cancel() {
    stalled.stop();
    if(!reply) return;
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
    reply=nullptr;
}
void ReadAhead::fail() {
    cancel();
    if(reader) {
        if(!headers) reader->write("HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        reader->disconnectFromHost();
        reader.clear();
    }
}
void ReadAhead::resizeBuffer(qint64 bytes) {
    // Discard prefetched data only when a range request can replace it.
    // For sequential streams drain existing data before applying a smaller cap.
    if(tail>head && !ranges) {pendingCapacity=bytes;return;}
    pendingCapacity=-1;
    if(tail>head) cancel();
    capacity=bytes;
    tail=head;
    spool.resize(0);
    if(reader && !reply && head!=total) fetch();
    else if(reader) pump();
}
void ReadAhead::acceptReader(QTcpSocket *socket) {
    if(socket->property("accepted").toBool()) {socket->abort();return;}
    const auto request=socket->peek(maxHeader);
    if(!request.endsWith("\r\n\r\n")) {
        if(request.size()>=maxHeader) socket->abort();
        return;
    }
    socket->readAll();
    const auto lines=request.split('\n');
    if(!lines.first().startsWith("GET "+route+" HTTP/1.")) {socket->abort();return;}
    qint64 start=0, last=-1;
    bool range=false;
    for(const auto &line:lines) {
        if(!line.toLower().startsWith("range:")) continue;
        static const QRegularExpression pattern("^range: *bytes=([0-9]{1,17})-([0-9]{0,17})$");
        const auto m=pattern.match(QString::fromLatin1(line.trimmed().toLower()));
        if(range || !m.hasMatch()) {socket->abort();return;}
        range=true;
        start=m.captured(1).toLongLong();
        if(!m.captured(2).isEmpty()) last=m.captured(2).toLongLong()+1;
    }
    if((last>=0 && last<=start) || (total>=0 && start>=total)) {
        socket->write("HTTP/1.1 416 Range Not Satisfiable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        socket->disconnectFromHost();return;
    }
    socket->setProperty("accepted",true);
    if(reader) reader->abort();
    reader=socket;
    connect(socket,&QTcpSocket::bytesWritten,this,[this,socket]{if(reader==socket) pump();});
    connect(socket,&QTcpSocket::disconnected,this,[this,socket]{if(reader==socket) reader.clear();});
    partial=range;
    headers=false;
    end=last;
    retries=0;
    if(start>=head && start<tail && (last<0 || last>=tail) && (reply || complete)) {
        head=start;
        pump();
    } else {
        cancel();
        head=tail=start;
        fetch();
    }
}
void ReadAhead::resume() {
    cancel();
    if(reader && ranges && retries++<2) fetch();
    else {
        // Preserve already buffered bytes while the network is unavailable.
        complete=true;
        if(!headers || head==tail) fail();
        else pump();
    }
}
void ReadAhead::fetch() {
    stalled.start();
    complete=false;
    offset=tail;
    QNetworkRequest request(origin);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setMaximumRedirectsAllowed(5);
    request.setRawHeader("Accept-Encoding","identity");
    if(offset || partial) request.setRawHeader("Range","bytes="+QByteArray::number(offset)+"-");
    reply=network.get(request);
    reply->setReadBufferSize(2*chunk);
    connect(reply,&QNetworkReply::readyRead,this,[this]{pump();});
    connect(reply,&QNetworkReply::finished,this,[this]{pump();});
}
void ReadAhead::pump() {
    if(!reader || reader->state()!=QTcpSocket::ConnectedState) return;
    if(reply && !reply->property("validated").toBool() && head==tail) {
        const auto status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if(!status && !reply->isFinished()) return;
        qint64 length=-1;
        if(status==206) {
            static const QRegularExpression pattern("^bytes ([0-9]{1,17})-([0-9]{1,17})/([0-9]{1,17})$");
            const auto m=pattern.match(QString::fromLatin1(reply->rawHeader("Content-Range")));
            if(!m.hasMatch() || m.captured(1).toLongLong()!=offset ||
               m.captured(2).toLongLong()<offset || m.captured(2).toLongLong()>=m.captured(3).toLongLong()) {
                fail();return;
            }
            length=m.captured(3).toLongLong();
        } else if(status==200 && !offset) {
            bool ok=false;
            length=reply->rawHeader("Content-Length").toLongLong(&ok);
            if(!ok) length=-1;
        } else {resume();return;}
        if(total>=0 && total!=length) {fail();return;}
        total=length;
        ranges=total>0 && (status==206 || reply->rawHeader("Accept-Ranges").toLower()=="bytes");
        reply->setProperty("validated",true);
    }
    if(!headers) {
        if(total>=0 && (end<0 || end>total)) end=total;
        QByteArray response="HTTP/1.1 200 OK\r\n";
        if(ranges && partial) {
            response="HTTP/1.1 206 Partial Content\r\nContent-Range: bytes "+QByteArray::number(head)+"-"+
                QByteArray::number(end-1)+"/"+QByteArray::number(total)+"\r\n";
        }
        if(ranges) response+="Accept-Ranges: bytes\r\n";
        if(end>=0) response+="Content-Length: "+QByteArray::number(end-head)+"\r\n";
        reader->write(response+"Connection: close\r\nCache-Control: no-store\r\n\r\n");
        headers=true;
    }
    // Fill ahead of the decoder even when its TCP receive window is full.
    // Consume in small batches to keep touch and playback controls responsive.
    for(int step=0;step<16;++step) {
        if((head==end && end>=0) || (complete && head==tail)) {
            reader->disconnectFromHost();
            reader.clear();return;
        }
        if(pendingCapacity>=0 && head==tail) {
            capacity=pendingCapacity;
            pendingCapacity=-1;
            spool.resize(0);
        }
        if(head<tail && reader->bytesToWrite()<2*chunk) {
            const auto n=qMin(chunk,qMin(tail-head,capacity-head%capacity));
            if(!spool.seek(head%capacity)) {fail();return;}
            const auto data=spool.read(n);
            if(data.size()!=n || reader->write(data)!=n) {fail();return;}
            head+=n;
        } else if(reply && !reply->property("validated").toBool()) {
            if(head==tail) QTimer::singleShot(0,this,[this]{pump();});
            return;
        } else if(reply && reply->bytesAvailable() && pendingCapacity<0 &&
                  (capacity ? tail-head<capacity : reader->bytesToWrite()<2*chunk)) {
            auto n=capacity?qMin(chunk,qMin(capacity-(tail-head),capacity-tail%capacity)):chunk;
            if(end>=0) n=qMin(n,end-tail);
            if(n<=0) {stalled.stop();return;}
            const auto data=reply->read(n);
            if(data.isEmpty()) return;
            if(!capacity || (head==tail && reader->bytesToWrite()<2*chunk)) {
                if(reader->write(data)!=data.size()) {fail();return;}
                head+=data.size();
            } else if(!spool.seek(tail%capacity) || spool.write(data)!=data.size()) {fail();return;}
            tail+=data.size();
            stalled.start();
        } else if(reply && reply->isFinished() && !reply->bytesAvailable()) {
            const bool shortRead=end>=0?tail<end:reply->error()!=QNetworkReply::NoError;
            if(shortRead) {resume();return;}
            cancel();
            complete=true;
        } else {
            if(reply && (reply->bytesAvailable() || pendingCapacity>=0)) stalled.stop();
            else if(reply && !stalled.isActive()) stalled.start();
            return;
        }
    }
    QTimer::singleShot(0,this,[this]{pump();});
}
