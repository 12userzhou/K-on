#include "phone.hpp"
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QSaveFile>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QTcpSocket>
#include <QNetworkInterface>
#include <QStandardPaths>

namespace Phone {
QByteArray encode(QString quality,int mode,int limit) {
    return QJsonDocument(Obj{{"qingyin",1},{"quality",quality},{"mode",mode},{"cacheMiB",limit}}).toJson(QJsonDocument::Compact);
}
bool valid(const Obj &v) {
    const int mode=v["mode"].toInt(-1),limit=v["cacheMiB"].toInt(-1);
    return v.size()==4 && v["qingyin"].toInt()==1 && mode>=0 && mode<=3 && limit>=0 && limit<=2048 &&
        (v["quality"]=="standard" || v["quality"]=="high" || v["quality"]=="lossless");
}
bool local(const QHostAddress &ip) {
    return ip.protocol()==QAbstractSocket::IPv4Protocol &&
        (ip.isInSubnet(QHostAddress("10.0.0.0"),8) || ip.isInSubnet(QHostAddress("172.16.0.0"),12)
         || ip.isInSubnet(QHostAddress("192.168.0.0"),16));
}
Obj decode(const QByteArray &bytes) {
    if(bytes.size()>1024) return {};
    const auto data=QJsonDocument::fromJson(bytes).object();
    return valid(data)?data:Obj{};
}
QList<QHostAddress> interfaces(const QHostAddress &peer) {
    QList<QHostAddress> result;
    for(const auto &nic:QNetworkInterface::allInterfaces()) {
        if(!nic.flags().testFlag(QNetworkInterface::IsUp) ||
           nic.flags().testFlag(QNetworkInterface::IsPointToPoint)) continue;
        for(const auto &entry:nic.addressEntries()) {
            const auto ip=entry.ip();
            if(!local(ip) || entry.prefixLength()<=0) continue;
            if(peer.isNull() || (local(peer) && peer.isInSubnet(ip,entry.prefixLength()) && peer!=entry.broadcast()))
                result.append(ip);
        }
    }
    return result;
}
Share::Share(QObject *parent):QObject(parent) {
    expiry.setSingleShot(true);
    server.setProxy(QNetworkProxy::NoProxy);
    server.setMaxPendingConnections(1);
    connect(&expiry,&QTimer::timeout,this,[this]{close();if(expired) expired();});
    connect(&server,&QTcpServer::newConnection,this,[this]{
        while(auto *peer=server.nextPendingConnection()) {
            connect(peer,&QTcpSocket::disconnected,peer,&QObject::deleteLater);
            if(client || !interfaces(peer->peerAddress()).contains(server.serverAddress())) {
                peer->abort();continue;
            }
            client=peer;
            // Never let confirmation of a previous request authorize a later socket.
            connect(peer,&QTcpSocket::disconnected,this,[this,peer]{
                if(client!=peer) return;
                client.clear();
                if(peer->property("ready").toBool()) {close();if(expired) expired();}
            });
            QTimer::singleShot(4000,peer,[peer]{if(!peer->property("ready").toBool()) peer->abort();});
            peer->setReadBufferSize(64);
            connect(peer,&QTcpSocket::readyRead,this,[this,peer]{
                if(client!=peer) return;
                if(peer->bytesAvailable()<10) return;
                if(peer->readAll()!="QINGYIN/1\n" || peer->property("ready").toBool()) {peer->abort();return;}
                peer->setProperty("ready",true);
                if(requested) requested(peer->peerAddress().toString());
            });
        }
    });
}
bool Share::listen(const QHostAddress &address) {
    close();
    if(!local(address) || !server.listen(address,39671)) return false;
    expiry.start(60000);
    return true;
}
void Share::close() {
    server.close();expiry.stop();
    auto peer=client;
    client.clear();
    if(peer) peer->abort();
}
bool Share::approve(QByteArray data) {
    const auto v=decode(data);
    if(!client || !client->property("ready").toBool() ||
       v.isEmpty()) return false;
    data=encode(v["quality"].toString(),v["mode"].toInt(),v["cacheMiB"].toInt());
    auto *peer=client.data();
    client.clear();
    server.close();expiry.stop();
    const bool queued=peer->write(data)==data.size();
    peer->disconnectFromHost();
    return queued;
}
// Only remove files belonging to the old per-song cache on explicit cleanup.
void clearLegacyCache() {
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)+"/stream-v1");
    if(QFileInfo(dir.absolutePath()).isSymLink()) return;
    for(const auto &f:dir.entryInfoList({"*.audio"},QDir::Files|QDir::NoSymLinks)) {
        if(QFile::remove(f.filePath())) QFile::remove(f.filePath()+".json");
    }
}
QString audioType(QByteArrayView h) {
    if(h.size()<12) return {};
    if(h.startsWith("fLaC")) return "flac";
    if(h.startsWith("OggS")) return "ogg";
    if(h.startsWith("RIFF") && h.sliced(8,4)=="WAVE") return "wav";
    if(h.sliced(4,4)=="ftyp") return "m4a";
    if(h.startsWith("ID3")) return "mp3";
    if(quint8(h[0])==255 && (quint8(h[1])&224)==224) return (quint8(h[1])&6)?"mp3":"aac";
    return {};
}
class Transfer::State {
public:
    std::unique_ptr<QNetworkAccessManager> network;
    QSaveFile output;
    QByteArray head;
};
Transfer::Transfer(QObject *parent):Transfer(parent,std::make_unique<QNetworkAccessManager>()) {}
Transfer::Transfer(QObject *parent,std::unique_ptr<QNetworkAccessManager> network)
    :QObject(parent),state(std::make_unique<State>()) {
    state->network=std::move(network);
}
Transfer::~Transfer() {
    for(auto *reply:state->network->findChildren<QNetworkReply *>()) reply->disconnect(this);
}
void Transfer::fetch(QUrl url,QString path,qint64 limit,std::function<void(QString)> done,QString pin) {
    auto &file=state->output;
    file.setFileName(path);
    if(QFileInfo(path).isSymLink() || !url.isValid() || url.scheme()!="https" || url.host().isEmpty() || !url.userInfo().isEmpty()
       || url.port(443)!=443 || limit<=0 || !QDir().mkpath(QFileInfo(path).absolutePath())
       || !file.open(QIODevice::WriteOnly)) {done({});return;}
#ifndef Q_OS_WIN
    if(!file.setPermissions(QFile::ReadOwner|QFile::WriteOwner)) {done({});return;}
#endif
    const auto host=url.host();
    if(QHostAddress(pin).isNull()) {done({});return;}
    url.setHost(pin);
    QNetworkRequest req(url);
    req.setPeerVerifyName(host);
    req.setRawHeader("Host",QUrl::toAce(host));
    req.setTransferTimeout(14000);
    req.setRawHeader("Accept-Encoding","identity");
    req.setAttribute(QNetworkRequest::Http2AllowedAttribute,false);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,QNetworkRequest::Manual);
    auto ssl=QSslConfiguration::defaultConfiguration();
    if(ssl.caCertificates().isEmpty()) ssl.setCaCertificates(QSslCertificate::fromPath(":/embedded/providers.js.ca"));
    ssl.setPeerVerifyMode(QSslSocket::VerifyPeer);
    req.setSslConfiguration(ssl);
    state->network->setProxy(QNetworkProxy::NoProxy);
    auto *reply=state->network->get(req);
    QTimer::singleShot(300000,reply,[reply]{if(reply->isRunning()) reply->abort();});
    reply->setReadBufferSize(128*1024);
    connect(reply,&QNetworkReply::readyRead,this,[this,reply,limit]{
        auto &file=state->output;
        const auto length=reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        if(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()!=200 || reply->hasRawHeader("Content-Range") ||
           length>limit || file.pos()+reply->bytesAvailable()>limit) {reply->abort();return;}
        const auto bytes=reply->readAll();
        if(state->head.size()<16) state->head+=bytes.left(16-state->head.size());
        if(file.write(bytes)!=bytes.size() || (state->head.size()>=12 && audioType(state->head).isEmpty()))
            reply->abort();
        else if(progress) progress(file.pos(),length);
    });
    connect(reply,&QNetworkReply::finished,this,[this,reply,done]{
        auto &file=state->output;
        const auto length=reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        const auto type=audioType(state->head);
        const bool ok=reply->error()==QNetworkReply::NoError && !type.isEmpty() &&
            (length>0?file.pos()==length:reply->rawHeader("Transfer-Encoding").toLower()=="chunked") && file.commit();
        done(ok?type:QString());
    });
}
}
